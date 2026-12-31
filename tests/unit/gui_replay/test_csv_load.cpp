// SPDX-License-Identifier: MIT
// The CSV loader on the TV-LOG-004 files (CH12 12.12.2): every cell comes back as the 8-byte cell of CH13 13.1.4,
// whose exact copy text equals the CSV cell (REQ-GUI-045 on replay rows), and the index puts the ring files into the
// record stores the live view uses.
#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cmath>
#include <string>
#include <vector>

#include "gui/display/cell_text.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/replay/csv_load.hpp"
#include "gui/replay/open_checks.hpp"
#include "gui/replay/replay_index.hpp"
#include "replay_test_util.hpp"

using namespace sim::gui;
using namespace sim::gui::replay;
using namespace replay_test;
namespace rec = sim::core::records;
namespace fid = sim::core::file_id;

namespace {

std::vector<std::string> lines_of(std::string_view content) {
  std::vector<std::string> out;
  std::size_t pos = 0;
  while (pos < content.size()) {
    const std::size_t lf = content.find('\n', pos);
    out.emplace_back(content.substr(pos, lf - pos));
    pos = lf + 1;
  }
  return out;
}

std::string row_text(std::span<const Cell> cells, const rec::FileSchema& s, const StringTable& strings) {
  std::string t;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (i > 0) t += ',';
    t += display::cell_exact_text(cells[i], format_letter(s.columns[i].type), strings).text;
  }
  return t;
}

RunFolder open_golden(std::string_view name) {
  const fs::path d = fresh_dir(name);
  FinishSpec spec;
  spec.config_toml = minimal_config(4'000'000);
  spec.scenario_toml = minimal_scenario();
  write_tv_log_004_folder(d, spec);
  std::optional<sim::serial::JsonSchema> schema = embedded_manifest_schema();
  REQUIRE(schema.has_value());
  RunFolder rf;
  REQUIRE(check_run_folder(d, *schema, rf).ok());
  return rf;
}

// looks.csv 1.0: the rows without their last cell.
std::string without_last_column(std::string_view content) {
  std::string out;
  for (const std::string& l : lines_of(content)) out += l.substr(0, l.rfind(',')) + "\n";
  return out;
}

}  // namespace

TEST_CASE("TV-LOG-004 through the loader: every row's exact copy text equals its CSV line", "[gui_replay][TV-LOG-004]") {
  for (const rec::FileSchema& s : rec::log_schemas()) {
    INFO(s.file);
    const std::string content = read_data("tv_log_004/" + std::string(s.file));
    StringInterner strings;
    std::vector<std::vector<Cell>> rows;
    const std::optional<CsvError> e =
        parse_csv(content, s, strings, [&rows](std::span<const Cell> c) { rows.emplace_back(c.begin(), c.end()); });
    REQUIRE_FALSE(e.has_value());
    StringTable table;
    strings.export_to(table);
    const std::vector<std::string> lines = lines_of(content);
    REQUIRE(rows.size() == lines.size() - 1);
    for (std::size_t r = 0; r < rows.size(); ++r) CHECK(row_text(rows[r], s, table) == lines[r + 1]);
  }
}

TEST_CASE("loader: the ring files go into the live record-store type, rows equal to the CSV", "[gui_replay][TV-LOG-004]") {
  ReplayIndex ix;
  REQUIRE(ix.build(open_golden("ring_rows")));
  const RecordStores& st = ix.stores();
  struct Case {
    Ring ring;
    sim::core::FileId file;
  };
  for (const Case c : {Case{Ring::DWELL_TRUTH, fid::kDwells}, Case{Ring::DET, fid::kDetections}, Case{Ring::LOOK, fid::kLooks},
                       Case{Ring::EVENT, fid::kEvents}, Case{Ring::EVAL, fid::kEvalEvents}}) {
    INFO(to_token(c.ring));
    const std::vector<std::string> lines = lines_of(read_data("tv_log_004/" + std::string(rec::log_schema(c.file)->file)));
    const RecordStore& s = st[c.ring];
    REQUIRE(s.size() == lines.size() - 1);
    for (std::size_t i = 0; i < s.size(); ++i) {
      CHECK(s.seq(i) == i + 1);
      const display::CellText t = display::row_csv_text(c.ring, s.row(i), st.strings);
      CHECK(t.copyable);
      CHECK(t.text == lines[i + 1]);
    }
  }
  // DWELL: columns 1-22 of the row = 0 rows (13.1.4).
  const std::vector<std::string> dw = lines_of(read_data("tv_log_004/dwells.csv"));
  REQUIRE(st[Ring::DWELL].size() == 1);
  const std::string first22 = [&] {
    std::size_t pos = 0;
    for (int k = 0; k < 22; ++k) pos = dw[1].find(',', pos) + 1;
    return dw[1].substr(0, pos - 1);
  }();
  CHECK(display::row_csv_text(Ring::DWELL, st[Ring::DWELL].row(0), st.strings).text == first22);
  // OCC: the EQ-13-005 bins of the run's rows by the sim_app function the live tap uses (app/occupancy.hpp), every bin
  // closed, numbered from 0, each adding up to its width, all together to T_end (13.2.9, 13.2.15).
  const RecordStore& occ = st[Ring::OCC];
  REQUIRE(occ.size() > 0);
  const sim::Time bin = ix.run_static().gui.util_bin_us;
  sim::Time total = 0;
  for (std::size_t i = 0; i < occ.size(); ++i) {
    const Cell* r = occ.row(i);
    CHECK(cell_as_int(r[0]) == static_cast<std::int64_t>(i));
    sim::Time width = 0;
    for (int k = 1; k < occ.columns(); ++k) width += cell_as_int(r[k]);
    CHECK(width == std::min(bin, ix.t_end() - static_cast<sim::Time>(i) * bin));
    total += width;
  }
  CHECK(total == ix.t_end());
  // No cap and nothing missed in replay.
  for (const RecordStore& r : st.rings) {
    CHECK(r.missed() == 0);
    CHECK(r.dropped() == 0);
  }
}

TEST_CASE("loader: the ring column formats of 13.1.4 are the CH12 schema types", "[gui_replay]") {
  const auto letters = [](sim::core::FileId f, std::size_t n) {
    std::string s;
    const rec::FileSchema& sch = *rec::log_schema(f);
    for (std::size_t i = 0; i < n; ++i) s += format_letter(sch.columns[i].type);
    return s;
  };
  CHECK(kRingColumnTypes[ring_index(Ring::DWELL)] == letters(fid::kDwells, 22));
  CHECK(kRingColumnTypes[ring_index(Ring::DWELL_TRUTH)] == letters(fid::kDwells, 45));
  CHECK(kRingColumnTypes[ring_index(Ring::DET)] == letters(fid::kDetections, 29));
  CHECK(kRingColumnTypes[ring_index(Ring::LOOK)] == letters(fid::kLooks, 126));
  CHECK(kRingColumnTypes[ring_index(Ring::EVENT)] == letters(fid::kEvents, 17));
  CHECK(kRingColumnTypes[ring_index(Ring::EVAL)] == letters(fid::kEvalEvents, 17));
  CHECK(kRingColumnTypes[ring_index(Ring::TRUTH)] == letters(fid::kTruth, 17));
}

TEST_CASE("loader: cell encoding, empty markers and malformed text", "[gui_replay]") {
  StringInterner s;
  Cell c = 0;
  REQUIRE(encode_cell("", rec::ColType::FLOAT64, s, c));
  CHECK(c == kEmptyFloatCell);
  REQUIRE(encode_cell("", rec::ColType::INT64, s, c));
  CHECK(c == kEmptyCell);
  REQUIRE(encode_cell("", rec::ColType::ENUM, s, c));
  CHECK(c == kEmptyCell);
  REQUIRE(encode_cell("-42", rec::ColType::INT64, s, c));
  CHECK(cell_as_int(c) == -42);
  REQUIRE(encode_cell("18446744073709551615", rec::ColType::UINT64, s, c));
  CHECK(c == ~Cell{0});
  REQUIRE(encode_cell("5e-324", rec::ColType::FLOAT64, s, c));
  CHECK(c == 1u);  // the smallest subnormal, bit for bit
  REQUIRE(encode_cell("1e+21", rec::ColType::FLOAT64, s, c));
  CHECK(cell_as_float(c) == 1e21);
  REQUIRE(encode_cell("13.815510557964274", rec::ColType::FLOAT64, s, c));
  CHECK(std::bit_cast<std::uint64_t>(cell_as_float(c)) == std::bit_cast<std::uint64_t>(13.815510557964274));
  REQUIRE(encode_cell("1", rec::ColType::BOOL, s, c));
  CHECK(c == 1u);
  REQUIRE(encode_cell("TRACK", rec::ColType::ENUM, s, c));
  CHECK(c == 1u);
  REQUIRE(encode_cell("INIT", rec::ColType::ENUM, s, c));
  CHECK(c == 2u);
  REQUIRE(encode_cell("TRACK", rec::ColType::ENUM, s, c));
  CHECK(c == 1u);  // interned once
  CHECK_FALSE(encode_cell("2", rec::ColType::BOOL, s, c));
  CHECK_FALSE(encode_cell("1.5", rec::ColType::INT64, s, c));
  CHECK_FALSE(encode_cell("-1", rec::ColType::UINT64, s, c));
  CHECK_FALSE(encode_cell("nan", rec::ColType::FLOAT64, s, c));
  CHECK_FALSE(encode_cell(" 1", rec::ColType::FLOAT64, s, c));

  const rec::FileSchema& q = *rec::log_schema(fid::kQuant);  // run,e,value,count
  const auto parse = [&q](std::string_view text) {
    StringInterner st;
    return parse_csv(text, q, st, [](std::span<const Cell>) {});
  };
  CHECK_FALSE(parse("run,e,value,count\n7,77,0.5,3\n").has_value());
  CHECK(parse("run,e,value,count\n7,77,0.5,3").value().detail.find("the last row is incomplete") != std::string::npos);
  CHECK(parse("run,e,value\n7,77,0.5,3\n").value().line == 1);
  CHECK(parse("run,e,value,count\n7,77,0.5\n").value().line == 2);
  CHECK(parse("run,e,value,count\n7,77,0.5,3,9\n").value().line == 2);
  CHECK(parse("run,e,value,count\n7,77,x,3\n").value().detail.find("value") != std::string::npos);
  CHECK(parse("").has_value());
}

TEST_CASE("loader: a looks.csv without the dwell_us column takes the length it is given", "[gui_replay]") {
  const rec::FileSchema& s = *rec::log_schema(fid::kLooks);
  const std::string now = read_data("tv_log_004/looks.csv");
  const std::string earlier = without_last_column(now);
  const std::vector<std::string> now_lines = lines_of(now);
  const std::vector<std::string> earlier_lines = lines_of(earlier);
  REQUIRE(earlier_lines[0] + ",dwell_us" == s.header);
  const AddedColumn added{"dwell_us", cell_int(1250)};
  using Rows = std::vector<std::vector<Cell>>;
  const auto parse = [&s](std::string_view text, const AddedColumn* a, Rows* rows = nullptr) {
    StringInterner st;
    const auto keep = [rows](std::span<const Cell> c) {
      if (rows != nullptr) rows->emplace_back(c.begin(), c.end());
    };
    return parse_csv(text, s, st, keep, nullptr, nullptr, a);
  };
  Rows from_now, from_earlier;
  REQUIRE_FALSE(parse(now, &added, &from_now).has_value());
  REQUIRE_FALSE(parse(earlier, &added, &from_earlier).has_value());
  REQUIRE_FALSE(from_now.empty());
  REQUIRE(from_now.size() == from_earlier.size());
  for (std::size_t i = 0; i < from_now.size(); ++i) {
    REQUIRE(from_earlier[i].size() == s.columns.size());
    CHECK(cell_as_int(from_now[i].back()) == 1000);       // the value of the file
    CHECK(cell_as_int(from_earlier[i].back()) == 1250);   // the given value
    from_now[i].pop_back();
    from_earlier[i].pop_back();
    CHECK(from_now[i] == from_earlier[i]);
  }

  // No other difference from the schema is accepted.
  CHECK(parse(earlier, nullptr).value().line == 1);
  CHECK(parse(without_last_column(earlier), &added).value().line == 1);
  const std::string earlier_header = earlier_lines[0] + "\n";
  const std::string header = std::string(s.header) + "\n";
  CHECK(parse(earlier_header + now_lines[1] + "\n", &added).value().line == 2);   // a cell too many
  CHECK(parse(header + earlier_lines[1] + "\n", &added).value().line == 2);       // a cell too few
  CHECK(parse(earlier_header + earlier_lines[1], &added).has_value());            // no line end
  // The length of a dwell is a number in every row.
  CHECK(parse(header + earlier_lines[1] + ",\n", &added).value().detail == "column dwell_us has no value");
  CHECK(parse(header + earlier_lines[1] + ",x\n", &added).value().detail == "column 126 contains an invalid value");
  // A file of a version that has the column is read only with it.
  const AddedColumn recorded{"dwell_us", cell_int(1250), false};
  Rows with_it;
  CHECK_FALSE(parse(now, &recorded, &with_it).has_value());
  CHECK(with_it.size() == from_now.size());
  CHECK(parse(earlier, &recorded).value().line == 1);
  CHECK(parse(earlier, &recorded).value().detail == "the column dwell_us is missing");
  CHECK(parse(header + earlier_lines[1] + ",\n", &recorded).value().detail == "column dwell_us has no value");
  CHECK(parse(without_last_column(earlier), &recorded).value().detail ==
        "the column headings do not match this recording format");
}

TEST_CASE("replay: a run folder of looks.csv 1.0 opens with the dwell length of its configuration", "[gui_replay]") {
  const fs::path d = fresh_dir("looks_1_0");
  FinishSpec spec;
  spec.config_toml = minimal_config(4'000'000);
  const std::string key = "dwell_time_us = 1000";
  spec.config_toml.replace(spec.config_toml.find(key), key.size(), "dwell_time_us = 1200");
  spec.scenario_toml = minimal_scenario();
  {
    FolderWriter w(d);
    for (const rec::FileSchema& s : rec::log_schemas()) {
      const std::string content = read_data("tv_log_004/" + std::string(s.file));
      w.raw(s.id, s.id == fid::kLooks ? without_last_column(content) : content);
    }
    w.finish(spec);
  }
  // Version 1.0 has no such column. Both places of the manifest must name it, otherwise the column is missing.
  using sim::serial::Value;
  const auto refused = [&d] {
    RunFolder rf;
    REQUIRE(check_run_folder(d, embedded_manifest_schema().value(), rf).ok());
    ReplayIndex ix;
    return !ix.build(std::move(rf)) && ix.error() == "looks.csv, line 1: the column dwell_us is missing.";
  };
  CHECK(refused());
  edit_manifest(d, [](Value& m) { m.find("schemas")->find("csv")->set("looks", Value::string("1.0")); });
  CHECK(refused());
  edit_manifest(d, [](Value& m) {
    for (Value& f : m.find("log")->find("files")->as_array()) {
      if (f.find("path")->as_string() == "looks.csv") f.set("schema", Value::string("1.0"));
    }
  });
  RunFolder rf;
  REQUIRE(check_run_folder(d, embedded_manifest_schema().value(), rf).ok());
  ReplayIndex ix;
  REQUIRE(ix.build(std::move(rf)));
  const RecordStore& looks = ix.stores()[Ring::LOOK];
  const int column = display::column_index(Ring::LOOK, "dwell_us");
  REQUIRE(looks.size() > 0);
  for (std::size_t i = 0; i < looks.size(); ++i) CHECK(cell_as_int(looks.row(i)[column]) == 1200);
  // Its one look, two dwells from 2 s without a beam switch, was requested at 1.001 s.
  ReplayTables t;
  ix.tables_at(1'500'000, 16, 0, t);
  REQUIRE(t.unstarted.size() == 1);
  CHECK(t.unstarted.front().exec_us == 2'400);
  ix.tables_at(2'000'000, 16, 0, t);
  REQUIRE(t.beam.has_running);
  CHECK(t.beam.running.job.exec_us == 2'400);
}

TEST_CASE("replay: a recording with a dwell_us column names the row without a value", "[gui_replay]") {
  const std::vector<std::string> rows = lines_of(read_data("tv_log_004/looks.csv"));
  REQUIRE(rows.size() >= 2);
  const auto opened = [&rows](std::string_view name, std::string_view length) {
    const fs::path d = fresh_dir(name);
    FolderWriter w(d);
    for (const rec::FileSchema& s : rec::log_schemas()) {
      const std::string content = read_data("tv_log_004/" + std::string(s.file));
      w.raw(s.id, s.id != fid::kLooks ? content
                                      : rows[0] + "\n" + rows[1].substr(0, rows[1].rfind(',') + 1) +
                                            std::string(length) + "\n");
    }
    FinishSpec spec;
    spec.config_toml = minimal_config(4'000'000);
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
    RunFolder rf;
    REQUIRE(check_run_folder(d, embedded_manifest_schema().value(), rf).ok());
    ReplayIndex ix;
    return ix.build(std::move(rf)) ? std::string("opened") : ix.error();
  };
  CHECK(opened("looks_with_length", "1500") == "opened");
  CHECK(opened("looks_blank_length", "") == "looks.csv, line 2: column dwell_us has no value.");
}
