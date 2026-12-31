// SPDX-License-Identifier: MIT
// tests/unit/logs/test_vectors.cpp. The test vectors of CH12 12.1 - 12.6 and 12.8 that the sink side of sim_log
// carries: TV-LOG-001 (real text through the CSV writer), TV-LOG-003 (records through the bus's stream hashers and
// FINALIZE), TV-LOG-004 (the sample rows of 13 files through the bus, the row assembler and the writers), TV-LOG-007
// (folder names and DONE).
#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <charconv>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "core/records/row_builder.hpp"
#include "logs_test_util.hpp"

namespace fs = std::filesystem;
namespace rec = sim::core::records;
namespace cols = rec::cols;
namespace fid = sim::core::file_id;
using logs_test::read_data;
using logs_test::read_file;
using logs_test::sha_hex;
using sim::core::Cell;
using sim::log::LogLevel;
using sim::log::RunStatus;

namespace {

constexpr std::string_view kResultHash = "19137c4d933226080171bfd879d0b9ddab5270bba99c6116bc6fe0343eb6ea24";

std::vector<std::string_view> split(std::string_view s, char sep) {
  std::vector<std::string_view> out;
  std::size_t start = 0;
  for (;;) {
    const std::size_t p = s.find(sep, start);
    out.push_back(s.substr(start, p == std::string_view::npos ? std::string_view::npos : p - start));
    if (p == std::string_view::npos) return out;
    start = p + 1;
  }
}

double from_bits(std::string_view hex16) {
  std::uint64_t bits = 0;
  std::from_chars(hex16.data(), hex16.data() + hex16.size(), bits, 16);
  return std::bit_cast<double>(bits);
}

sim::core::StreamId stream_of(std::string_view s) {
  if (s == "truth") return sim::core::StreamId::TRUTH;
  if (s == "timeline") return sim::core::StreamId::TIMELINE;
  if (s == "meas") return sim::core::StreamId::MEAS;
  if (s == "track") return sim::core::StreamId::TRACK;
  return sim::core::StreamId::EVAL;
}

// The typed TV-LOG-004 cells of tv_log.py (N absent, B0/B1, I<decimal>, F<binary64 bits>, S<token>), as cells of the
// schema's column types; strings are kept in `store`.
struct Tv004 {
  std::deque<std::string> store;
  std::map<std::string, std::vector<std::vector<Cell>>> rows;   // file -> rows

  Tv004() {
    const std::string text = read_data("tv_log_004_cells.txt");
    for (const std::string& line : logs_test::lines_of(text)) {
      if (line.empty() || line.starts_with("#H ")) continue;
      const auto parts = split(line, '\t');
      const std::string file(parts[0]);
      const rec::FileSchema& s = *rec::log_schema(*rec::find_log_file(file));
      REQUIRE(parts.size() == s.columns.size() + 1);
      std::vector<Cell> cells;
      for (std::size_t i = 1; i < parts.size(); ++i) {
        const std::string_view c = parts[i];
        const std::string_view body = c.substr(1);
        switch (c[0]) {
          case 'N': cells.emplace_back(); break;
          case 'B': cells.emplace_back(body == "1"); break;
          case 'F': cells.emplace_back(from_bits(body)); break;
          case 'S': cells.emplace_back(std::string_view(store.emplace_back(body))); break;
          case 'I': {
            std::int64_t v = 0;
            std::from_chars(body.data(), body.data() + body.size(), v);
            if (s.columns[i - 1].type == rec::ColType::UINT64) {
              cells.emplace_back(static_cast<std::uint64_t>(v));
            } else {
              cells.emplace_back(v);
            }
            break;
          }
          default: FAIL("bad cell tag");
        }
      }
      cells[0] = Cell{};   // run: the bus writes it
      rows[file].push_back(std::move(cells));
    }
  }
};

sim::core::RowPart part(const std::vector<Cell>& row, std::uint16_t first, std::uint16_t last) {
  return sim::core::RowPart{first, std::span<const Cell>(row).subspan(first - 1u, last - first + 1u)};
}

}  // namespace

TEST_CASE("TV-LOG-001: real text of the CSV writer (EQ-12-001)", "[logs][TV-LOG-001][TST-LOG-007]") {
  const std::pair<const char*, const char*> tv[] = {
      {"0000000000000000", "0"},
      {"8000000000000000", "0"},
      {"3fb999999999999a", "0.1"},
      {"4059000000000000", "100"},
      {"3e7ad7f29abcaf48", "1e-07"},
      {"4341c37937e08000", "1e+16"},
      {"0000000000000001", "5e-324"},
      {"7fefffffffffffff", "1.7976931348623157e+308"},
      {"40c3880000000000", "10000"},
      {"40f86a0000000000", "1e+05"},
      {"3f50624dd2f1a9fc", "0.001"},
      {"3f1a36e2eb1c432d", "1e-04"},
      {"40fe240c9fbe76c9", "123456.789"},
      {"c004000000000000", "-2.5"},
      {"4132d68700000000", "1234567"},
      {"3eb92a737110e454", "1.5e-06"},
      {"402ba18a998fffa0", "13.815510557964274"},
      {"4340000000000000", "9007199254740992"},
      {"430c6bf526340000", "1e+15"},
      {"3fd5555555555555", "0.3333333333333333"},
      {"0010000000000000", "2.2250738585072014e-308"},
      {"441ac53a7e04bcda", "123456789012345683968"},
      {"43b0000000000010", "1152921504606851072"},
      {"4480f0cf064dd592", "1e+22"},
      {"bf201f31f46ed246", "-0.000123"},
      {"3f91df46a2529d39", "0.017453292519943295"},
      {"3fa999999999999a", "0.05"},
      {"41b1de784a000000", "299792458"},
      {"410095cee147ae14", "135865.86"},
      {"3f90624dd2f1a9fc", "0.016"},
      {"415854a640000000", "6378137"}};
  static constexpr rec::ColumnSpec kCols[] = {{"run", rec::ColType::INT64, false, {}},
                                              {"x", rec::ColType::FLOAT64, false, {}}};
  static constexpr rec::FileSchema kSchema{99, "tv001.csv", "tv001", "1.0", 0, kCols, "run,x"};
  const fs::path dir = logs_test::fresh_dir("tv_log_001");
  sim::log::CsvFileWriter w(dir, kSchema);
  for (const auto& [bits, text] : tv) {
    const Cell row[] = {Cell{std::int64_t{0}}, Cell{from_bits(bits)}};
    sim::log::check_cells(kSchema, 1, row, 0);
    REQUIRE(w.append(row));
  }
  sim::log::FileStats st;
  REQUIRE(w.close(st));
  const auto lines = logs_test::lines_of(read_file(dir / "tv001.csv"));
  REQUIRE(lines.size() == 32);
  for (std::size_t i = 0; i < 31; ++i) {
    INFO(tv[i].first);
    CHECK(lines[i + 1] == std::string("0,") + tv[i].second);
  }
}

TEST_CASE("TV-LOG-003: the twenty records through the bus give the five stream hashes and H", "[logs][TV-LOG-003]") {
  auto r = logs_test::make_run("tv_log_003", LogLevel::L1);
  r->manifest.bytes = read_data("tv_log_006_manifest.json");
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L1));
  int n = 0;
  for (const std::string& line : logs_test::lines_of(read_data("tv_log_003_records.txt"))) {
    if (line.empty() || line[0] == '#') continue;
    const auto parts = split(line, ' ');
    s.hash_record(stream_of(parts[0]), logs_test::unhex(parts[2]));
    ++n;
  }
  REQUIRE(n == 20);
  const sim::hash::ResultSummary sum = s.hasher().summary();
  const std::uint64_t records[] = {3, 3, 2, 3, 9};
  const std::uint64_t bytes[] = {267, 242, 268, 569, 1091};
  const char* hashes[] = {"e41bbc5a02abebcfaf14d6151dddc58293aab96a70139278f907853ec3cd79c6",
                          "8260644e492352e1ba74545f0cebf78dd48767913fdbf6d7c3ce0f0422138b49",
                          "946a5c6d24c959bbf1f52d3081fb60b1e90bb3b87ff65acdadbfa0fd495d514b",
                          "03991384d503eb3b7dd5f74fe61cf9d10e5dd47985759b2c791e14bbfcf33831",
                          "f19080d8558aef2f33b84720f8ecadf2612144e47fcc5109a8939e974a696316"};
  for (std::size_t i = 0; i < 5; ++i) {
    INFO(sum.streams[i].name);
    CHECK(sum.streams[i].records == records[i]);
    CHECK(sum.streams[i].bytes == bytes[i]);
    CHECK(sum.streams[i].digest.hex() == hashes[i]);
  }
  CHECK(sum.result.hex() == kResultHash);
  CHECK(sum.result.hex16() == "19137c4d93322608");
  // FINALIZE of a stopped run closes the hashes with the records so far (CH12 12.8.4) and writes them to DONE.
  const sim::core::StopRecord stop = sim::core::stop_of_user(4'000'000, 0);
  const sim::log::FinalResult fin = s.finalize(RunStatus::ABORT_USER, &stop, {});
  REQUIRE(fin.renamed);
  CHECK(logs_test::hex(std::as_bytes(std::span(fin.result_hash))) == kResultHash);
  CHECK(r->manifest.result_hex == kResultHash);
  CHECK(read_file(r->dir / "DONE") ==
        "status=ABORT_USER\nresult_hash=" + std::string(kResultHash) +
            "\nmanifest_sha256=a1ae16f84fd559d176652b7c165273f29a2beadc4a3a5ef5a561d9d8b4cf2b8d\n");
}

TEST_CASE("TV-LOG-004: the sample rows of the 13 files through the bus at L3", "[logs][TV-LOG-004]") {
  const std::map<std::string, std::string> sha = {
      {"events.csv", "2b5f8929990c9929313b0fc1e5ad099828cd8ba892c2718eb42b44e42955df2f"},
      {"dwells.csv", "15c1b6471b4dd70e8a2e495bf2368849f4974eea2544d6a30707089c45d51570"},
      {"detections.csv", "01042dfb154021177581a2fbaecabe0f8ba502135499f1f89a52eed04ee0e35d"},
      {"looks.csv", "789b32735031249091e185b6c6639f08bb2ada0b14649e49c17a03f0b4003ef4"},
      {"updates.csv", "6d3c6f34ac24bfa124040a37e8ac2529d9f24b0a4527e5e5025e7aaa0c0db0ef"},
      {"tracks.csv", "b50fc77ce6d41ffc17099b626ba3a7f1b88f8617865a6c9b442cb0e427ce4b6c"},
      {"targets.csv", "3f222d71e642323c01030135274cceba848bcc018bd323a50b52b10e24c3e386"},
      {"truth.csv", "25299e10fb18decc2e5c3b828225c4cf9747a770f6729551c415ae233f723791"},
      {"grid_err.csv", "cacb106468bd6fdfe56ccd36be20429594586f05136a7889031cdd0b67f2edd5"},
      {"gospa.csv", "0dc1d71c4e235eb84495b76eecea2b2dab2cdc810582af5a932ba46430ff1eca"},
      {"summary.csv", "ce887c6e9e9069e2c943f1d4f1a86c9ca8219c0ac953565f3186c02e5449be6a"},
      {"eval_events.csv", "ad89003671abe2754566bf37e3b45d577fcf782a7f226921096659b0a768dcb7"},
      {"quant.csv", "dad379114cb82af55da49512a7a6a68aaa27b5f5f7e035b10127b4e92f56481d"}};
  const Tv004 tv;
  REQUIRE(tv.rows.size() == 13);
  auto r = logs_test::make_run("tv_log_004", LogLevel::L3, [](sim::log::LogSinkSetup& s) {
    s.files.gospa_enable = true;   // the block's cutoff c_G = 2000 m sample
  });
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L3));
  auto complete = [&](const std::string& file) {
    for (const auto& row : tv.rows.at(file)) {
      s.row(*rec::find_log_file(file), sim::core::RowView{rec::log_schema(*rec::find_log_file(file))->file, row});
    }
  };
  // events.csv: every row but RUN_END, which is FINALIZE's.
  for (const auto& row : tv.rows.at("events.csv")) {
    if (std::get<std::string_view>(row[2]) == "RUN_END") continue;
    s.row(fid::kEvents, sim::core::RowView{"events.csv", row});
  }
  // dwells.csv: dispatcher 2 - 16, sensor 17 - 20, sensor truth row 25 - 45, run assembler 24 (CH12 12.4.1).
  for (const auto& row : tv.rows.at("dwells.csv")) {
    const sim::DwellKey d{std::get<std::int64_t>(row[1]), static_cast<std::uint8_t>(std::get<std::int64_t>(row[3]))};
    const auto job = std::get<std::uint64_t>(row[8]);
    const auto track = static_cast<sim::TrackId>(std::get<std::int64_t>(row[7]));
    const auto target = static_cast<std::uint32_t>(std::get<std::int64_t>(row[22]));
    s.row_part(fid::kDwells, rec::dwell_key(job, track, d), part(row, 2, 16));
    s.row_part(fid::kDwells, rec::dwell_key(job, track, d), part(row, 17, 20));
    s.row_part(fid::kDwells, rec::dwell_truth_key(job, track, d, target), part(row, 25, 45));
    s.row_part(fid::kDwells, rec::dwell_truth_key(job, track, d, target), part(row, 24, 24));
    s.row_close(fid::kDwells, rec::dwell_key(job, track, d));
  }
  // detections.csv: run assembler 2 - 23 and 26 - 29, tracker 24 - 25 (CH12 12.4.2).
  for (const auto& row : tv.rows.at("detections.csv")) {
    const auto key = rec::detection_key(std::get<std::uint64_t>(row[1]));
    s.row_part(fid::kDetections, key, part(row, 2, 23));
    s.row_part(fid::kDetections, key, part(row, 24, 25));
    s.row_part(fid::kDetections, key, part(row, 26, 29));
    s.row_close(fid::kDetections, key);
  }
  // looks.csv: dispatcher 2 - 37 and 126, track management 38 - 97, evaluator 98 - 125 (CH12 12.5.2 fill table).
  for (const auto& row : tv.rows.at("looks.csv")) {
    const auto key = rec::looks_key(std::get<std::uint64_t>(row[1]),
                                    static_cast<sim::TrackId>(std::get<std::int64_t>(row[3])));
    s.row_part(fid::kLooks, key, part(row, 98, 125));
    s.row_part(fid::kLooks, key, part(row, 2, 37));
    s.row_part(fid::kLooks, key, part(row, 126, 126));
    s.row_part(fid::kLooks, key, part(row, 38, 97));
    s.row_close(fid::kLooks, key);
  }
  // updates.csv: tracker 2 - 50, evaluator 51 - 61.
  for (const auto& row : tv.rows.at("updates.csv")) {
    const auto key = rec::update_key(static_cast<sim::TrackId>(std::get<std::int64_t>(row[2])),
                                     std::get<std::uint64_t>(row[4]));
    s.row_part(fid::kUpdates, key, part(row, 2, 50));
    s.row_part(fid::kUpdates, key, part(row, 51, 61));
    s.row_close(fid::kUpdates, key);
  }
  for (const char* f : {"truth.csv", "eval_events.csv", "gospa.csv", "targets.csv", "grid_err.csv"}) complete(f);
  // tracks.csv: track management 2 - 20 and 32, evaluator 21 - 31, closed after the evaluator's finish.
  for (const auto& row : tv.rows.at("tracks.csv")) {
    const auto key = rec::tracks_key(static_cast<sim::TrackId>(std::get<std::int64_t>(row[1])));
    s.row_part(fid::kTracks, key, part(row, 2, 20));
    s.row_part(fid::kTracks, key, part(row, 32, 32));
    s.row_part(fid::kTracks, key, part(row, 21, 31));
    s.row_close(fid::kTracks, key);
  }
  s.emit_run_metrics(logs_test::evaluator_rows());
  complete("quant.csv");
  REQUIRE(s.finalize(RunStatus::OK, nullptr, {}).renamed);
  for (const auto& [file, digest] : sha) {
    if (file == "summary.csv") continue;   // the fixed row set of a real run; the block is checked below
    INFO(file);
    const std::string got = read_file(r->dir / file);
    CHECK(got == read_data("tv_log_004/" + file));
    CHECK(sha_hex(got) == digest);
  }

  // summary.csv block: four rows of the fixed set (RATIO, RMS, QUANT, COUNT) of the TV-LOG-003 sample, formatted by
  // the bus's row function and written by the CSV writer.
  const rec::EvalMetricRec rows[] = {
      {1, "FAIL_FRAC", "ALL", rec::Form::RATIO, true, 0.0, 1.0, std::nullopt, 1},
      {10, "RMSE_POS_M", "ALL", rec::Form::RMS, true, 1.125, 2.0, std::nullopt, 2},
      {28, "LATENESS_Q0_US", "ALL", rec::Form::QUANT, true, std::nullopt, std::nullopt, -998000.0, 2},
      {0, "N_TARGETS", "ALL", rec::Form::COUNT, true, std::nullopt, std::nullopt, std::nullopt, 1}};
  const fs::path dir = logs_test::fresh_dir("tv_log_004_summary");
  const rec::FileSchema& sch = *rec::log_schema(fid::kSummary);
  sim::log::CsvFileWriter w(dir, sch);
  rec::RowCells<cols::Summary> c;
  for (const auto& row : rows) {
    sim::log::fill_summary_row(c, "OK", "19137c4d93322608", row, true);
    const sim::core::RowView v = c.view();
    std::vector<Cell> cells(v.cells.begin(), v.cells.end());
    cells[0] = Cell{std::int64_t{7}};
    sim::log::check_cells(sch, 1, cells, 0);
    REQUIRE(w.append(cells));
  }
  sim::log::FileStats st;
  REQUIRE(w.close(st));
  const std::string got = read_file(dir / "summary.csv");
  CHECK(got == read_data("tv_log_004/summary.csv"));
  CHECK(sha_hex(got) == sha.at("summary.csv"));
}

TEST_CASE("TV-LOG-007: run folder names and the DONE file", "[logs][TV-LOG-007]") {
  CHECK(sim::log::campaign_run_folder("SAMPLE-CAMP-1", 12, 7) == "SAMPLE-CAMP-1/c00012/r00007");
  CHECK(sim::log::campaign_run_folder("SAMPLE-CAMP-1", 0, 0) == "SAMPLE-CAMP-1/c00000/r00000");
  CHECK(sim::log::campaign_run_folder("SAMPLE-CAMP-1", 123456, 1000) == "SAMPLE-CAMP-1/c123456/r01000");
  CHECK(sim::log::single_run_folder("SCN-BLAIR-T1", 20261023, 7) == "SCN-BLAIR-T1/s20261023-r00007");
  CHECK(sim::log::single_run_folder("SCN-ARC-SINGLE", 0, 0) == "SCN-ARC-SINGLE/s0-r00000");  // 12.1.1: <M> = 0, run 0
  CHECK(sim::log::single_run_folder("S", 0, 4294967295u) == "S/s0-r4294967295");

  const std::string manifest = read_data("tv_log_006_manifest.json");
  REQUIRE(sha_hex(manifest) == "a1ae16f84fd559d176652b7c165273f29a2beadc4a3a5ef5a561d9d8b4cf2b8d");
  const std::string done = sim::log::done_text("OK", kResultHash, sha_hex(manifest));
  CHECK(done.size() == 168);
  CHECK(sha_hex(done) == "102420068b2ded064b746760dc2e3dd2354a4a6be6f2583dc5e60f1a0ac65c77");
  CHECK(done == "status=OK\nresult_hash=19137c4d933226080171bfd879d0b9ddab5270bba99c6116bc6fe0343eb6ea24\n"
                "manifest_sha256=a1ae16f84fd559d176652b7c165273f29a2beadc4a3a5ef5a561d9d8b4cf2b8d\n");
}
