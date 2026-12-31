// SPDX-License-Identifier: MIT
// tests/unit/logs/test_finalize.cpp. FINALIZE_RUN (CH12 Algorithm 12.1): run folder and DONE (REQ-LOG-002), file sets
// per status (CH12 12.1.2), the summary row forms, the ERROR and RUN_END rows (Algorithm 12.1), manifest and
// model card hand-over, overwrite and rename retry, and DONE against its manifest (12.1.3).
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "core/records/row_builder.hpp"
#include "core/serial/json.hpp"
#include "log/run_folder.hpp"
#include "logs_test_util.hpp"

namespace fs = std::filesystem;
namespace rec = sim::core::records;
namespace fid = sim::core::file_id;
using logs_test::make_run;
using logs_test::read_file;
using sim::log::LogLevel;
using sim::log::RunStatus;

namespace {

std::set<std::string> names_in(const fs::path& dir) {
  std::set<std::string> s;
  for (const auto& e : fs::directory_iterator(dir)) s.insert(e.path().filename().string());
  return s;
}

sim::core::StopRecord stop_record(std::string_view status, sim::Time t, std::string_view code, std::string_view rule,
                                  sim::core::Source src) {
  sim::core::StopRecord s{status, t, code, rule, sim::core::StopText(), src};
  s.message.append(rule);
  return s;
}

void run_start(sim::log::LogSink& s) {
  s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag("SCN-BLAIR-T1").view());
}

}  // namespace

TEST_CASE("finalize OK: DONE, manifest, log.files, RUN_END at T_end, folder renamed (REQ-LOG-002)",
          "[logs][finalize]") {
  auto r = make_run("fin_ok_\uc2e4\ud589", LogLevel::L2);
  r->manifest.bytes = "{\n  \"x\": 1\n}\n";
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L2));
  run_start(s);
  s.emit_run_metrics(logs_test::evaluator_rows());
  const std::pair<std::string, double> perf[] = {{"gui.frames", 12.0}};
  const sim::log::FinalResult fin = s.finalize(RunStatus::OK, nullptr, perf);
  CHECK(fin.status == RunStatus::OK);
  CHECK(fin.renamed);
  CHECK_FALSE(fs::exists(sim::log::work_folder(r->dir)));
  CHECK(names_in(r->dir) == std::set<std::string>{"DONE", "README.txt", "manifest.json", "summary.csv", "quant.csv", "targets.csv",
                                                 "tracks.csv", "events.csv", "eval_events.csv", "looks.csv",
                                                 "truth.csv", "grid_err.csv"});
  const std::string done = read_file(r->dir / "DONE");
  CHECK(done == "status=OK\nresult_hash=" + r->manifest.result_hex + "\nmanifest_sha256=" +
                    logs_test::sha_hex(r->manifest.bytes) + "\n");
  CHECK(read_file(r->dir / "manifest.json") == r->manifest.bytes);
  CHECK(r->manifest.calls == 1);
  CHECK(r->manifest.status == RunStatus::OK);
  CHECK_FALSE(r->manifest.had_stop);
  CHECK(r->manifest.records[4] == 125);   // eval stream: the METRIC records
  // log.files: the CSV logs in path order, their rows, sizes and hashes as on disk.
  REQUIRE(r->manifest.files.size() == 9);
  for (std::size_t i = 0; i < r->manifest.files.size(); ++i) {
    const sim::log::FileStats& f = r->manifest.files[i];
    INFO(f.path);
    if (i > 0) CHECK(r->manifest.files[i - 1].path < f.path);
    const std::string bytes = read_file(r->dir / f.path);
    CHECK(f.bytes == bytes.size());
    CHECK(sim::hash::to_hex(f.sha256) == logs_test::sha_hex(bytes));
    CHECK(f.sha256 == f.sha256_content);
    CHECK(f.rows + 1 == logs_test::lines_of(bytes).size());
  }
  CHECK(fin.result_hash != decltype(fin.result_hash){});
  const auto events = logs_test::lines_of(read_file(r->dir / "events.csv"));
  REQUIRE(events.size() == 3);
  CHECK(events[2] == "7,4000000,RUN_END,,ENGINE,,,,,OK,,,,,,,");
  const auto summary = logs_test::lines_of(read_file(r->dir / "summary.csv"));
  REQUIRE(summary.size() == 126);
  const std::string h16 = r->manifest.result_hex.substr(0, 16);
  CHECK(summary[1] == "7,OK," + h16 + ",1,FAIL_FRAC,ALL,RATIO,1,2,,0.5,2");
  CHECK(summary[10] == "7,OK," + h16 + ",10,RMSE_POS_M,ALL,RMS,8,2,,2,2");
  CHECK(summary[8] == "7,OK," + h16 + ",8,W_SUCCESS_SUM,ALL,MEAN,,,0.5,0.5,1");
  CHECK(summary[28] == "7,OK," + h16 + ",28,LATENESS_Q0_US,ALL,QUANT,,,,-998000,2");
  CHECK(summary[85] == "7,OK," + h16 + ",,N_TARGETS,ALL,COUNT,,,,1,1");   // after the 84 metric rows
  CHECK(s.finalize(RunStatus::ABORT_IO, nullptr, {}).status == RunStatus::OK);   // once: the first result stays
}

TEST_CASE("finalize ABORT: summary ABORT form, ERROR row before RUN_END, run-end files header only",
          "[logs][finalize]") {
  auto r = make_run("fin_abort_num", LogLevel::L1);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L1));
  run_start(s);
  const auto stop = stop_record("ABORT_NUMERIC", 1'500'000, "E-NUM", "NONFINITE", sim::core::Source::SENSOR);
  const sim::log::FinalResult fin = s.finalize(RunStatus::ABORT_NUMERIC, &stop, {});
  CHECK(fin.status == RunStatus::ABORT_NUMERIC);
  CHECK(fin.renamed);
  const auto events = logs_test::lines_of(read_file(r->dir / "events.csv"));
  REQUIRE(events.size() == 4);
  CHECK(events[2] == "7,1500000,ERROR,,SENSOR,,,,,NONFINITE,E-NUM,,,,,,");
  CHECK(events[3] == "7,1500000,RUN_END,,ENGINE,,,,,ABORT_NUMERIC,,,,,,,");
  const auto summary = logs_test::lines_of(read_file(r->dir / "summary.csv"));
  REQUIRE(summary.size() == 126);
  const std::string h16 = r->manifest.result_hex.substr(0, 16);
  CHECK(summary[1] == "7,ABORT_NUMERIC," + h16 + ",1,FAIL_FRAC,ALL,RATIO,,,,,0");
  CHECK(summary[125] == "7,ABORT_NUMERIC," + h16 + ",,WARN_COUNT,W-NEESPD,COUNT,,,,,0");
  for (const char* f : {"tracks.csv", "targets.csv", "quant.csv"}) {
    INFO(f);
    CHECK(logs_test::lines_of(read_file(r->dir / f)).size() == 1);
  }
  CHECK(r->manifest.had_stop);
  CHECK(r->manifest.stop_rule == "NONFINITE");
  CHECK(logs_test::lines_of(read_file(r->dir / "DONE"))[0] == "status=ABORT_NUMERIC");
}

TEST_CASE("finalize ABORT_USER and stops before the first instant", "[logs][finalize]") {
  {
    auto r = make_run("fin_abort_user", LogLevel::L1);
    r->sink->begin_run(logs_test::view_for(LogLevel::L1));
    const sim::core::StopRecord stop = sim::core::stop_of_user(2'000'000, 3);
    REQUIRE(r->sink->finalize(RunStatus::ABORT_USER, &stop, {}).renamed);
    const auto events = logs_test::lines_of(read_file(r->dir / "events.csv"));
    REQUIRE(events.size() == 2);   // no ERROR row: run.stop.code is null
    CHECK(events[1] == "7,2000000,RUN_END,,ENGINE,,,,,ABORT_USER,,,,,,,");
  }
  {
    // MXCSR_START before begin_run: FINALIZE creates the level's files itself (log_api.hpp).
    auto r = make_run("fin_abort_before_wire", LogLevel::L3);
    const auto stop = stop_record("ABORT_RESOURCE", -1, "E-RES", "MXCSR_START", sim::core::Source::ENGINE);
    REQUIRE(r->sink->finalize(RunStatus::ABORT_RESOURCE, &stop, {}).renamed);
    CHECK(names_in(r->dir).size() == 3 + 12);   // DONE, README, manifest and the twelve L3 CSV logs
    const auto events = logs_test::lines_of(read_file(r->dir / "events.csv"));
    REQUIRE(events.size() == 3);
    CHECK(events[1] == "7,0,ERROR,,ENGINE,,,,,MXCSR_START,E-RES,,,,,,");   // t_us -1 is written as 0
    CHECK(events[2] == "7,0,RUN_END,,ENGINE,,,,,ABORT_RESOURCE,,,,,,,");
    CHECK(read_file(r->dir / "looks.csv") == std::string(rec::log_schema(fid::kLooks)->header) + "\n");
  }
}

TEST_CASE("finalize REJECTED: DONE, manifest and a header-only summary.csv (CH12 12.1.2)", "[logs][finalize]") {
  bool card_called = false;
  auto r = make_run("fin_rejected", LogLevel::L3, {}, [&](std::string_view) {
    card_called = true;
    return std::string("card");
  });
  const sim::log::FinalResult fin = r->sink->finalize(RunStatus::REJECTED, nullptr, {});
  CHECK(fin.status == RunStatus::REJECTED);
  CHECK(fin.renamed);
  CHECK(fin.result_hash == decltype(fin.result_hash){});
  CHECK(names_in(r->dir) == std::set<std::string>{"DONE", "README.txt", "manifest.json", "summary.csv"});
  CHECK(read_file(r->dir / "summary.csv") == "run,status,result_hash16,e,metric,group,form,a,b,y,value,n\n");
  CHECK(read_file(r->dir / "DONE") ==
        "status=REJECTED\nresult_hash=\nmanifest_sha256=" + logs_test::sha_hex(r->manifest.bytes) + "\n");
  REQUIRE(r->manifest.files.size() == 1);
  CHECK(r->manifest.files[0].rows == 0);
  CHECK_FALSE(card_called);
}

TEST_CASE("finalize: OK without emit_run_metrics is recorded as an internal stop", "[logs][finalize]") {
  auto r = make_run("fin_no_metrics", LogLevel::L0);
  r->sink->begin_run(logs_test::view_for(LogLevel::L0));
  const sim::log::FinalResult fin = r->sink->finalize(RunStatus::OK, nullptr, {});
  CHECK(fin.status == RunStatus::ABORT_RESOURCE);
  CHECK(r->manifest.stop_rule == "INTERNAL");
  CHECK(logs_test::lines_of(read_file(r->dir / "DONE"))[0] == "status=ABORT_RESOURCE");
}

TEST_CASE("finalize: manifest schema failure, model card, failing manifest writer", "[logs][finalize]") {
  {
    auto r = make_run("fin_card", LogLevel::L0, {}, [](std::string_view m) { return "card of " + std::string(m); });
    r->sink->begin_run(logs_test::view_for(LogLevel::L0));
    r->sink->emit_run_metrics(logs_test::evaluator_rows());
    REQUIRE(r->sink->finalize(RunStatus::OK, nullptr, {}).renamed);
    CHECK(read_file(r->dir / "model_card.md") == "card of {}\n");
    const auto guide = read_file(r->dir / "README.txt");
    CHECK(guide.find("Optional export (model_card.tex): The same account in LaTeX, ready for a paper appendix.\n") != std::string::npos);
    CHECK(guide.find("\n  rcs_mean_m2 [square meters] Mean radar cross section when the target appeared.\n") != std::string::npos);
    CHECK(guide.find("\n  state [none] Final outcome. FAILED = Failed, CENSORED = Ended without scored failure, "
                     "EXCLUDED = Excluded.\n") != std::string::npos);
  }
  {
    auto r = make_run("fin_schema", LogLevel::L0, {}, [](std::string_view) { return std::string("card"); });
    r->manifest.schema_ok = false;
    r->sink->begin_run(logs_test::view_for(LogLevel::L0));
    r->sink->emit_run_metrics(logs_test::evaluator_rows());
    const sim::log::FinalResult fin = r->sink->finalize(RunStatus::OK, nullptr, {});
    CHECK(fin.status == RunStatus::ABORT_IO);
    CHECK(fin.renamed);
    CHECK(logs_test::lines_of(read_file(r->dir / "DONE"))[0] == "status=ABORT_IO");
    CHECK_FALSE(fs::exists(r->dir / "model_card.md"));
    // The summary rows were written with the status of their time and are not rewritten (CH12 12.1.3).
    CHECK(logs_test::lines_of(read_file(r->dir / "summary.csv"))[1].starts_with("7,OK,"));
  }
  {
    auto r = make_run("fin_manifest_throws", LogLevel::L0);
    r->manifest.throws = true;
    r->sink->begin_run(logs_test::view_for(LogLevel::L0));
    r->sink->emit_run_metrics(logs_test::evaluator_rows());
    const sim::log::FinalResult fin = r->sink->finalize(RunStatus::OK, nullptr, {});
    CHECK(fin.status == RunStatus::ABORT_IO);
    CHECK_FALSE(fin.renamed);
    CHECK_FALSE(fs::exists(r->dir));
    CHECK(fs::exists(sim::log::work_folder(r->dir) / "summary.csv"));
    CHECK_FALSE(fs::exists(sim::log::work_folder(r->dir) / "DONE"));   // a folder without DONE keeps .tmp
  }
}

TEST_CASE("finalize: --overwrite replaces an old folder; without it the old folder stays", "[logs][finalize]") {
  for (bool overwrite : {true, false}) {
    INFO("overwrite " << overwrite);
    auto r = make_run(overwrite ? "fin_overwrite" : "fin_no_overwrite", LogLevel::L0,
                      [&](sim::log::LogSinkSetup& s) { s.overwrite = overwrite; });
    fs::create_directories(r->dir);
    logs_test::write_file(r->dir / "old.txt", "old");
    r->sink->begin_run(logs_test::view_for(LogLevel::L0));
    r->sink->emit_run_metrics(logs_test::evaluator_rows());
    const sim::log::FinalResult fin = r->sink->finalize(RunStatus::OK, nullptr, {});
    CHECK(fin.renamed == overwrite);
    CHECK_FALSE(fs::exists(sim::log::trash_folder(r->dir)));
    if (overwrite) {
      CHECK(fin.status == RunStatus::OK);
      CHECK_FALSE(fs::exists(r->dir / "old.txt"));
      CHECK(fs::exists(r->dir / "DONE"));
    } else {
      CHECK(fin.status == RunStatus::ABORT_IO);
      CHECK(read_file(r->dir / "old.txt") == "old");
      CHECK(fs::exists(sim::log::work_folder(r->dir) / "DONE"));
    }
  }
}

TEST_CASE("publish_run_folder: a rename blocked for the whole call, with --overwrite and an old folder",
          "[logs][finalize]") {
  // Algorithm 12.1: 10 retries 100 ms apart, then the old folder comes back from .trash and .tmp keeps its DONE.
  auto r = make_run("fin_rename_blocked", LogLevel::L0, [](sim::log::LogSinkSetup& s) { s.overwrite = true; });
  auto& s = *r->sink;
  fs::create_directories(r->dir);
  logs_test::write_file(r->dir / "old.txt", "old");
  fs::create_directories(sim::log::trash_folder(r->dir));   // leftover from a completed replacement
  logs_test::write_file(sim::log::trash_folder(r->dir) / "stale.txt", "stale");
  s.begin_run(logs_test::view_for(LogLevel::L0));
  s.emit_run_metrics(logs_test::evaluator_rows());
  const fs::path held = s.work_dir() / "held.txt";
  logs_test::write_file(held, "x");
  std::ifstream f(held, std::ios::binary);   // an open file blocks the rename of its folder for the whole call
  REQUIRE(f.is_open());
  const auto t0 = std::chrono::steady_clock::now();
  const sim::log::FinalResult fin = s.finalize(RunStatus::OK, nullptr, {});
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  const sim::log::RenameOutcome blocked = sim::log::publish_run_folder(r->dir, true);
  f.close();
  CHECK(fin.status == RunStatus::ABORT_IO);
  CHECK_FALSE(fin.renamed);
  CHECK(ms >= sim::log::kRenameRetries * sim::log::kRenameRetryMs);
  CHECK_FALSE(blocked.renamed);
  CHECK(blocked.retries == sim::log::kRenameRetries);
  CHECK(blocked.last.status == sim::platform::IoStatus::busy);
  CHECK(read_file(r->dir / "old.txt") == "old");   // the old results are back
  CHECK_FALSE(fs::exists(sim::log::trash_folder(r->dir)));
  CHECK(logs_test::lines_of(read_file(sim::log::work_folder(r->dir) / "DONE"))[0] == "status=OK");
  // The campaign's second attempt (CH12 12.10.4) once the file is closed.
  const sim::log::RenameOutcome again = sim::log::publish_run_folder(r->dir, true);
  CHECK(again.renamed);
  CHECK(again.retries == 0);
  CHECK(fs::exists(r->dir / "DONE"));
  CHECK_FALSE(fs::exists(r->dir / "old.txt"));
  CHECK_FALSE(fs::exists(sim::log::trash_folder(r->dir)));
  CHECK_FALSE(fs::exists(sim::log::work_folder(r->dir)));
}

TEST_CASE("publish_run_folder: failure to restore a displaced run keeps both sets of results", "[logs][finalize]") {
  const fs::path dir = logs_test::fresh_dir("fin_restore") / "run";
  const fs::path tmp = sim::log::work_folder(dir);
  const fs::path trash = sim::log::trash_folder(dir);
  REQUIRE(sim::log::open_work_folder(dir));
  fs::create_directory(dir);
  logs_test::write_file(dir / "old.txt", "old");
  logs_test::write_file(tmp / "DONE", "new");
  const sim::log::RenameSteps steps{
      [&](const fs::path& from, const fs::path& to) {
        if (from == tmp) fs::create_directory(dir);   // another writer took the destination
        return sim::platform::rename_write_through(from, to);
      },
      [](int) {}};
  const auto out = sim::log::publish_run_folder(dir, true, steps);
  CHECK_FALSE(out.renamed);
  CHECK_FALSE(out.last.ok());
  REQUIRE(out.restore);
  CHECK_FALSE(out.restore->ok());
  CHECK(read_file(trash / "old.txt") == "old");
  CHECK(read_file(tmp / "DONE") == "new");
  CHECK(fs::is_empty(dir));
}

TEST_CASE("remove_tree: a deletion that stops at an open file leaves no DONE", "[logs][finalize]") {
  const fs::path dir = logs_test::fresh_dir("fin_remove") / "run";
  fs::create_directories(dir);
  logs_test::write_file(dir / "config.resolved.toml", "c");
  logs_test::write_file(dir / "DONE", "d");
  {
    std::ifstream held(dir / "config.resolved.toml");
    REQUIRE(held.is_open());
    CHECK(sim::log::remove_tree(dir).status == sim::platform::IoStatus::busy);
    CHECK_FALSE(fs::exists(dir / "DONE"));
    CHECK(fs::exists(dir / "config.resolved.toml"));
  }
  CHECK(sim::log::remove_tree(dir).ok());
  CHECK_FALSE(fs::exists(dir));
  CHECK(sim::log::remove_tree(dir).ok());
  fs::create_directories(dir / "DONE" / "below");   // a folder of this name does not stop the deletion
  CHECK(sim::log::remove_tree(dir).ok());
  CHECK_FALSE(fs::exists(dir));
}

TEST_CASE("publish_run_folder: an existing target without --overwrite is not retried", "[logs][finalize]") {
  const fs::path dir = logs_test::fresh_dir("fin_rename_exists") / "run";
  REQUIRE(sim::log::open_work_folder(dir));
  fs::create_directories(dir);
  const auto t0 = std::chrono::steady_clock::now();
  const sim::log::RenameOutcome out = sim::log::publish_run_folder(dir, false);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  CHECK_FALSE(out.renamed);
  CHECK(out.retries == 0);
  CHECK(out.last.status == sim::platform::IoStatus::failed);
  CHECK(out.last.os_error == 183u);   // ERROR_ALREADY_EXISTS
  CHECK(ms < sim::log::kRenameRetryMs);
  CHECK(fs::exists(sim::log::work_folder(dir)));
}

TEST_CASE("publish_run_folder: busy twice, then the rename succeeds (retry path without the wall clock)",
          "[logs][finalize]") {
  const fs::path dir = logs_test::fresh_dir("fin_rename_seam") / "run";
  std::vector<std::pair<fs::path, fs::path>> renames;
  std::vector<int> waits;
  int busy_left = 2;
  const sim::log::RenameSteps steps{
      [&](const fs::path& from, const fs::path& to) {
        renames.emplace_back(from, to);
        if (busy_left > 0) {
          --busy_left;
          return sim::platform::IoResult{sim::platform::IoStatus::busy, 32u};   // ERROR_SHARING_VIOLATION
        }
        return sim::platform::IoResult{};
      },
      [&](int ms) { waits.push_back(ms); }};
  const sim::log::RenameOutcome out = sim::log::publish_run_folder(dir, false, steps);
  CHECK(out.renamed);
  CHECK(out.retries == 2);
  CHECK(waits == std::vector<int>{sim::log::kRenameRetryMs, sim::log::kRenameRetryMs});
  REQUIRE(renames.size() == 3);
  for (const auto& [from, to] : renames) {
    CHECK(from == sim::log::work_folder(dir));
    CHECK(to == dir);
  }
  // A trailing separator names the same folder.
  renames.clear();
  const sim::log::RenameOutcome slash = sim::log::publish_run_folder(fs::path(dir) += L"/", false, steps);
  CHECK(slash.renamed);
  REQUIRE(renames.size() == 1);
  CHECK(renames[0].first == sim::log::work_folder(dir));
  CHECK(renames[0].second == dir);
}

TEST_CASE("publish_run_folder: the .trash deletes retry a busy failure like the rename (Algorithm 12.1)",
          "[logs][finalize]") {
  // Seam: the leftover .trash is busy twice, then deleted; the rename and the second delete go through at once.
  const fs::path dir = logs_test::fresh_dir("fin_trash_seam") / "run";
  REQUIRE(sim::log::open_work_folder(dir));
  fs::create_directories(sim::log::trash_folder(dir));
  std::vector<fs::path> removes;
  std::vector<int> waits;
  int busy_left = 2;
  const sim::log::RenameSteps steps{
      [](const fs::path& from, const fs::path& to) { return sim::platform::rename_write_through(from, to); },
      [&](int ms) { waits.push_back(ms); },
      [&](const fs::path& d) {
        removes.push_back(d);
        if (busy_left > 0) {
          --busy_left;
          return sim::platform::IoResult{sim::platform::IoStatus::busy, 32u};   // ERROR_SHARING_VIOLATION
        }
        return sim::log::remove_tree(d);
      }};
  const sim::log::RenameOutcome out = sim::log::publish_run_folder(dir, false, steps);
  CHECK(out.renamed);
  CHECK(out.retries == 0);
  CHECK(out.delete_retries == 2);
  CHECK_FALSE(out.trash_left);
  CHECK(waits == std::vector<int>{sim::log::kRenameRetryMs, sim::log::kRenameRetryMs});
  REQUIRE(removes.size() == 3);
  for (const fs::path& d : removes) CHECK(d == sim::log::trash_folder(dir));
  CHECK_FALSE(fs::exists(sim::log::trash_folder(dir)));
  CHECK(fs::is_directory(dir));

  // A failure that is not busy is not retried.
  const fs::path dir2 = logs_test::fresh_dir("fin_trash_failed") / "run";
  REQUIRE(sim::log::open_work_folder(dir2));
  fs::create_directories(sim::log::trash_folder(dir2));
  waits.clear();
  const sim::log::RenameSteps failing{steps.rename, steps.wait, [](const fs::path&) {
                                        return sim::platform::IoResult{sim::platform::IoStatus::failed, 2u};
                                      }};
  const sim::log::RenameOutcome out2 = sim::log::publish_run_folder(dir2, false, failing);
  CHECK(out2.renamed);
  CHECK(out2.delete_retries == 0);
  CHECK(out2.trash_left);
  CHECK(waits.empty());
}

TEST_CASE("publish_run_folder: a .trash held open by another reader is retried, left, and deleted by the next call",
          "[logs][finalize]") {
  // The real delete (remove_tree): a file of the leftover .trash is open (as a sync client or an indexer holds a new
  // file for a moment), so the delete fails with a sharing failure on every attempt; the run folder is still
  // published, and the next publication of the same folder deletes the .trash once the file is closed.
  const fs::path dir = logs_test::fresh_dir("fin_trash_held") / "run";
  REQUIRE(sim::log::open_work_folder(dir));
  const fs::path trash = sim::log::trash_folder(dir);
  fs::create_directories(trash);
  logs_test::write_file(trash / "held.csv", "x");
  std::vector<int> waits;
  const sim::log::RenameSteps steps{
      [](const fs::path& from, const fs::path& to) { return sim::platform::rename_write_through(from, to); },
      [&](int ms) { waits.push_back(ms); }};   // no sleep: the file stays open for the whole call
  sim::log::RenameOutcome out;
  {
    std::ifstream f(trash / "held.csv", std::ios::binary);
    REQUIRE(f.is_open());
    CHECK(sim::log::remove_tree(trash).status == sim::platform::IoStatus::busy);
    out = sim::log::publish_run_folder(dir, false, steps);
  }
  CHECK(out.renamed);
  CHECK(out.delete_retries == 2 * sim::log::kRenameRetries);   // the first and the last delete, 10 retries each
  CHECK(waits.size() == static_cast<std::size_t>(2 * sim::log::kRenameRetries));
  CHECK(out.trash_left);
  CHECK(fs::exists(trash));
  CHECK(fs::exists(dir));
  // Once the file is closed, the next publication of this folder deletes the leftover first.
  REQUIRE(sim::log::open_work_folder(dir));   // a new run of the same folder (its old folder is replaced)
  const sim::log::RenameOutcome again = sim::log::publish_run_folder(dir, true, steps);
  CHECK(again.renamed);
  CHECK(again.delete_retries == 0);
  CHECK_FALSE(again.trash_left);
  CHECK_FALSE(fs::exists(trash));
  CHECK(sim::log::remove_tree(trash).ok());   // a missing tree is no failure
}

TEST_CASE("work and trash folders sit next to the run folder, also for a trailing separator", "[logs][finalize]") {
  CHECK(sim::log::work_folder(fs::path("out") / "SCN" / "s1-r00000").filename() == "s1-r00000.tmp");
  CHECK(sim::log::work_folder(fs::path("out/SCN/s1-r00000/")).generic_string() == "out/SCN/s1-r00000.tmp");
  CHECK(sim::log::trash_folder(fs::path("out/SCN/s1-r00000//")).generic_string() == "out/SCN/s1-r00000.trash");
}

TEST_CASE("DONE against the manifest it authenticates: the check every reader shares (CH12 12.1.3, 12.7.5)",
          "[logs][finalize]") {
  using sim::serial::Value;
  const std::string hash(64, 'a');
  const std::string sha(64, 'c');
  // A manifest of an OK run: run.status and results.result_hash are the DONE lines.
  Value m = Value::object();
  Value run = Value::object();
  run.set("status", Value::string("OK"));
  m.set("run", std::move(run));
  Value results = Value::object();
  results.set("result_hash", Value::string(hash));
  m.set("results", std::move(results));
  const std::optional<sim::log::DoneLines> ok = sim::log::parse_done(sim::log::done_text("OK", hash, sha));
  REQUIRE(ok.has_value());
  CHECK_FALSE(sim::log::done_contradiction(*ok, m).has_value());
  // The first member DONE contradicts, as a JSON Pointer: run.status first, then results.
  CHECK(sim::log::done_contradiction(sim::log::DoneLines{"ABORT_USER", hash, sha}, m) == "/run/status");
  CHECK(sim::log::done_contradiction(sim::log::DoneLines{"ABORT_USER", std::string(64, 'b'), sha}, m) ==
        "/run/status");
  CHECK(sim::log::done_contradiction(sim::log::DoneLines{"OK", std::string(64, 'b'), sha}, m) ==
        "/results/result_hash");
  Value no_status = m;
  no_status.find("run")->erase("status");
  CHECK(sim::log::done_contradiction(*ok, no_status) == "/run/status");
  Value number_status = m;
  number_status.find("run")->set("status", Value::integer(0));
  CHECK(sim::log::done_contradiction(*ok, number_status) == "/run/status");
  Value no_hash = m;
  no_hash.find("results")->erase("result_hash");
  CHECK(sim::log::done_contradiction(*ok, no_hash) == "/results/result_hash");
  // An OK run with results null or without results.
  Value null_results = m;
  null_results.set("results", Value::null());
  CHECK(sim::log::done_contradiction(*ok, null_results) == "/results");
  Value no_results = m;
  no_results.erase("results");
  CHECK(sim::log::done_contradiction(*ok, no_results) == "/results");
  // REJECTED (12.7.5): results is null, DONE has an empty result hash.
  const std::optional<sim::log::DoneLines> rejected = sim::log::parse_done(sim::log::done_text("REJECTED", "", sha));
  REQUIRE(rejected.has_value());
  null_results.find("run")->set("status", Value::string("REJECTED"));
  CHECK_FALSE(sim::log::done_contradiction(*rejected, null_results).has_value());
  CHECK(sim::log::done_contradiction(sim::log::DoneLines{"REJECTED", hash, sha}, null_results) == "/results");
  Value rejected_with_hash = m;
  rejected_with_hash.find("run")->set("status", Value::string("REJECTED"));
  CHECK(sim::log::done_contradiction(*rejected, rejected_with_hash) == "/results");
  no_results.find("run")->set("status", Value::string("REJECTED"));
  CHECK(sim::log::done_contradiction(*rejected, no_results) == "/results");
  CHECK(sim::log::done_contradiction(*rejected, m) == "/run/status");
}

namespace {

// H of the five streams without records (CH03 EQ-03-024/025, SHA256-RECORDS).
constexpr const char* kEmptyResultHash = "852eaef7f68636805e71a7df9b8884bc4b4caa91b61f26c44fb90bea9fe1d2e1";

struct SilentTap : sim::core::IRecordSink {
  void hash_record(sim::core::StreamId, std::span<const std::byte>) override {}
  void row(sim::core::FileId, const sim::core::RowView&) override {}
  void row_part(sim::core::FileId, const sim::core::RowKey&, const sim::core::RowPart&) override {}
  void row_close(sim::core::FileId, const sim::core::RowKey&) override {}
  void warn(std::string_view, sim::Time, const sim::core::RowView&) override {}
};

}  // namespace

TEST_CASE("finalize: a REJECTED run that FINALIZE turns into ABORT_IO has the 64 digits in DONE (CH12 12.1.3)",
          "[logs][finalize]") {
  {
    // The manifest fails its schema check (status changes after the CSV files are closed).
    auto r = make_run("fin_rejected_schema", LogLevel::L1);
    r->manifest.bytes = "{\"run\": {\"status\": \"ABORT_IO\"}}\n";
    r->manifest.schema_ok = false;
    const sim::log::FinalResult fin = r->sink->finalize(RunStatus::REJECTED, nullptr, {});
    CHECK(r->manifest.status == RunStatus::REJECTED);
    CHECK(fin.status == RunStatus::ABORT_IO);
    REQUIRE(fin.renamed);
    CHECK(read_file(r->dir / "DONE") == std::string("status=ABORT_IO\nresult_hash=") + kEmptyResultHash +
                                            "\nmanifest_sha256=" + logs_test::sha_hex(r->manifest.bytes) + "\n");
    CHECK(logs_test::hex(std::as_bytes(std::span(fin.result_hash))) == kEmptyResultHash);
    REQUIRE(r->sink->final_stop() != nullptr);
    CHECK(r->sink->final_stop()->rule == "MANIFEST_SCHEMA");
    CHECK(r->sink->final_stop()->code == "E-IO");
    CHECK(r->sink->final_stop()->t_us == -1);
  }
  {
    // summary.csv cannot be created (status changes before the hashes are taken).
    auto r = make_run("fin_rejected_summary_blocked", LogLevel::L1);
    fs::create_directory(r->sink->work_dir() / "summary.csv");
    const sim::log::FinalResult fin = r->sink->finalize(RunStatus::REJECTED, nullptr, {});
    CHECK(fin.status == RunStatus::ABORT_IO);
    REQUIRE(fin.renamed);
    const auto done = logs_test::lines_of(read_file(r->dir / "DONE"));
    CHECK(done[0] == "status=ABORT_IO");
    CHECK(done[1] == std::string("result_hash=") + kEmptyResultHash);
    CHECK(r->manifest.status == RunStatus::ABORT_IO);
    CHECK(r->manifest.stop_rule == "FILE_WRITE");
    CHECK(r->manifest.files.empty());
  }
}

TEST_CASE("finalize: an error of the bus's own rows takes the status of its class; ERROR and RUN_END still come",
          "[logs][finalize]") {
  // A tap that throws a RunAbort{NUM} at the first summary.csv row.
  struct ThrowingTap final : SilentTap {
    void row(sim::core::FileId f, const sim::core::RowView&) override {
      if (f == fid::kSummary) {
        sim::core::abort_run(sim::core::ErrorClass::NUM, 4'000'000, "NONFINITE", "{}", "tap");
      }
    }
  };
  ThrowingTap tap;
  auto r = make_run("fin_tap_throws", LogLevel::L1);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L1));
  s.attach(&tap);
  run_start(s);
  s.emit_run_metrics(logs_test::evaluator_rows());
  const sim::log::FinalResult fin = s.finalize(RunStatus::OK, nullptr, {});
  CHECK(fin.status == RunStatus::ABORT_NUMERIC);
  REQUIRE(fin.renamed);
  CHECK(r->manifest.status == RunStatus::ABORT_NUMERIC);
  CHECK(r->manifest.stop_code == "E-NUM");
  CHECK(r->manifest.stop_rule == "NONFINITE");
  const auto events = logs_test::lines_of(read_file(r->dir / "events.csv"));
  REQUIRE(events.size() == 4);
  CHECK(events[2] == "7,4000000,ERROR,,ENGINE,,,,,NONFINITE,E-NUM,,,,,,");
  CHECK(events[3] == "7,4000000,RUN_END,,ENGINE,,,,,ABORT_NUMERIC,,,,,,,");
  CHECK(logs_test::lines_of(read_file(r->dir / "DONE"))[0] == "status=ABORT_NUMERIC");
  CHECK(logs_test::lines_of(read_file(r->dir / "summary.csv")).size() == 1);   // refused before the first write
  REQUIRE(s.final_stop() != nullptr);
  CHECK(s.final_stop()->status == "ABORT_NUMERIC");
  // Any other exception of the tap is the INTERNAL row of CH02 2.4b.3.
  struct OtherTap final : SilentTap {
    void row(sim::core::FileId f, const sim::core::RowView& v) override {
      const auto* e = f == fid::kEvents ? std::get_if<std::string_view>(&v.cells[2]) : nullptr;
      if (e != nullptr && *e == "RUN_END") throw std::runtime_error("tap");
    }
  };
  OtherTap other;
  auto r2 = make_run("fin_tap_throws_other", LogLevel::L1);
  r2->sink->begin_run(logs_test::view_for(LogLevel::L1));
  r2->sink->attach(&other);
  r2->sink->emit_run_metrics(logs_test::evaluator_rows());
  const sim::log::FinalResult fin2 = r2->sink->finalize(RunStatus::OK, nullptr, {});
  CHECK(fin2.status == RunStatus::ABORT_RESOURCE);
  CHECK(r2->manifest.stop_rule == "INTERNAL");
  // The summary rows were written before the error, in the OK form (CH12 12.1.3: rows are not rewritten).
  CHECK(logs_test::lines_of(read_file(r2->dir / "summary.csv"))[1].starts_with("7,OK,"));
}

TEST_CASE("finalize: one CSV file that cannot be created does not take the others with it (CH12 12.1.2)",
          "[logs][finalize]") {
  auto r = make_run("fin_begin_blocked", LogLevel::L1);
  auto& s = *r->sink;
  fs::create_directory(s.work_dir() / "events.csv");   // a folder in the way: the writer cannot create its file
  CHECK(logs_test::rule_of([&] { s.begin_run(logs_test::view_for(LogLevel::L1)); }) == "FILE_WRITE:events.csv");
  const sim::core::StopRecord stop = sim::core::stop_of(sim::core::RunError{
      sim::core::ErrorClass::IO, -1, "FILE_WRITE", sim::core::format_message("events.csv")});
  const sim::log::FinalResult fin = s.finalize(RunStatus::ABORT_IO, &stop, {});
  CHECK(fin.status == RunStatus::ABORT_IO);
  REQUIRE(fin.renamed);
  const auto summary = logs_test::lines_of(read_file(r->dir / "summary.csv"));
  REQUIRE(summary.size() == 126);
  for (std::size_t i = 1; i < summary.size(); ++i) {
    INFO(summary[i]);
    CHECK(summary[i].starts_with("7,ABORT_IO,"));
    CHECK(summary[i].ends_with(",,,,,0"));
  }
  for (const char* f : {"quant.csv", "targets.csv", "tracks.csv", "eval_events.csv"}) {
    INFO(f);
    CHECK(logs_test::lines_of(read_file(r->dir / f)).size() == 1);
  }
  CHECK(fs::is_directory(r->dir / "events.csv"));
  REQUIRE(r->manifest.files.size() == 5);   // the L1 set without events.csv
  CHECK(r->manifest.stop_rule == "FILE_WRITE");
}

TEST_CASE("finalize: a stop inside the run-end stage keeps the run-end rows written until then (CH12 12.1.2)",
          "[logs][finalize]") {
  // The evaluator's finish() wrote the rows of target 0 and then stopped with E-NUM
  // at T_end; the rows stay, as their TARGET records stay in the eval stream.
  auto r = make_run("fin_stop_in_run_end", LogLevel::L2);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L2));
  s.row(fid::kTargets, logs_test::view_of(fid::kTargets, logs_test::valid_row(*rec::log_schema(fid::kTargets))));
  s.row(fid::kGridErr, logs_test::view_of(fid::kGridErr, logs_test::valid_row(*rec::log_schema(fid::kGridErr))));
  const sim::core::StopRecord stop = sim::core::stop_of(sim::core::RunError{
      sim::core::ErrorClass::NUM, 4'000'000, "NONFINITE", sim::core::format_message("targets.csv tc")});
  REQUIRE(s.finalize(RunStatus::ABORT_NUMERIC, &stop, {}).renamed);
  CHECK(logs_test::lines_of(read_file(r->dir / "targets.csv")).size() == 2);
  CHECK(logs_test::lines_of(read_file(r->dir / "grid_err.csv")).size() == 2);
  for (const char* f : {"quant.csv", "tracks.csv"}) {
    INFO(f);
    CHECK(logs_test::lines_of(read_file(r->dir / f)).size() == 1);
  }
}

TEST_CASE("finalize: calls that ILogSink forbids are recorded as ABORT_RESOURCE INTERNAL", "[logs][finalize]") {
  {
    // An ABORT status without its run.stop.
    auto r = make_run("fin_defect_no_stop", LogLevel::L1);
    r->sink->begin_run(logs_test::view_for(LogLevel::L1));
    run_start(*r->sink);
    const sim::log::FinalResult fin = r->sink->finalize(RunStatus::ABORT_NUMERIC, nullptr, {});
    CHECK(fin.status == RunStatus::ABORT_RESOURCE);
    REQUIRE(fin.renamed);
    CHECK(r->manifest.had_stop);
    CHECK(r->manifest.stop_rule == "INTERNAL");
    const auto events = logs_test::lines_of(read_file(r->dir / "events.csv"));
    REQUIRE(events.size() == 4);
    CHECK(events[2] == "7,0,ERROR,,ENGINE,,,,,INTERNAL,E-RES,,,,,,");
    CHECK(events[3] == "7,0,RUN_END,,ENGINE,,,,,ABORT_RESOURCE,,,,,,,");
  }
  {
    // A rejection after begin_run gives ABORT_RESOURCE with rule INTERNAL.
    auto r = make_run("fin_defect_rejected_late", LogLevel::L1);
    r->sink->begin_run(logs_test::view_for(LogLevel::L1));
    const sim::log::FinalResult fin = r->sink->finalize(RunStatus::REJECTED, nullptr, {});
    CHECK(fin.status == RunStatus::ABORT_RESOURCE);
    CHECK(r->manifest.stop_rule == "INTERNAL");
    CHECK(logs_test::lines_of(read_file(r->dir / "DONE"))[0] == "status=ABORT_RESOURCE");
  }
  {
    // OK with a stop record.
    auto r = make_run("fin_defect_ok_with_stop", LogLevel::L0);
    r->sink->begin_run(logs_test::view_for(LogLevel::L0));
    r->sink->emit_run_metrics(logs_test::evaluator_rows());
    const sim::core::StopRecord stop = sim::core::stop_of_user(1, 0);
    CHECK(r->sink->finalize(RunStatus::OK, &stop, {}).status == RunStatus::ABORT_RESOURCE);
    CHECK(r->manifest.stop_rule == "INTERNAL");
  }
}
