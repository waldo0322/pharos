// SPDX-License-Identifier: MIT
// The single-target closed loop (CH03 3.3 - 3.4, CH01 M1) through run_one (CH02 Algorithm 2.3) on the scenario files
// of the tree, resolved by the real stages S0 - S3: the run folder and its DONE, the events of the loop, the record
// counts of CH12 12.8.4, determinism (CH03 REQ-EXE-001), the truth firewall counter (CH02 REQ-ARC-010) and the run
// statuses of Algorithm 2.3 (REJECTED with its three shapes, ABORT_USER).
#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <string>
#include <vector>

#include "core/hash/sha256.hpp"
#include "unit/app/app_test_util.hpp"

using apptest::Case;
using apptest::EventCopy;
using apptest::RunOut;
using sim::Time;
namespace fid = sim::core::file_id;
namespace fs = std::filesystem;

namespace {

void info_events(const RunOut& r) {
  UNSCOPED_INFO("run.stop: " << r.stop_text());
  for (const EventCopy& e : r.events)
    if (e.event == "ERROR" || e.event == "WARNING" || e.event == "CFG_WARNING")
      UNSCOPED_INFO(e.event << " " << e.code << " " << e.reason << " " << e.tag << " t=" << e.t_us);
}

// DONE (CH12 12.1.3): three lines, the status token, the result hash and the SHA-256 of the manifest bytes.
void check_done(const RunOut& r, const std::string& status) {
  const std::string manifest = apptest::read_text(r.run_dir / "manifest.json");
  REQUIRE(!manifest.empty());
  const std::string hash = status == "REJECTED" ? std::string() : r.result_hash();
  const std::string expect = "status=" + status + "\nresult_hash=" + hash + "\nmanifest_sha256=" +
                             sim::hash::to_hex(sim::hash::sha256(manifest)) + "\n";
  CHECK(r.done == expect);
  CHECK(r.status() == status);
  CHECK(!fs::exists(fs::path(r.run_dir.native() + L".tmp")));
}

std::vector<const EventCopy*> events_of(const RunOut& r, std::string_view name) {
  std::vector<const EventCopy*> out;
  for (const EventCopy& e : r.events)
    if (e.event == name) out.push_back(&e);
  return out;
}

struct Outcome {
  std::size_t looks = 0, track_looks = 0;
  Time t_confirm = -1;
  Time t_end = -1;
  std::string end_reason;
};

Outcome outcome_of(const RunOut& r) {
  Outcome o;
  o.looks = r.looks.size();
  for (const apptest::LookProbe& p : r.looks) o.track_looks += p.kind == "TRACK" ? 1u : 0u;
  if (const EventCopy* e = r.first("TRACK_CONFIRM")) o.t_confirm = e->t_us;
  for (const EventCopy& e : r.events) {
    if (e.event != "TRACK_DELETE" && e.event != "COVERAGE_EXIT") continue;
    o.t_end = e.t_us;
    o.end_reason = e.event == "COVERAGE_EXIT" ? "COVERAGE_EXIT" : e.reason;
  }
  return o;
}

}  // namespace

TEST_CASE("SCN-BLAIR-T1 run 0: closed loop to T_end, status OK, run folder with a valid DONE", "[app][loop]") {
  const RunOut& r = apptest::blair_t1();
  INFO("status " << r.status() << ", wall " << r.wall_s << " s, run folder " << r.run_id);
  info_events(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  CHECK(r.result.reject == sim::app::RejectRule::NONE);
  CHECK(r.run_id == "SCN-BLAIR-T1/s1996-r00000");
  check_done(r, "OK");
  // The file set of the default level L1 (CH12 12.1.2) and the resolved files of Algorithm 2.3.
  for (const char* f : {"config.resolved.toml", "scenario.resolved.toml", "manifest.json", "model_card.md", "DONE",
                        "summary.csv", "quant.csv", "targets.csv", "tracks.csv", "eval_events.csv", "events.csv"}) {
    INFO(f);
    CHECK(fs::exists(r.run_dir / f));
  }
  for (const char* f : {"looks.csv", "truth.csv", "dwells.csv", "detections.csv", "updates.csv", "grid_err.csv"}) {
    INFO(f);
    CHECK(!fs::exists(r.run_dir / f));
  }
  // summary.csv: the fixed row set of CH12 12.6.4 (84 metric rows, 27 count rows, 14 WARN_COUNT rows).
  const apptest::Csv summary = apptest::read_csv(r.run_dir / "summary.csv");
  CHECK(summary.rows.size() == 125);
  for (std::size_t i = 0; i < summary.rows.size(); ++i) CHECK(summary.at(i, "status") == "OK");
  CHECK(apptest::summary_value(r.run_dir, 1) == 0.0);   // FAIL_FRAC: the target is tracked to the end
  // The run constants the observer got (CH13 13.3b.4).
  REQUIRE(r.run_static.has_value());
  CHECK(r.run_static->scenario_id == "SCN-BLAIR-T1");
  CHECK(r.run_static->master_seed == 1996);
  CHECK(r.run_static->run_rel_path == r.run_id);
  CHECK(r.run_static->policy_name == "EDF");
  CHECK(r.run_static->t_end_us == 165000000);
  CHECK(r.run_static->k_max == 5);
  CHECK(r.run_static->radar.eta.size() == 5);
  CHECK(r.run_static->radar.bw_one_way_b.size() == 601);
  CHECK(r.run_static->targets.size() == 1);
  CHECK(r.run_static->plugins.size() == 1);
  CHECK(r.run_static->models.size() == 77);   // the items of U (registry used_if, CH02 2.8.3)
  // The live exploratory indicator has the reasons of the run's manifest (CH13 13.2.0, CH12 Algorithm 12.3).
  const sim::serial::Value* flags = r.manifest.find("flags");
  REQUIRE(flags != nullptr);
  const sim::serial::Value* reasons = flags->find("exploratory_reasons");
  REQUIRE(reasons != nullptr);
  REQUIRE(reasons->is_array());
  std::vector<std::string> manifest_reasons;
  for (const sim::serial::Value& v : reasons->as_array()) manifest_reasons.push_back(v.as_string());
  CHECK(r.run_static->exploratory_reasons == manifest_reasons);
  // env.threads of a single run (CH12 12.7.1): 1.
  const sim::serial::Value* env = r.manifest.find("env");
  REQUIRE(env != nullptr);
  REQUIRE(env->find("threads") != nullptr);
  CHECK(env->find("threads")->as_double() == 1.0);
}

TEST_CASE("SCN-BLAIR-T1: cue, initiation, confirmation and the periodic EDF looks", "[app][loop]") {
  const RunOut& r = apptest::blair_t1();
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  REQUIRE(!r.events.empty());
  // RUN_START first (CH12 12.3.2), t = 0, tag = scenario ID.
  CHECK(r.events.front().event == "RUN_START");
  CHECK(r.events.front().t_us == 0);
  CHECK(r.events.front().tag == "SCN-BLAIR-T1");
  CHECK(r.events.front().source == "ENGINE");
  // Truth and cue rows carry the TargetId; control rows never do (CH12 12.3.1).
  const EventCopy* spawn = r.first("TRUTH_SPAWN");
  REQUIRE(spawn != nullptr);
  CHECK(spawn->t_us == 0);
  CHECK(spawn->target == 0);
  CHECK(spawn->tag == "AIRCRAFT");
  CHECK(spawn->f1 == 4.0);   // mean RCS of benchmark target 1
  CHECK(spawn->source == "TARGET_SIM");
  const EventCopy* cue = r.first("CUE");
  REQUIRE(cue != nullptr);
  CHECK(cue->t_us == 0);   // CH10 10.6.3 [D]: the cue is given at spawn
  CHECK(cue->target == 0);
  CHECK(cue->i1 == 0);     // cue_id: the run's cue counter
  for (const EventCopy& e : r.events) {
    const bool world = e.source == "TARGET_SIM" || e.source == "SENSOR" || e.source == "EVALUATOR";
    if (!world && e.event != "CFG_WARNING") CHECK(!e.target.has_value());
  }
  const EventCopy* init = r.first("TRACK_INIT");
  REQUIRE(init != nullptr);
  CHECK(init->t_us == 0);
  CHECK(init->track == 1);
  CHECK(init->reason == "CUE");
  CHECK(init->i1 == 0);
  const EventCopy* confirm = r.first("TRACK_CONFIRM");
  REQUIRE(confirm != nullptr);
  // The eighth ACQUIRE look ends at 0.701 s: track_mgmt.n_init = 8 (CH07 7.7.4), CH08 EQ-08-030, CH07 REQ-TRK-016.
  CHECK(confirm->t_us == 701000);
  CHECK(confirm->tag == "IMMEDIATE");

  // Looks: eight INIT looks 100 000 us apart from 0 on, then the TRACK looks at the periods of table blair6 for the
  // range band of each request (CH09 EQ-09-001, EQ-09-004, CH08 EQ-08-015), the band of the posterior range after the
  // look before: T1 closes from 78.7 km to 55.1 km and passes 60 km (bands [60, 80) km with T = 980 000 us and
  // [40, 60) km with T = 1 000 000 us), 166 starts before T_end.
  const apptest::EdfLooks want =
      apptest::edf_track_looks(apptest::table_blair6(), 700000, 165000000, apptest::posterior_range(r));
  CHECK(want.starts.size() == 166);
  REQUIRE(r.looks.size() == 8 + want.starts.size());
  for (std::size_t i = 0; i < 8; ++i) {
    CHECK(r.looks[i].kind == "INIT");
    CHECK(r.looks[i].t0_us == static_cast<Time>(i) * 100000);
  }
  // The first TRACK look: r_1 = s_ref + T_1 (CH09 EQ-09-001), s_ref = 700 000 us the start of the last ACQUIRE look
  // (t_sw = 0), T_1 = 980 000 us (band [60, 80) km: the target is at 78.5 km); the beam is free, so the look starts at
  // its release.
  CHECK(r.looks[8].t0_us == 700000 + 980000);
  std::size_t track_looks = 0;
  for (std::size_t i = 8; i < r.looks.size(); ++i) {
    CHECK(r.looks[i].kind == "TRACK");
    CHECK(r.looks[i].t0_us == want.starts[i - 8]);
    ++track_looks;
  }
  CHECK(track_looks == 166);
  CHECK(r.count("LOOK_START") == 174);
  CHECK(r.count("LOOK_END") == 174);
  CHECK(r.count("DEADLINE_MISS") == 0);
  CHECK(r.count("JOB_UNSERVED") == 1);   // the job released for the look after T_end

  // The last instant (CH12 Algorithm 12.1b): SCENARIO_END row, the track's end, the unserved job, RUN_END.
  const EventCopy* end = r.first("SCENARIO_END");
  REQUIRE(end != nullptr);
  CHECK(end->t_us == 165000000);
  CHECK(end->i1 == 1);   // live targets
  CHECK(end->i2 == 1);   // live tracks
  const std::vector<const EventCopy*> deletes = events_of(r, "TRACK_DELETE");
  REQUIRE(deletes.size() == 1);
  CHECK(deletes[0]->t_us == 165000000);
  CHECK(deletes[0]->reason == "SCENARIO_END");
  CHECK(r.events.back().event == "RUN_END");
  CHECK(r.events.back().reason == "OK");
  CHECK(r.events.back().t_us == 165000000);
  CHECK(r.warnings.empty());
  CHECK(r.count("ERROR") == 0);
  CHECK(r.max_live_tracks == 1);
  CHECK(r.view_tracks_missing == 0);
  // The read view at every grid time: `pending` of the track is its unstarted TRACK job (plain EDF keeps one
  // requested from the confirmation on).
  CHECK(r.view_pending_checked >= 3299);   // 20 Hz on (0, 165 s]: the track exists from the first instant on
  CHECK(r.view_pending_with_job > 3200);
  CHECK(r.view_pending_wrong == 0);
}

TEST_CASE("CH09 EQ-09-004: the band of each request is that of the posterior range, not of the truth range",
          "[app][loop]") {
  // SCN-BLAIR-T1 run 19: after one TRACK look near 60 km the truth range of its dwell lies below the band edge
  // 60 000 m of table blair6 and the posterior range after the look lies above it. ALG-EDF-v1 reads the posterior
  // (TrackView.range_upd_m), so the next period is 980 000 us of band [60, 80) km, not 1 000 000 us of band [40, 60) km,
  // and every later start follows from it.
  const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1", .run_index = 19, .tag = "edge_posterior"});
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  REQUIRE(r.count("TRACK_INIT") == 1);   // one track from its confirmation to T_end
  Time s0 = -1;                          // start of the last INIT look
  std::vector<Time> starts;              // TRACK look starts
  for (const apptest::LookProbe& p : r.looks) {
    if (p.kind == "INIT") s0 = p.t0_us;
    else if (p.kind == "TRACK") starts.push_back(p.t0_us);
  }
  const std::function<double(Time)> post = apptest::posterior_range(r);
  const std::function<double(Time)> truth = apptest::dwell_truth_range(r);
  // The TRACK look q with the truth below 60 000 m and the posterior at or above it: one.
  std::vector<std::size_t> split;
  for (std::size_t i = 0; i < starts.size(); ++i) {
    if (truth(starts[i]) < 60000.0 && post(starts[i]) >= 60000.0) split.push_back(i);
  }
  REQUIRE(split.size() == 1);
  const std::size_t q = split.front();
  REQUIRE(q + 2 < starts.size());
  const apptest::PeriodTable& table = apptest::table_blair6();
  CHECK(table.period(truth(starts[q])) == 1000000);
  CHECK(table.period(post(starts[q])) == 980000);
  // The request after look q gives job q + 1 its period: s_{q+2} = s_{q+1} + T (CH09 EQ-09-001, CH08 EQ-08-015).
  CHECK(starts[q + 2] - starts[q + 1] == 980000);
  CHECK(apptest::edf_track_looks(table, s0, 165000000, post).starts == starts);
}

TEST_CASE("SCN-BLAIR-T1: record counts per stream (CH12 12.8.4) and rows seen by the tap", "[app][loop]") {
  const RunOut& r = apptest::blair_t1();
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  // 174 looks: 8 INIT and the 166 TRACK looks of the test case above (table blair6).
  // truth: SPAWN + one SAMPLE per 20 Hz grid time in [0, T_end). timeline: 174 DWELL + 175 JOB (174 DONE, one left).
  // meas: one DET and one TRUTH_ROW per look. track: INIT, INIT_STATE, CONFIRM, END + 166 UPDATE.
  CHECK(r.stream_records("truth") == 1 + 3300);
  CHECK(r.stream_records("timeline") == 174 + 175);
  CHECK(r.stream_records("meas") == 174 + 174);
  CHECK(r.stream_records("track") == 4 + 166);
  // eval: the EVENT records (one per eval_events.csv row), one TARGET, 125 METRIC, 10 QUANT (CH12 Algorithm 12.1b).
  CHECK(r.stream_records("eval") == static_cast<std::int64_t>(r.rows[fid::kEvalEvents]) + 1 + 125 + 10);
  CHECK(r.rows[fid::kTruth] == 3300);
  CHECK(r.rows[fid::kDwells] == 174);     // k = 1, one target: one truth row per dwell
  CHECK(r.rows[fid::kSummary] == 125);
  CHECK(r.rows[fid::kTargets] == 1);
  // CH12 REQ-LOG-014: every truth.csv row equals query_enu at its grid time, bit for bit.
  CHECK(r.truth_rows_checked == 3300);
  CHECK(r.truth_rows_equal == r.truth_rows_checked);
  for (const apptest::TruthCopy& t : r.truth) CHECK(t.in_cov);   // CH10 10.6.3 [D]: T1 stays inside the coverage
}

TEST_CASE("CH02 REQ-ARC-010: no control-software call while a truth item or EVAL_TICK is handled", "[app][loop]") {
  const RunOut& r = apptest::blair_t1();
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  CHECK(r.control_calls_in_truth_items == 0);
}

TEST_CASE("SCN-BLAIR-T2 .. T6 and SCN-ARC-SINGLE: closed loop, status OK, valid DONE", "[app][loop]") {
  const char* scenarios[] = {"scn_blair_t2", "scn_blair_t3", "scn_blair_t4", "scn_blair_t5", "scn_blair_t6",
                             "scn_arc_single"};
  for (const char* name : scenarios) {
    const RunOut r = apptest::run(Case{.scenario = name, .tag = std::string("single_") + name});
    INFO(name << ": status " << r.status());
    info_events(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    check_done(r, "OK");
    CHECK(r.count("TRUTH_SPAWN") == 1);
    CHECK(r.count("TRACK_INIT") >= 1);
    CHECK(r.control_calls_in_truth_items == 0);
    CHECK(r.truth_rows_equal == r.truth_rows_checked);
    const Outcome o = outcome_of(r);
    // The outcome of each run, for the report (the spec gives no expected outcome for these runs under plain EDF).
    std::printf("%-15s looks %4zu (TRACK %4zu), confirmed at %lld us, track end %s at %lld us, FAIL_FRAC %.0f, hash16 %s\n",
                name, o.looks, o.track_looks, static_cast<long long>(o.t_confirm), o.end_reason.c_str(),
                static_cast<long long>(o.t_end), apptest::summary_value(r.run_dir, 1).value_or(-1.0),
                r.result_hash().substr(0, 16).c_str());
  }
}

TEST_CASE("CH03 REQ-EXE-001: the same (M, r) gives the same result; another r changes meas, not truth",
          "[app][determinism]") {
  const RunOut& a = apptest::blair_t1();
  const RunOut b = apptest::run(Case{.scenario = "scn_blair_t1", .tag = "det_same"});
  REQUIRE(a.result.status == sim::log::RunStatus::OK);
  REQUIRE(b.result.status == sim::log::RunStatus::OK);
  CHECK(a.result.result_hash == b.result.result_hash);
  for (const char* s : {"truth", "timeline", "meas", "track", "eval"}) {
    INFO(s);
    CHECK(!a.stream_digest(s).empty());
    CHECK(a.stream_digest(s) == b.stream_digest(s));
  }
  // The manifest digest covers everything but env (EQ-12-004): equal for two runs of the same input.
  const sim::serial::Value* da = a.manifest.find("manifest_digest");
  const sim::serial::Value* db = b.manifest.find("manifest_digest");
  REQUIRE(da != nullptr);
  REQUIRE(db != nullptr);
  CHECK(da->as_string() == db->as_string());

  // Run index 1: other noise and RCS draws, the same Blair truth (it has no random part).
  const RunOut c = apptest::run(Case{.scenario = "scn_blair_t1", .run_index = 1, .tag = "det_r1"});
  REQUIRE(c.result.status == sim::log::RunStatus::OK);
  CHECK(c.run_id == "SCN-BLAIR-T1/s1996-r00001");
  CHECK(c.result.result_hash != a.result.result_hash);
  CHECK(c.stream_digest("meas") != a.stream_digest("meas"));
  CHECK(c.stream_digest("truth") == a.stream_digest("truth"));

  // Another master seed with the same run index: the same holds.
  const RunOut d = apptest::run(Case{.scenario = "scn_blair_t1", .seed = 7, .tag = "det_m7"});
  REQUIRE(d.result.status == sim::log::RunStatus::OK);
  CHECK(d.run_id == "SCN-BLAIR-T1/s7-r00000");
  CHECK(d.stream_digest("meas") != a.stream_digest("meas"));
  CHECK(d.stream_digest("truth") == a.stream_digest("truth"));
}

TEST_CASE("CH03 REQ-EXE-029, CH12 REQ-LOG-005: observer and log level do not change the result", "[app][determinism][TST-LOG-005]") {
  const RunOut& a = apptest::blair_t1();
  REQUIRE(a.result.status == sim::log::RunStatus::OK);
  // Headless: no observer, no tap, no probe.
  const RunOut h = apptest::run(Case{.scenario = "scn_blair_t1", .tag = "headless", .observe = false});
  REQUIRE(h.result.status == sim::log::RunStatus::OK);
  CHECK(h.result.result_hash == a.result.result_hash);
  // Level L3: more files, the same records.
  const RunOut l3 = apptest::run(Case{.scenario = "scn_blair_t1", .set_list = {"logging.level=\"L3\""}, .tag = "level_l3"});
  info_events(l3);
  REQUIRE(l3.result.status == sim::log::RunStatus::OK);
  CHECK(l3.result.result_hash == a.result.result_hash);
  for (const char* f : {"truth.csv", "dwells.csv", "looks.csv", "detections.csv", "updates.csv"}) {
    INFO(f);
    CHECK(fs::exists(l3.run_dir / f));
  }
  CHECK(apptest::read_csv(l3.run_dir / "truth.csv").rows.size() == 3300);
  CHECK(apptest::read_csv(l3.run_dir / "dwells.csv").rows.size() == 174);
  // The rows that several components fill (CH12 12.4.2, 12.5.2, 12.5.4, 12.6.1) close with every producer's columns:
  // one looks.csv row per job (174 DONE, one unserved), one detections.csv row per DET record, one updates.csv row
  // per TRACK_UPDATE record (166), one tracks.csv row per track.
  CHECK(apptest::read_csv(l3.run_dir / "looks.csv").rows.size() == 175);
  CHECK(apptest::read_csv(l3.run_dir / "detections.csv").rows.size() == 174);
  CHECK(apptest::read_csv(l3.run_dir / "updates.csv").rows.size() == 166);
  CHECK(apptest::read_csv(l3.run_dir / "tracks.csv").rows.size() == 1);
  CHECK(apptest::read_csv(a.run_dir / "tracks.csv").rows.size() == 1);
  // CH12 REQ-LOG-011: the L1 events.csv is the L3 file restricted to the rows of minimum level L1.
  const std::vector<std::string> l1_lines = apptest::read_lines(a.run_dir / "events.csv");
  const std::vector<std::string> l3_lines = apptest::read_lines(l3.run_dir / "events.csv");
  CHECK(l3_lines.size() > l1_lines.size());
  std::size_t at = 0;
  for (const std::string& line : l3_lines)
    if (at < l1_lines.size() && line == l1_lines[at]) ++at;
  CHECK(at == l1_lines.size());   // the L1 rows appear in the L3 file in the same order
}

TEST_CASE("Algorithm 2.3: a configuration that S2 rejects gives a REJECTED run folder", "[app][status]") {
  // radar.max_dwells_per_look = 9 is outside its range (CFG_RANGE at S1 / S2).
  const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1", .set_list = {"radar.max_dwells_per_look=9"}, .tag = "rejected"});
  CHECK(r.result.status == sim::log::RunStatus::REJECTED);
  CHECK(r.result.reject == sim::app::RejectRule::CFG);
  CHECK(r.run_id == "SCN-BLAIR-T1/s1996-r00000");
  check_done(r, "REJECTED");
  for (const std::uint8_t byte : r.result.result_hash) CHECK(byte == 0);
  // CH12 12.1.3: a rejection leaves DONE, manifest.json, README.txt and a header-only summary.csv,
  // plus config.resolved.toml if the configuration passed validation.
  CHECK(apptest::read_lines(r.run_dir / "summary.csv").size() == 1);
  CHECK(!fs::exists(r.run_dir / "scenario.resolved.toml"));
  CHECK(!fs::exists(r.run_dir / "events.csv"));
  const sim::serial::Value* validation = r.manifest.find("validation");
  REQUIRE(validation != nullptr);
  REQUIRE(validation->is_array());
  CHECK(!validation->as_array().empty());
  CHECK(r.looks.empty());
}

TEST_CASE("Algorithm 2.3: an existing run folder is OUTPUT_EXISTS and nothing is written", "[app][status]") {
  const RunOut first = apptest::run(Case{.scenario = "scn_blair_t1", .tag = "exists"});
  REQUIRE(first.result.status == sim::log::RunStatus::OK);
  const std::string done = first.done;
  const RunOut second = apptest::run(Case{.scenario = "scn_blair_t1", .tag = "exists", .keep_out = true});
  CHECK(second.result.status == sim::log::RunStatus::REJECTED);
  CHECK(second.result.reject == sim::app::RejectRule::OUTPUT_EXISTS);
  CHECK(second.result.run_id.empty());
  for (const std::uint8_t byte : second.result.result_hash) CHECK(byte == 0);
  CHECK(apptest::read_text(first.run_dir / "DONE") == done);
  CHECK(!fs::exists(fs::path(first.run_dir.native() + L".tmp")));
}

TEST_CASE("Algorithm 2.3: a scenario file that cannot be read gives REJECTED without a folder (PATH)", "[app][status]") {
  const RunOut r = apptest::run(Case{.scenario = "no_such_scenario", .tag = "no_path"});
  CHECK(r.result.status == sim::log::RunStatus::REJECTED);
  CHECK(r.result.reject == sim::app::RejectRule::PATH);
  CHECK(r.result.run_id.empty());
  CHECK(!fs::exists(apptest::out_root() / "no_path"));
}

TEST_CASE("Algorithm 2.3: STOP_USER of the observer ends the run ABORT_USER without run-end records", "[app][status]") {
  const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1", .tag = "stop_user", .stop_at_us = 20000000});
  CHECK(r.result.status == sim::log::RunStatus::ABORT_USER);
  CHECK(r.result.reject == sim::app::RejectRule::NONE);
  check_done(r, "ABORT_USER");
  const sim::serial::Value* run = r.manifest.find("run");
  REQUIRE(run != nullptr);
  const sim::serial::Value* stop = run->find("stop");
  REQUIRE(stop != nullptr);
  REQUIRE(stop->is_object());
  CHECK(stop->find("rule")->as_string() == "STOP_USER");
  CHECK(stop->find("code")->is_null());
  CHECK(stop->find("t_us")->as_string() == "20000000");
  // No plug-in finalize, no TARGET / METRIC / QUANT records: the eval stream holds the EVENT records only.
  CHECK(r.stream_records("eval") == static_cast<std::int64_t>(r.rows[fid::kEvalEvents]));
  CHECK(r.rows[fid::kTargets] == 0);
  CHECK(r.count("RUN_END") == 1);
  CHECK(r.events.back().reason == "ABORT_USER");
  CHECK(r.count("SCENARIO_END") == 0);
  // The records made up to the stop are a prefix of the full run's: 400 grid times and the stop instant's.
  CHECK(r.stream_records("truth") == 1 + 401);
}
