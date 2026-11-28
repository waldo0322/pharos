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
  CHECK(kRingColumnTypes[ring_index(Ring::LOOK)] == letters(fid::kLooks, 125));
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
