// SPDX-License-Identifier: MIT
// The contracts between the units, end to end through run_one at log level L3 with gospa.csv switched on: the CSV
// logs of each standard single-target scenario are complete (CH12 12.2.5: every row has every column of its schema,
// no cell missing where the schema forbids it), the rows that several components fill
// (CH12 12.4.2, 12.5.2, 12.5.4, 12.6.1) close with all their producers' columns under one key, and the same master
// seed and run index give the same records and the same files twice (CH03 REQ-EXE-001).
// The record bus ends a run with E-RES INTERNAL when a column is unset at a row close, when a column is sent twice,
// and when a row is still open at the run end, so status OK of an L3 run already means that none of the three
// happened; the checks below look at what the closed rows hold.
// Every CSV log of CH12 12.2.5 is written (thirteen files).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "app/platform/platform.hpp"
#include "app/shared_data.hpp"
#include "core/config/resolve.hpp"
#include "core/engine_read_view.hpp"
#include "core/records/log_schema.hpp"
#include "core/serial/toml_tree.hpp"
#include "support/run_log_files.hpp"
#include "unit/app/app_test_util.hpp"

using apptest::Case;
using apptest::Csv;
using apptest::RunOut;
namespace cfg = sim::core::config;
namespace fid = sim::core::file_id;
namespace fs = std::filesystem;
namespace rec = sim::core::records;

namespace {

const char* const kSingleTarget[] = {"scn_blair_t1", "scn_blair_t2", "scn_blair_t3", "scn_blair_t4",
                                     "scn_blair_t5", "scn_blair_t6", "scn_arc_single"};

// Level L3 and the optional file gospa.csv (CH12 12.1.2), with the cut-off distance its metric needs.
std::vector<std::string> all_files() {
  return {"logging.level=\"L3\"", "evaluation.gospa.enable=\"ON\"", "evaluation.gospa.c_m=1000.0"};
}

// The CSV logs of such a run: every file of CH12 12.2.5.
std::vector<const rec::FileSchema*> written_files() {
  std::vector<const rec::FileSchema*> out;
  for (const rec::FileSchema& s : rec::log_schemas()) out.push_back(&s);
  return out;
}

void info_run(const RunOut& r) {
  UNSCOPED_INFO("status " << r.status() << ", run.stop: " << r.stop_text());
  for (const apptest::EventCopy& e : r.events)
    if (e.event == "ERROR" || e.event == "CFG_WARNING")
      UNSCOPED_INFO(e.event << " " << e.code << " " << e.reason << " " << e.tag << " t=" << e.t_us);
  // The validation messages of a rejected run (manifest `validation`).
  if (const sim::serial::Value* v = r.manifest.find("validation"); v != nullptr && v->is_array()) {
    for (const sim::serial::Value& m : v->as_array()) {
      const sim::serial::Value* text = m.find("message");
      if (text != nullptr && text->is_string()) UNSCOPED_INFO(text->as_string());
    }
  }
}

// One CSV log of a run folder against its schema: the header row, the width of every row and the cells of the
// columns that may not be empty. Returns the file's rows.
Csv checked_file(const fs::path& run_dir, const rec::FileSchema& s) {
  INFO(s.file);
  const fs::path p = run_dir / fs::path(std::string(s.file));
  REQUIRE(fs::exists(p));
  Csv csv = apptest::read_csv(p);
  REQUIRE(csv.header.size() == s.columns.size());
  for (std::size_t i = 0; i < s.columns.size(); ++i) CHECK(csv.header[i] == s.columns[i].name);
  std::size_t ragged = 0, empty_required = 0;
  std::string first_empty;
  for (const std::vector<std::string>& row : csv.rows) {
    if (row.size() != s.columns.size()) {
      ++ragged;
      continue;
    }
    for (std::size_t i = 0; i < row.size(); ++i) {
      if (!s.columns[i].nullable && row[i].empty()) {
        if (empty_required++ == 0) first_empty = std::string(s.columns[i].name);
      }
    }
  }
  INFO("first empty required column: " << first_empty);
  CHECK(ragged == 0);
  CHECK(empty_required == 0);
  return csv;
}

std::size_t count_where(const Csv& csv, std::string_view column, std::string_view value) {
  std::size_t n = 0;
  for (std::size_t i = 0; i < csv.rows.size(); ++i) n += csv.at(i, column) == value ? 1u : 0u;
  return n;
}

}  // namespace

TEST_CASE("SCN-BLAIR-T1 .. T6 and SCN-ARC-SINGLE at L3: every CSV log complete, every multi-producer row closed, "
          "the same result twice",
          "[app][integration]") {
  for (const char* name : kSingleTarget) {
    DYNAMIC_SECTION(name) {
      const RunOut a = apptest::run(Case{.scenario = name, .set_list = all_files(), .tag = std::string("int_a_") + name});
      info_run(a);
      REQUIRE(a.result.status == sim::log::RunStatus::OK);
      CHECK(a.count("ERROR") == 0);
      CHECK(a.count("SCENARIO_END") == 1);

      // ---- the files against their schemas ----
      std::map<sim::core::FileId, Csv> file;
      REQUIRE(written_files().size() == 13);
      for (const rec::FileSchema* s : written_files()) file[s->id] = checked_file(a.run_dir, *s);
      CHECK(!fs::exists(a.run_dir / "exp_targets.csv"));
      // The files hold the rows the bus delivered: the tap sees every complete row before the level filters, and at
      // L3 no filter drops one.
      for (const sim::core::FileId f : {fid::kLooks, fid::kDwells, fid::kDetections, fid::kUpdates, fid::kTracks,
                                        fid::kTruth, fid::kTargets, fid::kEvalEvents, fid::kGridErr, fid::kQuant,
                                        fid::kGospa, fid::kSummary}) {
        INFO(rec::log_schema(f)->file);
        CHECK(file[f].rows.size() == a.rows[f]);
      }
      CHECK(file[fid::kSummary].rows.size() == 125);   // the fixed row set of CH12 12.6.4
      CHECK(file[fid::kTargets].rows.size() == 1);
      CHECK(file[fid::kGospa].rows.size() > 0);
      CHECK(file[fid::kGridErr].rows.size() > 0);
      CHECK(file[fid::kQuant].rows.size() > 0);

      // ---- looks.csv: one row per job with a JOB record, all three producers under one key ----
      const Csv& looks = file[fid::kLooks];
      const std::size_t jobs = a.count("LOOK_END") + a.count("JOB_CANCEL") + a.count("JOB_DISCARD") + a.count("JOB_UNSERVED");
      CHECK(looks.rows.size() == jobs);
      CHECK(static_cast<std::int64_t>(looks.rows.size()) + static_cast<std::int64_t>(file[fid::kDwells].rows.size()) ==
            a.stream_records("timeline"));   // one JOB record per row, one DWELL record per dwell (k = 1 target)
      CHECK(count_where(looks, "job_state", "DONE") == a.count("LOOK_END"));
      std::set<std::string> job_ids;
      std::size_t init_looks = 0, track_looks = 0;
      for (std::size_t i = 0; i < looks.rows.size(); ++i) {
        INFO("looks.csv row " << i << ", job " << looks.at(i, "job_id") << " " << looks.at(i, "task_kind") << " "
                              << looks.at(i, "job_state"));
        CHECK(job_ids.insert(looks.at(i, "job_id")).second);   // one row per job
        const bool done = looks.at(i, "job_state") == "DONE";
        // Dispatcher columns (2 - 37): the look times of an executed look, nothing of a job that never started.
        CHECK(looks.at(i, "start_us").empty() == !done);
        CHECK(looks.at(i, "aim_r_m").empty() == !done);
        // Track management's columns (38 - 97): the outcome of every executed look of a track.
        CHECK(looks.at(i, "detected").empty() == !done);
        if (!done) {
          CHECK(!looks.at(i, "end_cause").empty());
          continue;
        }
        const std::string& kind = looks.at(i, "task_kind");
        init_looks += kind == "INIT" ? 1u : 0u;
        track_looks += kind == "TRACK" ? 1u : 0u;
        // The evaluator's aim columns (99 - 107) of every executed look with a bound track, INIT and CONFIRM looks
        // included (the pre-pointing call is made for every look whose job has a track).
        CHECK(!looks.at(i, "truth_target_id").empty());
        CHECK(!looks.at(i, "truth_aim_r_m").empty());
        CHECK(!looks.at(i, "aim_err_r_m").empty());
        CHECK(!looks.at(i, "aim_err_cross_m").empty());
        // The F1 judgement before pointing is made for own TRACK looks of the confirmed primary track only.
        if (kind != "TRACK") CHECK(looks.at(i, "f1_pre_ok").empty());
      }
      // ACQUIRE ends with n_init = 8 fixes within init_max_looks = 12 looks (CH07 7.7.4, 7.7.5).
      CHECK(init_looks >= 8);
      CHECK(init_looks <= 12);
      CHECK(track_looks == a.count("LOOK_END") - init_looks);

      // ---- detections.csv: the sensor's, the truth's and track management's columns of every detection ----
      const Csv& dets = file[fid::kDetections];
      CHECK(!dets.rows.empty());
      for (std::size_t i = 0; i < dets.rows.size(); ++i) CHECK(!dets.at(i, "assoc").empty());

      // ---- updates.csv: one row per track/1 UPDATE record; the ACQUIRE least-squares fixes have none ----
      const Csv& updates = file[fid::kUpdates];
      const std::size_t n_tracks = a.count("TRACK_INIT");
      CHECK(n_tracks == 1);
      // track/1 of a cue-initiated track: INIT, INIT_STATE, CONFIRM and END once, one UPDATE per updates.csv row and
      // one MISS per executed look of the track without a detection.
      std::size_t misses = 0;
      for (std::size_t i = 0; i < looks.rows.size(); ++i) {
        const std::string& hit = looks.at(i, "detected");
        misses += (!hit.empty() && hit != "1" && hit != "true") ? 1u : 0u;
      }
      CHECK(static_cast<std::int64_t>(updates.rows.size() + misses) == a.stream_records("track") - 4);
      // With one detection per update, each non-fix TRACK_UPDATE identifies one row in order.
      const Csv& events = file[fid::kEvents];
      std::size_t row = 0;
      for (std::size_t i = 0; i < events.rows.size(); ++i) {
        if (events.at(i, "event") != "TRACK_UPDATE" || events.at(i, "i2").empty()) continue;
        REQUIRE(row < updates.rows.size());
        CHECK(events.at(i, "track_id") == updates.at(row, "track_id"));
        CHECK(events.at(i, "det_id") == updates.at(row, "det_id"));
        CHECK(events.at(i, "i2") == updates.at(row, "t_post_us"));
        ++row;
      }
      CHECK(row == updates.rows.size());
      std::set<std::string> update_keys;
      for (std::size_t i = 0; i < updates.rows.size(); ++i) {
        INFO("updates.csv row " << i);
        CHECK(update_keys.insert(updates.at(i, "track_id") + "/" + updates.at(i, "det_id")).second);
        CHECK(!updates.at(i, "nis").empty());              // track management (2 - 50)
        CHECK(!updates.at(i, "truth_target_id").empty());  // evaluator (51 - 61), same row
        CHECK(!updates.at(i, "est_err_pos_m").empty());
      }
      // The INIT looks that hit give the n_init = 8 fixes of ACQUIRE: their detections are OWN and none has an
      // updates.csv row.
      std::set<std::string> update_dets;
      for (std::size_t i = 0; i < updates.rows.size(); ++i) update_dets.insert(updates.at(i, "det_id"));
      std::size_t init_dets = 0;
      for (std::size_t i = 0; i < dets.rows.size(); ++i) {
        if (dets.at(i, "task_kind") != "INIT") continue;
        ++init_dets;
        CHECK(dets.at(i, "assoc") == "OWN");
        CHECK(update_dets.count(dets.at(i, "det_id")) == 0);
      }
      CHECK(init_dets >= 8);
      // ACQUIRE ends on the eighth usable fix (CH07 7.7.4, 7.6.5 fix_added): an INIT look adds a fix when the track
      // took a detection of it (assoc OWN) that has no domain_warn. In start order, the eighth fix comes from the
      // last INIT look; the earlier INIT looks hold the other seven.
      std::set<std::string> fix_jobs;
      for (std::size_t i = 0; i < dets.rows.size(); ++i) {
        if (dets.at(i, "task_kind") == "INIT" && dets.at(i, "assoc") == "OWN" && dets.at(i, "domain_warn") == "0")
          fix_jobs.insert(dets.at(i, "job_id"));
      }
      std::vector<std::pair<std::int64_t, std::string>> init_starts;   // (start_us, job_id) of the executed INIT looks
      for (std::size_t i = 0; i < looks.rows.size(); ++i) {
        if (looks.at(i, "task_kind") == "INIT" && looks.at(i, "job_state") == "DONE")
          init_starts.emplace_back(apptest::csv_int(looks.at(i, "start_us")).value_or(-1), looks.at(i, "job_id"));
      }
      std::sort(init_starts.begin(), init_starts.end());
      REQUIRE(!init_starts.empty());
      std::size_t fixes = 0;
      for (const auto& [start, job] : init_starts) fixes += fix_jobs.count(job);
      CHECK(fixes == 8);
      CHECK(fix_jobs.count(init_starts.back().second) == 1);

      // ---- tracks.csv: track management's life totals and the evaluator's columns in one row per track ----
      const Csv& tracks = file[fid::kTracks];
      REQUIRE(tracks.rows.size() == n_tracks);
      CHECK(tracks.at(0, "n_looks") == std::to_string(a.count("LOOK_END")));
      CHECK(!tracks.at(0, "bind_target_id").empty());
      CHECK(!tracks.at(0, "track_role").empty());
      // Own jobs that ended without a look, counted from the JOB records that the run assembler passes on: the
      // rows of looks.csv with that state (one track, no search: every job is the track's).
      CHECK(tracks.at(0, "n_cancelled") == std::to_string(count_where(looks, "job_state", "CANCELLED")));
      CHECK(tracks.at(0, "n_discarded") == std::to_string(count_where(looks, "job_state", "DISCARDED")));
      // Every cancellation of these runs is one of a termination (no plug-in cancels): it is in the track's own
      // row, although the job ended in the same processing that ended the track.
      CHECK(tracks.at(0, "n_cancelled") == std::to_string(count_where(looks, "end_cause", "TRACK_END")));

      // ---- summary.csv: a defined QUANT row has its value (the quantile reaches the bus in the row itself) ----
      const Csv& summary = file[fid::kSummary];
      std::size_t quant_defined = 0;
      for (std::size_t i = 0; i < summary.rows.size(); ++i) {
        if (summary.at(i, "form") != "QUANT") continue;
        INFO("summary.csv row " << summary.at(i, "metric") << " " << summary.at(i, "group"));
        const bool defined = summary.at(i, "n") != "0";
        CHECK(summary.at(i, "value").empty() == !defined);
        CHECK(summary.at(i, "y").empty());
        quant_defined += defined ? 1u : 0u;
      }
      CHECK(quant_defined > 0);

      // ---- the same (M, r) again: the same result hash, the same stream digests, the same files ----
      const RunOut b = apptest::run(Case{.scenario = name, .set_list = all_files(), .tag = std::string("int_b_") + name});
      info_run(b);
      REQUIRE(b.result.status == sim::log::RunStatus::OK);
      CHECK(a.result.result_hash == b.result.result_hash);
      CHECK(!a.result_hash().empty());
      CHECK(a.result_hash() == b.result_hash());
      for (const char* s : {"truth", "timeline", "meas", "track", "eval"}) {
        INFO(s);
        CHECK(a.stream_digest(s) == b.stream_digest(s));
      }
      for (const rec::FileSchema* s : written_files()) {
        INFO(s->file);
        const fs::path rel(std::string(s->file));
        CHECK(apptest::read_text(a.run_dir / rel) == apptest::read_text(b.run_dir / rel));
      }
      std::printf("%-15s L3: hash16 %s, rows looks %zu dwells %zu detections %zu updates %zu tracks %zu\n", name,
                  a.result_hash().substr(0, 16).c_str(), looks.rows.size(), file[fid::kDwells].rows.size(),
                  dets.rows.size(), updates.rows.size(), tracks.rows.size());
    }
  }
}

TEST_CASE("Golden scenarios write the level's files and keep all result digests",
          "[app][integration][TST-LOG-004][TST-LOG-005]") {
  for (const char* file : {"scenarios/scn_blair_t1.toml", "scenarios/scn_arc_single.toml",
                           "tests/scenarios/scn_vv_overload.toml"}) {
    std::map<std::string, std::string> baseline;
    for (int level = 0; level <= 3; ++level) {
      CAPTURE(file, level);
      const std::string token = "L" + std::to_string(level);
      Case c;
      c.scenario_file = apptest::repo_root() / file;
      c.set_list = {"logging.level=\"" + token + "\""};
      c.tag = "golden_log_files";
      c.observe = false;
      const RunOut r = apptest::run(c);
      info_run(r);
      REQUIRE(r.result.status == sim::log::RunStatus::OK);
      log_test::check_run_files(r.run_dir, level);
      std::map<std::string, std::string> hashes;
      for (const char* stream : {"truth", "timeline", "meas", "track", "eval"}) hashes[stream] = r.stream_digest(stream);
      hashes["result"] = r.result_hash();
      const auto* config = r.manifest.find("config");
      REQUIRE(config != nullptr);
      const auto* keys = config->find("hash_result_keys");
      REQUIRE(keys != nullptr);
      REQUIRE(keys->is_string());
      hashes["config"] = keys->as_string();
      for (const auto& [name, digest] : hashes) {
        CAPTURE(name);
        REQUIRE(digest.size() == 64);
      }
      if (level == 0) baseline = hashes;
      else CHECK(hashes == baseline);
    }
  }
}

TEST_CASE("Detailed recording of a campaign run preserves every stream", "[app][integration][TST-LOG-005]") {
  const sim::app::SharedData shared = apptest::shared_data();
  const fs::path file = apptest::repo_root() / "scenarios" / "scn_blair_t1.toml";
  std::vector<RunOut> runs;
  for (int detailed : {0, 1}) {
    cfg::ResolveOptions opt;
    opt.deploy_root = shared.deploy_root();
    opt.set_list = {"run.end_us=5000000", "logging.detail_runs_per_cell=" + std::to_string(detailed)};
    opt.run_index = 0;
    opt.plugins = shared.plugins();
    cfg::ResolveResult res = cfg::resolve_config(cfg::ScenarioInput{file, std::nullopt}, opt, shared.schema(),
                                                 shared.registry(), cfg::DiskFileSource());
    REQUIRE(res.config);
    REQUIRE(!res.log.has_error());
    const sim::app::SharedData::CellConfig cell{*res.config, res.log};
    runs.push_back(apptest::run(Case{.tag = "detail_" + std::to_string(detailed), .cell = &cell,
                                     .cell_ref = sim::app::CampaignCellRef{"CAMP-DETAIL", 0, 1, std::nullopt, 0}}));
    info_run(runs.back());
    REQUIRE(runs.back().result.status == sim::log::RunStatus::OK);
    const auto* recording = runs.back().manifest.find("log");
    REQUIRE(recording != nullptr);
    REQUIRE(recording->find("level") != nullptr);
    CHECK(recording->find("level")->as_string() == (detailed ? "L3" : "L1"));
  }
  for (const char* stream : {"truth", "timeline", "meas", "track", "eval"}) {
    CAPTURE(stream);
    REQUIRE(runs[0].stream_digest(stream).size() == 64);
    CHECK(runs[0].stream_digest(stream) == runs[1].stream_digest(stream));
  }
  CHECK(runs[0].result_hash() == runs[1].result_hash());
}

TEST_CASE("Evaluation settings and dispatch delays preserve the unaffected streams",
          "[app][integration][TST-EVL-001][TST-RRM-019]") {
  Case c{.set_list = {"run.end_us=5000000", "evaluation.acc.maneuver_thr_mps2=[5.0]"}, .tag = "unchanged"};
  const RunOut base = apptest::run(c);
  info_run(base);
  REQUIRE(base.result.status == sim::log::RunStatus::OK);
  bool evaluation = false;
  int delays = 0;
  SECTION("evaluation thresholds") {
    c.set_list[1] = "evaluation.acc.maneuver_thr_mps2=[5.0,1.0]";
    evaluation = true;
  }
  SECTION("wall-clock delays after dispatch") {
    c.at_step = [&](sim::core::StepKind kind, sim::Time, std::int64_t, const sim::core::EngineReadView&) {
      if (kind == sim::core::StepKind::DISPATCH && delays < 3) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        ++delays;
      }
      return sim::core::Control::CONTINUE;
    };
  }
  c.tag = "varied";
  const RunOut other = apptest::run(c);
  info_run(other);
  REQUIRE(other.result.status == sim::log::RunStatus::OK);
  if (c.at_step) CHECK(delays == 3);
  for (const char* stream : {"truth", "timeline", "meas", "track", "eval"}) {
    if (evaluation && std::string_view(stream) == "eval") continue;
    CAPTURE(stream);
    REQUIRE(base.stream_digest(stream).size() == 64);
    CHECK(base.stream_digest(stream) == other.stream_digest(stream));
  }
  if (!evaluation) CHECK(base.result_hash() == other.result_hash());
}

TEST_CASE("Run manifest lists the CSV file versions and only the declared environment fields",
          "[app][integration][REQ-LOG-009][TST-LOG-017]") {
  const RunOut r = apptest::run(Case{.set_list = {"run.end_us=2000000"}, .tag = "manifest_fields"});
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  const auto* schemas = r.manifest.find("schemas");
  REQUIRE(schemas != nullptr);
  const auto* csv = schemas->find("csv");
  REQUIRE(csv != nullptr);
  CHECK(csv->as_object().size() == 13);
  for (const auto& s : rec::log_schemas()) {
    CAPTURE(s.schema);
    const auto file = apptest::repo_root() / "schemas" / (std::string(s.schema) + ".schema.toml");
    const auto doc = sim::serial::parse_toml(apptest::read_text(file));
    REQUIRE(doc.issues.empty());
    const auto* version = doc.root.find_path("meta.version");
    REQUIRE(version != nullptr);
    REQUIRE(csv->find(s.schema) != nullptr);
    CHECK(csv->find(s.schema)->as_string() == version->as_string());
  }
  const auto* env = r.manifest.find("env");
  REQUIRE(env != nullptr);
  const std::set<std::string> fields{"cpu_model", "fma3_enable_ret", "mxcsr_start", "mxcsr_end", "threads",
                                     "os", "wall_start_utc", "wall_end_utc", "wall_s", "perf"};
  REQUIRE(env->as_object().size() == fields.size());
  for (const auto& field : env->as_object()) REQUIRE(fields.contains(field.name));
  CHECK(env->find("cpu_model")->as_string() == sim::platform::cpu_model());
  CHECK(env->find("os")->as_string() == sim::platform::os_string());
  for (const char* key : {"fma3_enable_ret", "threads", "wall_s"}) CHECK(env->find(key)->is_number());
  CHECK(env->find("perf")->as_object().empty());  // The probe supplies no performance counters.
  for (const char* key : {"wall_start_utc", "wall_end_utc", "mxcsr_start", "mxcsr_end"}) {
    const auto& text = env->find(key)->as_string();
    CHECK(text.find_first_not_of("0123456789ABCDEFabcdefxT-.Z:") == std::string::npos);
  }
}

TEST_CASE("The log level does not change the result hash", "[app][integration][TST-LOG-005]") {
  // CH12 REQ-LOG-005: logging.* is outside the result. evaluation.gospa.enable adds records to the eval stream, so
  // the comparison is between L1 and L3 of the same evaluation switches.
  const std::vector<std::string> sw = {"evaluation.gospa.enable=\"ON\"", "evaluation.gospa.c_m=1000.0"};
  const RunOut l1 = apptest::run(Case{.scenario = "scn_blair_t4", .set_list = sw, .tag = "int_l1"});
  const RunOut l3 = apptest::run(Case{.scenario = "scn_blair_t4", .set_list = all_files(), .tag = "int_l3"});
  REQUIRE(l1.result.status == sim::log::RunStatus::OK);
  REQUIRE(l3.result.status == sim::log::RunStatus::OK);
  CHECK(l1.result.result_hash == l3.result.result_hash);
  CHECK(!fs::exists(l1.run_dir / "looks.csv"));
  CHECK(fs::exists(l3.run_dir / "looks.csv"));
}

TEST_CASE("A stop by the observer inside a look leaves no half-written row and a valid folder", "[app][integration]") {
  // SCN-ARC-SINGLE has two dwells per TRACK look. STOP_USER at the second DWELL_START (20.801 s) of the look that
  // started at 20.800 s: the look is running, its two dwells.csv rows have the command columns only and its job has
  // no JOB record yet. A stopped run drops such rows (CH12 12.1.2); every row that is in a file is complete.
  const RunOut r = apptest::run(Case{.scenario = "scn_arc_single",
                                     .set_list = all_files(),
                                     .tag = "int_stop",
                                     .stop_at_us = 20801000});
  info_run(r);
  REQUIRE(r.result.status == sim::log::RunStatus::ABORT_USER);
  CHECK(r.count("LOOK_START") == r.count("LOOK_END") + 1);   // the stop is inside a look
  std::map<sim::core::FileId, Csv> file;
  for (const rec::FileSchema* s : written_files()) file[s->id] = checked_file(r.run_dir, *s);
  CHECK(file[fid::kLooks].rows.size() == r.count("LOOK_END"));   // no job ended without a look; the running look has no row
  CHECK(count_where(file[fid::kLooks], "job_state", "DONE") == file[fid::kLooks].rows.size());
  CHECK(file[fid::kDwells].rows.size() == r.rows[fid::kDwells]);
  CHECK(count_where(file[fid::kDwells], "start_us", "20800000") == 0);   // the running look's dwells are not written
  CHECK(count_where(file[fid::kDwells], "start_us", "19800000") == 1);
  CHECK(file[fid::kTracks].rows.empty());                                // run-end files: header only
  CHECK(file[fid::kTargets].rows.empty());
}

// ---------------------------------------------------------------------------------------------------------------------
// Run paths that the standard single-target runs do not take.

namespace {

// What holds for the rows of every complete run: one looks.csv row per JOB record, one tracks.csv row per track.
void check_rows_closed(const RunOut& r) {
  const std::size_t jobs = r.count("LOOK_END") + r.count("JOB_CANCEL") + r.count("JOB_DISCARD") + r.count("JOB_UNSERVED");
  CHECK(r.rows[fid::kLooks] == jobs);
  CHECK(r.rows[fid::kTracks] == r.count("TRACK_INIT"));
  CHECK(r.count("ERROR") == 0);
}

std::vector<std::string> with(std::vector<std::string> base, const std::vector<std::string>& more) {
  base.insert(base.end(), more.begin(), more.end());
  return base;
}

const std::vector<std::string> kScheduledSearch = {"models.MDL-RRM-SEARCH-v1=\"SCHEDULED\"", "search.dwells_per_frame=50",
                                                   "search.frame_us=1000000"};
const std::vector<std::string> kReservedSearch = {"models.MDL-RRM-SEARCH-v1=\"RESERVED\"", "search.block_period_us=100000",
                                                  "search.block_us=20000"};

}  // namespace

TEST_CASE("False alarms, scheduled and reserved search, oracle and beam switch time at L3: every CSV log complete",
          "[app][integration]") {
  SECTION("false alarms: detections that no track takes have their row") {
    const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1",
                                       .set_list = with(all_files(), {"models.MDL-RAD-FA-v1=\"ON\""}),
                                       .tag = "int_fa"});
    info_run(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    std::map<sim::core::FileId, Csv> file;
    for (const rec::FileSchema* s : written_files()) file[s->id] = checked_file(r.run_dir, *s);
    check_rows_closed(r);
    const Csv& dets = file[fid::kDetections];
    CHECK(dets.rows.size() == r.rows[fid::kDetections]);
    // One UNASSOCIATED_DETECTION event per detection with assoc NONE; those rows have no track.
    const std::size_t none = count_where(dets, "assoc", "NONE");
    CHECK(none == r.count("UNASSOCIATED_DETECTION"));
    for (std::size_t i = 0; i < dets.rows.size(); ++i)
      if (dets.at(i, "assoc") == "NONE") CHECK(dets.at(i, "assoc_track_id").empty());
  }
  SECTION("scheduled search: SEARCH jobs without a track have their looks.csv row from the dispatcher alone") {
    const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1", .set_list = with(all_files(), kScheduledSearch),
                                       .tag = "int_sched"});
    info_run(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    std::map<sim::core::FileId, Csv> file;
    for (const rec::FileSchema* s : written_files()) file[s->id] = checked_file(r.run_dir, *s);
    check_rows_closed(r);
    CHECK(r.count("FRAME_BOUNDARY") >= 165);   // one per second from 0 to T_end
    const Csv& looks = file[fid::kLooks];
    std::size_t search = 0;
    for (std::size_t i = 0; i < looks.rows.size(); ++i) {
      if (looks.at(i, "task_kind") != "SEARCH") continue;
      ++search;
      CHECK(looks.at(i, "track_id").empty());
      CHECK(looks.at(i, "detected").empty());          // 38 - 97: no LookOutcome
      CHECK(looks.at(i, "truth_target_id").empty());   // 98 - 125: no track, no bound target
    }
    CHECK(search > 165u * 40u);   // 50 dwells per frame; the track's looks delay some past T_end
    CHECK(file[fid::kTracks].rows.size() == 1);
  }
  SECTION("reserved search blocks") {
    const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1", .set_list = with(all_files(), kReservedSearch),
                                       .tag = "int_reserved"});
    info_run(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    for (const rec::FileSchema* s : written_files()) (void)checked_file(r.run_dir, *s);
    check_rows_closed(r);
    CHECK(r.count("BLOCK_START") >= 1649);   // one block per 100 ms
    CHECK(r.count("BLOCK_END") + 1 >= r.count("BLOCK_START"));   // a block that is open at T_end has no end row
  }
  SECTION("false alarms, scheduled search, oracle and a beam switch time on a track that is lost") {
    const RunOut r = apptest::run(Case{.scenario = "scn_blair_t4",
                                       .set_list = with(with(all_files(), kScheduledSearch),
                                                        {"models.MDL-RAD-FA-v1=\"ON\"", "oracle.enabled=true",
                                                         "radar.beam_switch_us=500"}),
                                       .tag = "int_combo"});
    info_run(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    for (const rec::FileSchema* s : written_files()) (void)checked_file(r.run_dir, *s);
    check_rows_closed(r);
    CHECK(r.control_calls_in_truth_items == 0);
  }
}

TEST_CASE("SCN-LOAD-W2 and SCN-OVERLOAD-DEMO at L3, first 20 s: every CSV log complete", "[app][integration][multi]") {
  for (const char* name : {"scn_load_w2", "scn_overload_demo"}) {
    DYNAMIC_SECTION(name) {
      const RunOut r = apptest::run(Case{.scenario = name,
                                         .set_list = with(all_files(), {"run.end_us=20000000"}),
                                         .tag = std::string("int_") + name});
      info_run(r);
      REQUIRE(r.result.status == sim::log::RunStatus::OK);
      std::map<sim::core::FileId, Csv> file;
      for (const rec::FileSchema* s : written_files()) file[s->id] = checked_file(r.run_dir, *s);
      check_rows_closed(r);
      for (const sim::core::FileId f : {fid::kLooks, fid::kDwells, fid::kDetections, fid::kUpdates, fid::kTracks})
        CHECK(file[f].rows.size() == r.rows[f]);
      CHECK(file[fid::kTracks].rows.size() > 10);
      CHECK(r.control_calls_in_truth_items == 0);
      std::printf("%-18s L3 20 s: looks %zu, rows looks %zu dwells %zu detections %zu updates %zu tracks %zu, hash16 %s\n",
                  name, r.looks.size(), file[fid::kLooks].rows.size(), file[fid::kDwells].rows.size(),
                  file[fid::kDetections].rows.size(), file[fid::kUpdates].rows.size(), file[fid::kTracks].rows.size(),
                  r.result_hash().substr(0, 16).c_str());
    }
  }
}

// SCN-LOAD-BASE to T_end at L3 (180 s, 100 targets, about 66 000 looks and 350 000 truth rows): a hidden test with
// its own ctest entry, because it takes about a minute.
TEST_CASE("SCN-LOAD-BASE run 0 at L3 to T_end: every CSV log complete, the L1 result", "[.long][app][integration]") {
  const RunOut l1 = apptest::run(Case{.scenario = "scn_load_base", .tag = "int_lb_l1", .observe = false});
  const RunOut r = apptest::run(Case{.scenario = "scn_load_base", .set_list = {"logging.level=\"L3\""}, .tag = "int_lb_l3"});
  info_run(r);
  REQUIRE(l1.result.status == sim::log::RunStatus::OK);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  CHECK(r.result.result_hash == l1.result.result_hash);   // the level and the observer do not change the result
  std::map<sim::core::FileId, Csv> file;
  for (const rec::FileSchema& s : rec::log_schemas()) {
    if (s.id == fid::kGospa) continue;   // switched off in the scenario file
    file[s.id] = checked_file(r.run_dir, s);
  }
  check_rows_closed(r);
  for (const sim::core::FileId f : {fid::kLooks, fid::kDwells, fid::kDetections, fid::kUpdates, fid::kTracks, fid::kTruth})
    CHECK(file[f].rows.size() == r.rows[f]);
  CHECK(file[fid::kTracks].rows.size() == 100);
  CHECK(file[fid::kTargets].rows.size() == 100);
  std::printf("SCN-LOAD-BASE L3 180 s: wall %.1f s, rows looks %zu dwells %zu detections %zu updates %zu tracks %zu truth %zu, "
              "hash16 %s\n",
              r.wall_s, file[fid::kLooks].rows.size(), file[fid::kDwells].rows.size(), file[fid::kDetections].rows.size(),
              file[fid::kUpdates].rows.size(), file[fid::kTracks].rows.size(), file[fid::kTruth].rows.size(),
              r.result_hash().substr(0, 16).c_str());
}

#if defined(PHAROS_PLUGINS_POLICIES_L1) && defined(PHAROS_PLUGINS_POLICIES_L2)
// The plug-ins of the units policies_l1 and policies_l2 through the registration table of the build
// (generated/plugin_table.cpp), in a closed loop with the real tracker, resource manager and evaluator.
TEST_CASE("Three policies produce identical truth and cues for the same targets",
          "[app][integration][TST-EXE-014][TST-LOG-022]") {
  std::string truth, digest;
  std::vector<std::vector<std::string>> cues;
  for (const char* policy : {"ALG-EDF-v1", "ALG-VKB-v1", "ALG-WB-v1"}) {
    CAPTURE(policy);
    Case c{.scenario = "scn_load_base",
           .set_list = {"logging.level=\"L3\"", "run.end_us=15000000", "target_group[ac].count=12",
                        std::string("policy.plugins=[\"") + policy + "\"]"},
           .tag = "truth_policies"};
    bool multiple = false;
    bool ordered = true;
    c.at_step = [&](sim::core::StepKind, sim::Time, std::int64_t, const sim::core::EngineReadView& view) {
      const auto ids = view.tracks();
      if (ids.size() > 1) multiple = true;
      for (std::size_t i = 1; i < ids.size(); ++i)
        if (ids[i - 1] >= ids[i]) ordered = false;
      return sim::core::Control::CONTINUE;
    };
    const RunOut r = apptest::run(c);
    info_run(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    CHECK(multiple);
    CHECK(ordered);
    const auto rows = apptest::read_text(r.run_dir / "truth.csv");
    const auto events = apptest::read_csv(r.run_dir / "events.csv");
    std::vector<std::vector<std::string>> current;
    for (std::size_t i = 0; i < events.rows.size(); ++i)
      if (events.at(i, "event") == "CUE") current.push_back(events.rows[i]);
    REQUIRE_FALSE(current.empty());
    REQUIRE_FALSE(rows.empty());
    REQUIRE(r.stream_digest("truth").size() == 64);
    if (digest.empty()) {
      truth = rows;
      digest = r.stream_digest("truth");
      cues = current;
    } else {
      CHECK(r.stream_digest("truth") == digest);
      CHECK((rows == truth));
      CHECK((current == cues));
    }
  }
}

TEST_CASE("Policy plug-ins of the build in a closed loop: SCN-LOAD-BASE, first 20 s at L3", "[app][integration][policies]") {
  struct Policy { const char* name; const char* plugins; };
  const Policy policies[] = {
      {"EDF + WMDD", "policy.plugins=[\"ALG-EDF-v1\", \"ALG-WMDD-v1\"]"},
      {"EDF + WEDD", "policy.plugins=[\"ALG-EDF-v1\", \"ALG-WEDD-v1\"]"},
      {"EDF + DM", "policy.plugins=[\"ALG-EDF-v1\", \"ALG-DM-v1\"]"},
      {"EDF + HPEDF", "policy.plugins=[\"ALG-EDF-v1\", \"ALG-HPEDF-v1\"]"},
      {"VKB", "policy.plugins=[\"ALG-VKB-v1\"]"},
      {"WB", "policy.plugins=[\"ALG-WB-v1\"]"},
      {"EDF + TB", "policy.plugins=[\"ALG-EDF-v1\", \"ALG-TB-v1\"]"},   // TB is an L2 plug-in
      {"MWMR", "policy.plugins=[\"ALG-MWMR-v1\"]"},
  };
  for (const Policy& p : policies) {
    DYNAMIC_SECTION(p.name) {
      const RunOut r = apptest::run(Case{.scenario = "scn_load_base",
                                         .set_list = {"logging.level=\"L3\"", "run.end_us=20000000", p.plugins},
                                         .tag = std::string("int_policy_") + p.name});
      info_run(r);
      REQUIRE(r.result.status == sim::log::RunStatus::OK);
      check_rows_closed(r);
      CHECK(r.count("PLUGIN_ERROR") == 0);
      CHECK(r.control_calls_in_truth_items == 0);
      std::printf("%-12s SCN-LOAD-BASE 20 s: looks %zu, FAIL_FRAC %.3f, hash16 %s\n", p.name, r.looks.size(),
                  apptest::summary_value(r.run_dir, 1).value_or(-1.0), r.result_hash().substr(0, 16).c_str());
    }
  }
}
#endif
