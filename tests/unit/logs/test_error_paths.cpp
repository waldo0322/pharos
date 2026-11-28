// SPDX-License-Identifier: MIT
// tests/unit/logs/test_error_paths.cpp. Error paths of the record bus and of FINALIZE (CH12 12.1.3, 12.2.1, 12.2.7,
// Algorithm 12.1, REQ-LOG-002): write, close and creation failures of the files, hostile strings and edge numbers at
// every entry point, and the row assembler's ordering and misuse rules. Write and close failures are injected with a
// byte-range lock held through a second handle (file_lock.hpp).
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/records/row_builder.hpp"
#include "file_lock.hpp"
#include "logs_test_util.hpp"

namespace fs = std::filesystem;
namespace rec = sim::core::records;
namespace fid = sim::core::file_id;
using logs_test::cells_of;
using logs_test::lines_of;
using logs_test::make_run;
using logs_test::part_of;
using logs_test::read_file;
using logs_test::rule_of;
using logs_test::valid_row;
using sim::core::Cell;
using sim::log::LogLevel;
using sim::log::RunStatus;

namespace {

std::set<std::string> names_in(const fs::path& dir) {
  std::set<std::string> s;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    s.insert(it->path().filename().string());
  }
  return s;
}

// REQ-LOG-002 for a folder without ".tmp": three DONE lines whose manifest hash is that of manifest.json.
bool valid_done_folder(const fs::path& dir) {
  if (!fs::is_regular_file(dir / "DONE") || !fs::is_regular_file(dir / "manifest.json")) return false;
  const auto l = lines_of(read_file(dir / "DONE"));
  return l.size() == 3 && l[0].starts_with("status=") && l[1].starts_with("result_hash=") &&
         l[2] == "manifest_sha256=" + logs_test::sha_hex(read_file(dir / "manifest.json"));
}

sim::core::StopRecord io_stop(sim::Time t, std::string_view file) {
  return sim::core::stop_of(
      sim::core::RunError{sim::core::ErrorClass::IO, t, "FILE_WRITE", sim::core::format_message("{}", file)});
}

const sim::core::StopRecord kUserStop = sim::core::stop_of_user(1, 0);

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Write, close and creation failures

TEST_CASE("errors: a write failure during the run is E-IO FILE_WRITE; log.files then describes the disk",
          "[logs][errors]") {
  auto r = make_run("err_write", LogLevel::L1);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L1));
  std::string rule = "no error";
  int rows = 0;
  {
    logs_test::FileLock lock(s.work_dir() / "events.csv");
    REQUIRE(lock.held());
    for (; rows < 100000 && rule == "no error"; ++rows) {
      rule = rule_of([&] {
        s.row(fid::kEvents, rec::EventRow(rec::Event::TRACK_INIT, rows).track(1).reason("CUE").i1(rows).view());
      });
    }
  }
  CHECK(rule == "FILE_WRITE:events.csv");
  CHECK(rows > 1000);   // the first 64 KiB write met the lock
  const sim::core::StopRecord stop = io_stop(rows, "events.csv");
  const sim::log::FinalResult fin = s.finalize(RunStatus::ABORT_IO, &stop, {});
  CHECK(fin.status == RunStatus::ABORT_IO);
  REQUIRE(fin.renamed);
  CHECK(valid_done_folder(r->dir));
  CHECK(r->manifest.status == RunStatus::ABORT_IO);
  CHECK(r->manifest.stop_rule == "FILE_WRITE");
  for (const sim::log::FileStats& f : r->manifest.files) {
    INFO(f.path);
    const std::string disk = read_file(r->dir / f.path);
    CHECK(f.bytes == disk.size());
    CHECK(sim::hash::to_hex(f.sha256) == logs_test::sha_hex(disk));
  }
  CHECK(lines_of(read_file(r->dir / "summary.csv")).size() == 126);
}

TEST_CASE("errors: a close failure in FINALIZE turns an OK run into ABORT_IO; written rows stay (CH12 12.1.3)",
          "[logs][errors]") {
  auto r = make_run("err_close", LogLevel::L1);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L1));
  s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag("SCN-BLAIR-T1").view());
  s.emit_run_metrics(logs_test::evaluator_rows());
  sim::log::FinalResult fin{};
  {
    logs_test::FileLock lock(s.work_dir() / "summary.csv");   // the 125 rows fit the buffer: written at close
    REQUIRE(lock.held());
    fin = s.finalize(RunStatus::OK, nullptr, {});
  }
  const fs::path d = fin.renamed ? r->dir : sim::log::work_folder(r->dir);
  CHECK(fin.status == RunStatus::ABORT_IO);
  CHECK(r->manifest.status == RunStatus::ABORT_IO);
  CHECK(r->manifest.stop_code == "E-IO");
  CHECK(r->manifest.stop_rule == "FILE_WRITE");
  REQUIRE(fs::is_regular_file(d / "DONE"));
  CHECK(lines_of(read_file(d / "DONE"))[0] == "status=ABORT_IO");
  CHECK(lines_of(read_file(d / "events.csv")).back() == "7,4000000,RUN_END,,ENGINE,,,,,OK,,,,,,,");
  for (const sim::log::FileStats& f : r->manifest.files) {
    INFO(f.path);
    CHECK(f.bytes == fs::file_size(d / f.path));
  }
  REQUIRE(s.final_stop() != nullptr);
  CHECK(s.final_stop()->rule == "FILE_WRITE");
}

TEST_CASE("errors: a final run file cannot be written or the card writer throws",
          "[logs][errors]") {
  for (const char* blocked : {"manifest.json", "model_card.md", "README.txt", "DONE.part", "DONE"}) {
    INFO(blocked);
    auto r = make_run(std::string("err_block_") + blocked, LogLevel::L0, {},
                      [](std::string_view) { return std::string("card\n"); });
    auto& s = *r->sink;
    s.begin_run(logs_test::view_for(LogLevel::L0));
    s.emit_run_metrics(logs_test::evaluator_rows());
    fs::create_directory(s.work_dir() / blocked);
    const sim::log::FinalResult fin = s.finalize(RunStatus::OK, nullptr, {});
    CHECK(fin.status == RunStatus::ABORT_IO);
    CHECK_FALSE(fin.renamed);
    CHECK_FALSE(fs::exists(r->dir));   // REQ-LOG-002: no folder without ".tmp" unless its DONE is valid
    CHECK(fs::exists(sim::log::work_folder(r->dir)));
    CHECK_FALSE(fs::is_regular_file(sim::log::work_folder(r->dir) / "DONE"));
  }
  auto r = make_run("err_card_throws", LogLevel::L0, {},
                    [](std::string_view) -> std::string { throw std::runtime_error("card"); });
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L0));
  s.emit_run_metrics(logs_test::evaluator_rows());
  const sim::log::FinalResult fin = s.finalize(RunStatus::OK, nullptr, {});
  CHECK(fin.status == RunStatus::ABORT_IO);
  CHECK_FALSE(fs::exists(r->dir));
  CHECK(names_in(sim::log::work_folder(r->dir)).count("DONE") == 0);
}

TEST_CASE("errors: other files and a subfolder in the run folder; log.files holds the CSV logs only", "[logs][errors]") {
  auto r = make_run("err_other_files", LogLevel::L1);
  auto& s = *r->sink;
  logs_test::write_file(s.work_dir() / "config.resolved.toml", "a = 1\n");
  fs::create_directories(s.work_dir() / "extra");
  logs_test::write_file(s.work_dir() / "extra" / "notes.csv", "x\n");
  s.begin_run(logs_test::view_for(LogLevel::L1));
  s.emit_run_metrics(logs_test::evaluator_rows());
  const sim::log::FinalResult fin = s.finalize(RunStatus::OK, nullptr, {});
  CHECK(fin.status == RunStatus::OK);
  REQUIRE(fin.renamed);
  CHECK(valid_done_folder(r->dir));
  CHECK(fs::exists(r->dir / "extra" / "notes.csv"));
  REQUIRE(r->manifest.files.size() == 6);
  for (const sim::log::FileStats& f : r->manifest.files) CHECK(f.path.ends_with(".csv"));
}

// ---------------------------------------------------------------------------------------------------------------------
// Hostile strings and edge numbers (CH12 12.2.1, 12.2.2)

TEST_CASE("errors: hostile strings never reach a file, through row, row_part and warn, at L0 and L3",
          "[logs][errors]") {
  const std::string hostile[] = {"a,b",  "a\"b", "a b", "a\rb", "a\nb", std::string("a\0b", 3), "\xEA\xB0\x80",
                                 "a\tb", "a;b",  "a/b", "a=b",  "a'b",  " ",                    "\xEF\xBB\xBFx",
                                 "a\\b", "a|b",  "(a)", "a*b",  "\x7F", "a\x01"};
  for (LogLevel level : {LogLevel::L0, LogLevel::L3}) {
    auto r = make_run(level == LogLevel::L0 ? "err_hostile_l0" : "err_hostile_l3", level);
    auto& s = *r->sink;
    s.begin_run(logs_test::view_for(level));
    for (const std::string& h : hostile) {
      INFO("string of " << h.size() << " bytes, first " << int(static_cast<unsigned char>(h[0])));
      CHECK(rule_of([&] { s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag(h).view()); }) ==
            "CSV_TOKEN:events.csv tag");
      CHECK(rule_of([&] {
              s.warn("W-PDEST", 5, rec::WarnArgs(sim::core::Source::TRACK_MGMT).tag(h).view());
            }) == "CSV_TOKEN:events.csv tag");
      std::vector<Cell> t = valid_row(*rec::log_schema(fid::kTracks));
      t[31] = Cell{std::string_view(h)};   // class_id through a part
      CHECK(rule_of([&] { s.row_part(fid::kTracks, rec::tracks_key(1), part_of(t, 32, 32)); }) ==
            "CSV_TOKEN:tracks.csv class_id");
    }
    CHECK(s.warn_count(5) == 0);   // a refused warning is not counted
    CHECK(s.open_rows() == 0);     // a refused part opens no row
    s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag("_.:+-").view());
    REQUIRE(s.finalize(RunStatus::ABORT_USER, &kUserStop, {}).renamed);
    if (level == LogLevel::L3) {
      const std::string ev = read_file(r->dir / "events.csv");
      const auto l = lines_of(ev);
      REQUIRE(l.size() == 3);
      CHECK(l[1] == "7,0,RUN_START,,ENGINE,,,,,,,,,,,,_.:+-");
      bool printable = true;
      for (char c : ev) printable = printable && (c == '\n' || (c >= 0x21 && c <= 0x7e));
      CHECK(printable);
    }
  }
}

TEST_CASE("errors: reals and integers at the edges, non-finite reals, wrong cell types through the bus",
          "[logs][errors]") {
  auto r = make_run("err_numbers", LogLevel::L3);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L3));
  // The builder must outlive the bus call: ev returns it, and the view is taken in the call's full expression.
  auto ev = [](double f1) { return rec::EventRow(rec::Event::TRUTH_SPAWN, 0).target(0).f1(f1); };
  s.row(fid::kEvents, ev(-0.0).view());
  s.row(fid::kEvents, ev(std::numeric_limits<double>::denorm_min()).view());
  s.row(fid::kEvents, ev(-std::numeric_limits<double>::max()).view());
  s.row(fid::kEvents, ev(1e5).view());
  s.row(fid::kEvents, rec::EventRow(rec::Event::LOOK_END, 0)
                          .job(std::numeric_limits<std::uint64_t>::max())
                          .i1(std::numeric_limits<std::int64_t>::min())
                          .i2(std::numeric_limits<std::int64_t>::max())
                          .view());
  CHECK(rule_of([&] { s.row(fid::kEvents, ev(std::nan("")).view()); }) == "NONFINITE:events.csv f1");
  CHECK(rule_of([&] { s.row(fid::kEvents, ev(std::numeric_limits<double>::infinity()).view()); }) ==
        "NONFINITE:events.csv f1");
  CHECK(rule_of([&] { s.row(fid::kEvents, ev(-std::numeric_limits<double>::infinity()).view()); }) ==
        "NONFINITE:events.csv f1");
  std::vector<Cell> e = valid_row(*rec::log_schema(fid::kEvents));
  e[2] = Cell{std::string_view("RUN_START")};
  e[4] = Cell{std::string_view("ENGINE")};
  e[5] = Cell{std::uint64_t{1}};   // target_id is int64
  CHECK(rule_of([&] { s.row(fid::kEvents, logs_test::view_of(fid::kEvents, e)); }) ==
        "INTERNAL:events.csv target_id: cell type");
  e[5] = Cell{};
  e[2] = Cell{std::string_view("run_start")};   // an enum token in another case
  CHECK(rule_of([&] { s.row(fid::kEvents, logs_test::view_of(fid::kEvents, e)); }) ==
        "INTERNAL:events.csv event: token outside the schema");
  REQUIRE(s.finalize(RunStatus::ABORT_USER, &kUserStop, {}).renamed);
  const auto l = lines_of(read_file(r->dir / "events.csv"));
  REQUIRE(l.size() == 7);
  CHECK(l[1] == "7,0,TRUTH_SPAWN,1,TARGET_SIM,0,,,,,,,,0,,,");
  CHECK(l[2] == "7,0,TRUTH_SPAWN,1,TARGET_SIM,0,,,,,,,,5e-324,,,");
  CHECK(l[3] == "7,0,TRUTH_SPAWN,1,TARGET_SIM,0,,,,,,,,-1.7976931348623157e+308,,,");
  CHECK(l[4] == "7,0,TRUTH_SPAWN,1,TARGET_SIM,0,,,,,,,,1e+05,,,");
  CHECK(l[5] == "7,0,LOOK_END,2,DISPATCHER,,,18446744073709551615,,,,-9223372036854775808,9223372036854775807,,,,");
}

// ---------------------------------------------------------------------------------------------------------------------
// Row assembler through the bus

TEST_CASE("errors: rows closed out of order keep the close order; a dwell's truth rows come in TargetId order",
          "[logs][errors][assembler]") {
  auto r = make_run("err_order", LogLevel::L3);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L3));
  std::vector<Cell> row = valid_row(*rec::log_schema(fid::kLooks));
  for (std::uint64_t job : {5u, 3u, 4u}) {
    row[1] = Cell{job};
    s.row_part(fid::kLooks, rec::looks_key(job, 1), part_of(row, 61, 125));
  }
  for (std::uint64_t job : {4u, 5u, 3u}) {
    row[1] = Cell{job};
    s.row_part(fid::kLooks, rec::looks_key(job, 1), part_of(row, 2, 60));
  }
  CHECK(s.open_rows() == 3);
  for (std::uint64_t job : {4u, 5u, 3u}) s.row_close(fid::kLooks, rec::looks_key(job, 1));
  CHECK(s.open_rows() == 0);
  // Truth parts first (targets 7, 2, 4294967294, and a 24 - 45 part for target 3), then the dwell columns.
  const std::vector<Cell> d = valid_row(*rec::log_schema(fid::kDwells));
  const sim::DwellKey dk{2'000'000, 1};
  for (std::uint32_t target : {7u, 2u, 4294967294u}) {
    s.row_part(fid::kDwells, rec::dwell_truth_key(9, 1, dk, target), part_of(d, 25, 45));
    s.row_part(fid::kDwells, rec::dwell_truth_key(9, 1, dk, target), part_of(d, 24, 24));
  }
  s.row_part(fid::kDwells, rec::dwell_truth_key(9, 1, dk, 3), part_of(d, 24, 45));
  s.row_part(fid::kDwells, rec::dwell_key(9, 1, dk), part_of(d, 17, 20));
  s.row_part(fid::kDwells, rec::dwell_key(9, 1, dk), part_of(d, 2, 16));
  CHECK(s.open_rows() == 1);
  s.row_close(fid::kDwells, rec::dwell_key(9, 1, dk));
  REQUIRE(s.finalize(RunStatus::ABORT_USER, &kUserStop, {}).renamed);
  const auto looks = lines_of(read_file(r->dir / "looks.csv"));
  REQUIRE(looks.size() == 4);
  CHECK(cells_of(looks[1])[1] == "4");
  CHECK(cells_of(looks[2])[1] == "5");
  CHECK(cells_of(looks[3])[1] == "3");
  const auto dw = lines_of(read_file(r->dir / "dwells.csv"));
  REQUIRE(dw.size() == 5);
  const char* want_target[] = {"2", "3", "7", "4294967294"};
  for (std::size_t i = 0; i < 4; ++i) {
    const auto c = cells_of(dw[i + 1]);
    REQUIRE(c.size() == 45);
    CHECK(c[20] == "4");                  // n_rows
    CHECK(c[21] == std::to_string(i));    // row
    CHECK(c[22] == want_target[i]);       // truth_target_id
  }
}

TEST_CASE("errors: rows never closed are dropped by a stopped run and stop an OK run at emit_run_metrics",
          "[logs][errors][assembler]") {
  for (int ok = 0; ok < 2; ++ok) {
    INFO("OK run " << ok);
    auto r = make_run(ok ? "err_open_ok" : "err_open_abort", LogLevel::L3);
    auto& s = *r->sink;
    s.begin_run(logs_test::view_for(LogLevel::L3));
    const sim::DwellKey dk{1'000'000, 0};
    s.row_part(fid::kLooks, rec::looks_key(1, 1), part_of(valid_row(*rec::log_schema(fid::kLooks)), 2, 37));
    s.row_part(fid::kTracks, rec::tracks_key(1), part_of(valid_row(*rec::log_schema(fid::kTracks)), 2, 20));
    s.row_part(fid::kDetections, rec::detection_key(1),
               part_of(valid_row(*rec::log_schema(fid::kDetections)), 2, 23));
    s.row_part(fid::kUpdates, rec::update_key(1, 1), part_of(valid_row(*rec::log_schema(fid::kUpdates)), 2, 50));
    s.row_part(fid::kDwells, rec::dwell_key(1, 1, dk), part_of(valid_row(*rec::log_schema(fid::kDwells)), 2, 16));
    s.row_part(fid::kDwells, rec::dwell_truth_key(2, 1, dk, 0),
               part_of(valid_row(*rec::log_schema(fid::kDwells)), 24, 45));
    CHECK(s.open_rows() == 6);
    if (ok) {
      CHECK(rule_of([&] { s.emit_run_metrics(logs_test::evaluator_rows()); })
                .starts_with("INTERNAL:summary.csv multi-producer rows still open"));
      CHECK(s.hasher().stream(sim::core::StreamId::EVAL).records() == 0);
    }
    const sim::core::StopRecord stop = sim::core::stop_of_other_exception(4'000'000);
    REQUIRE(s.finalize(RunStatus::ABORT_RESOURCE, &stop, {}).renamed);
    for (const char* f : {"looks.csv", "tracks.csv", "detections.csv", "updates.csv", "dwells.csv"}) {
      INFO(f);
      CHECK(lines_of(read_file(r->dir / f)).size() == 1);
    }
  }
}

TEST_CASE("errors: misuse of dwell keys and column ranges is E-RES INTERNAL", "[logs][errors][assembler]") {
  auto r = make_run("err_misuse", LogLevel::L3);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L3));
  const std::vector<Cell> d = valid_row(*rec::log_schema(fid::kDwells));
  const sim::DwellKey dk{1'000'000, 0};
  s.row_part(fid::kDwells, rec::dwell_truth_key(1, 1, dk, 0), part_of(d, 24, 45));
  CHECK(rule_of([&] { s.row_close(fid::kDwells, rec::dwell_key(1, 1, dk)); })
            .starts_with("INTERNAL:dwells.csv row_close of a dwell without its columns"));
  const std::string twice =
      rule_of([&] { s.row_part(fid::kDwells, rec::dwell_truth_key(1, 1, dk, 0), part_of(d, 30, 31)); });
  CHECK(twice.starts_with("INTERNAL:dwells.csv "));
  CHECK(twice.ends_with(": column sent twice for one key"));
  CHECK(rule_of([&] { s.row_part(fid::kDwells, rec::dwell_truth_key(1, 1, dk, 5), part_of(d, 23, 45)); })
            .starts_with("INTERNAL:dwells.csv truth-row part outside columns 24 - 45"));
  CHECK(rule_of([&] { s.row_part(fid::kDwells, rec::dwell_key(1, 1, dk), part_of(d, 17, 22)); })
            .starts_with("INTERNAL:dwells.csv dwell part outside columns 2 - 20"));
  // seq outside 1 + TargetId: 0xFFFFFFFF is "no target", 2^40 is no TargetId.
  const std::size_t open = s.open_rows();
  for (std::uint64_t seq : {std::uint64_t{0xFFFFFFFFu} + 1u, std::uint64_t{1} << 40}) {
    INFO("seq " << seq);
    CHECK(rule_of([&] { s.row_part(fid::kDwells, sim::core::RowKey{3, 1, dk, seq}, part_of(d, 24, 45)); }) ==
          "INTERNAL:dwells.csv truth-row seq is not 1 + a TargetId");
  }
  CHECK(s.open_rows() == open);   // a refused part opens no row
  s.row_part(fid::kDwells, rec::dwell_key(3, 1, dk), part_of(d, 2, 20));
  s.row_part(fid::kDwells, rec::dwell_truth_key(3, 1, dk, 0xFFFFFFFEu), part_of(d, 24, 45));   // the last TargetId
  s.row_close(fid::kDwells, rec::dwell_key(3, 1, dk));
  REQUIRE(s.finalize(RunStatus::ABORT_USER, &kUserStop, {}).renamed);
  const auto dw = lines_of(read_file(r->dir / "dwells.csv"));
  REQUIRE(dw.size() == 2);
  CHECK(cells_of(dw[1])[22] == "4294967294");
}
