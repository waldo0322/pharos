// SPDX-License-Identifier: MIT
// The nine-row source table of CH13 13.2.15 on a hand-made run folder written with the log unit's writers: every
// rule at the times where it changes, the handling of ACQUIRE tracks, the run-end rules, the equality conditions of
// the table's last column at L3 and L2, the records replay reads besides the table (binding and F1 time, final track
// records, updates.csv positions, release modes, the running look's threshold, plug-in counters, warning totals, the
// look a stopped run left running with the release and deadline of its job, the look that finished at a stop without a
// row, the time of each look by the length of its dwells), and the time index of the replay controls.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/records/row_builder.hpp"
#include "gui/display/cell_text.hpp"
#include "gui/replay/open_checks.hpp"
#include "gui/replay/replay_index.hpp"
#include "gui/replay/run_files.hpp"
#include "gui/replay/run_static_build.hpp"
#include "replay_test_util.hpp"

using namespace sim::gui;
using namespace sim::gui::replay;
using namespace replay_test;
using sim::Time;
using sim::TrackId;
namespace fid = sim::core::file_id;
namespace rec = sim::core::records;
using rec::Event;
using rec::EventRow;

namespace {

constexpr Time ms(double v) { return static_cast<Time>(v * 1000.0 + 0.5); }
constexpr Time kEnd = ms(10'000);

struct LookSpec {
  std::uint64_t job = 0;
  std::string_view kind = "TRACK";
  std::int64_t track = 0;
  std::string_view state = "DONE";
  std::string_view cause = "";
  Time t_req = 0, release = 0, deadline = 0, start = -1, end = -1, t_term = 0;
  std::int64_t k = 1;
  std::int64_t look_no = 0;
  bool posterior = false;
  double x0 = 0.0;          // posterior x_e_m; the others x0 + 1 ... , cov_ij = x0 + 0.5 + i
  Time t_post = -1;
  double p_exist = -1.0;    // < 0: empty
  std::int64_t cons_miss = -1;
  double pd_hat = -1.0;
  bool f1_lost = false;     // looks.csv f1_lost = 1
  std::int64_t target = -1; // truth_target_id of a DONE row with a track; < 0: the TrackId
  Time dwell = 1000;        // dwell_us
};

void write_look(FolderWriter& w, const LookSpec& l) {
  SchemaRow r(fid::kLooks);
  r.set("run", std::int64_t{7}).set("job_id", l.job).set("task_kind", l.kind).set("job_state", l.state);
  if (l.track != 0) r.set("track_id", l.track);
  if (!l.cause.empty()) r.set("end_cause", l.cause);
  r.set("t_req_us", l.t_req).set("release_req_us", l.release).set("release_us", l.release).set("deadline_us", l.deadline);
  r.set("t_term_us", l.t_term).set("rel_deadline_us", l.deadline - l.release).set("k", l.k).set("combine", "BLAIR-OR");
  r.set("dwell_us", l.dwell);
  if (l.start >= 0) {
    r.set("start_us", l.start).set("end_us", l.end).set("look_no", l.look_no);
    r.set("aim_t_us", l.start).set("aim_r_m", 50'000.0 + static_cast<double>(l.job)).set("aim_b_rad", 0.01 * static_cast<double>(l.job));
    r.set("aim_e_rad", 0.02).set("detected", l.posterior);
    if (l.kind != "SEARCH") r.set("threshold_lin", 13.5);   // CH12 12.5.2: empty for a SEARCH look
  }
  if (l.posterior) {
    r.set("t_post_us", l.t_post);
    const char* x[] = {"x_e_m", "x_n_m", "x_u_m", "v_e_mps", "v_n_mps", "v_u_mps"};
    for (int i = 0; i < 6; ++i) r.set(x[i], l.x0 + i);
    const char* cov[] = {"cov_00", "cov_01", "cov_02", "cov_03", "cov_04", "cov_05", "cov_11", "cov_12", "cov_13", "cov_14", "cov_15",
                         "cov_22", "cov_23", "cov_24", "cov_25", "cov_33", "cov_34", "cov_35", "cov_44", "cov_45", "cov_55"};
    for (int i = 0; i < 21; ++i) r.set(cov[i], l.x0 + 0.5 + i);
  }
  if (l.p_exist >= 0.0) r.set("p_exist", l.p_exist);
  if (l.cons_miss >= 0) r.set("cons_miss", l.cons_miss);
  if (l.pd_hat >= 0.0) r.set("pd_hat_used", l.pd_hat);
  if (l.track != 0 && l.state == "DONE") r.set("truth_target_id", l.target >= 0 ? l.target : std::int64_t{l.track});
  if (l.f1_lost) r.set("f1_lost", true);
  w.row(fid::kLooks, r.cells());
}

void write_dwell(FolderWriter& w, std::uint64_t job, std::string_view kind, std::int64_t track, Time look_start, std::int64_t idx,
                 std::int64_t k, Time length = 1000, Time t_sw = 0) {
  SchemaRow r(fid::kDwells);
  const Time s = look_start + t_sw + idx * length;
  r.set("run", std::int64_t{7}).set("start_us", s).set("end_us", s + length).set("idx", idx).set("k", k);
  r.set("look_start_us", look_start).set("task_kind", kind).set("job_id", job).set("waveform", std::int64_t{8});
  if (track != 0) r.set("track_id", track);
  r.set("combine", "BLAIR-OR").set("b_hat_rad", 0.001 * static_cast<double>(s / 1000)).set("e_hat_rad", 0.03);
  r.set("r_hat_m", 60'000.0 + static_cast<double>(job));
  w.row(fid::kDwells, r.cells());
}

void write_event(FolderWriter& w, EventRow e) {
  const sim::core::RowView v = e.view();
  std::vector<sim::core::Cell> c(v.cells.begin(), v.cells.end());
  c[0] = std::int64_t{7};
  w.row(fid::kEvents, c);
}

// The manifest of a run that its user stopped at t_us.
void stop_run(const fs::path& d, Time t_us) {
  using sim::serial::Value;
  edit_manifest(d, [t_us](Value& m) {
    Value stop = Value::object();
    stop.set("t_us", Value::string(std::to_string(t_us)));
    stop.set("code", Value::null());
    stop.set("rule", Value::string("STOP_USER"));
    stop.set("message", Value::string("stopped"));
    m.find("run")->set("stop", std::move(stop));
  });
}

// Both places of the manifest name version 1.0 of looks.csv, whose header has no dwell_us column.
std::string looks_header_1_0() {
  const std::string_view header = rec::log_schema(fid::kLooks)->header;
  constexpr std::string_view last = ",dwell_us";
  REQUIRE(header.ends_with(last));
  return std::string(header.substr(0, header.size() - last.size())) + "\n";
}
void name_looks_1_0(const fs::path& d) {
  using sim::serial::Value;
  edit_manifest(d, [](Value& m) {
    m.find("schemas")->find("csv")->set("looks", Value::string("1.0"));
    for (Value& f : m.find("log")->find("files")->as_array())
      if (f.find("path")->as_string() == "looks.csv") f.set("schema", Value::string("1.0"));
  });
}

// An eval_events.csv row (CH12 12.6.5): EVAL_PRIMARY (cause NONE) or EVAL_FAIL with cause F1 (sub GRID).
void write_eval(FolderWriter& w, Time t_us, Time t_evt_us, std::string_view kind, std::int64_t target, std::int64_t track) {
  SchemaRow r(fid::kEvalEvents);
  r.set("run", std::int64_t{7}).set("t_us", t_us).set("t_evt_us", t_evt_us).set("kind", kind).set("target_id", target);
  r.set("track_id", track);
  if (kind == "EVAL_FAIL") {
    r.set("cause", "F1").set("sub", "GRID");
  } else {
    r.set("cause", "NONE");
  }
  w.row(fid::kEvalEvents, r.cells());
}

// The hand-made run: two tracks, two targets, ten jobs, a stop, a search block (see the cases below).
fs::path write_run(std::string_view name, bool l3, std::string_view opportunistic, bool own_echo = false) {
  const fs::path d = fresh_dir(name);
  FolderWriter w(d);
  // looks.csv in termination order
  write_look(w, {.job = 1, .kind = "INIT", .track = 1, .t_req = ms(1000), .release = ms(1000), .deadline = ms(1200),
                 .start = ms(1100), .end = ms(1101), .t_term = ms(1101), .look_no = 1, .p_exist = 0.5, .cons_miss = 0});
  write_look(w, {.job = 2, .kind = "CONFIRM", .track = 1, .t_req = ms(1101), .release = ms(1500), .deadline = ms(1700),
                 .start = ms(1600), .end = ms(1601), .t_term = ms(1601), .look_no = 2, .posterior = true, .x0 = 1.0,
                 .t_post = ms(1600.5), .p_exist = 0.75, .cons_miss = 0});
  write_look(w, {.job = 3, .kind = "SEARCH", .t_req = ms(2500), .release = ms(2500), .deadline = ms(3500), .start = ms(2500),
                 .end = ms(2501), .t_term = ms(2501)});
  write_look(w, {.job = 5, .kind = "INIT", .track = 2, .t_req = ms(2000), .release = ms(2000), .deadline = ms(2800),
                 .start = ms(2600), .end = ms(2601), .t_term = ms(2601), .look_no = 1, .p_exist = 0.5, .cons_miss = 0});
  write_look(w, {.job = 4, .kind = "CONFIRM", .track = 1, .t_req = ms(1601), .release = ms(2900), .deadline = ms(3100),
                 .start = ms(3000), .end = ms(3002), .t_term = ms(3002), .k = 2, .look_no = 3, .posterior = true, .x0 = 7.0,
                 .t_post = ms(3001), .p_exist = 0.9, .cons_miss = 0, .pd_hat = 0.8});
  write_look(w, {.job = 6, .kind = "TRACK", .track = 1, .state = "DISCARDED", .cause = "EXPIRY", .t_req = ms(3002),
                 .release = ms(4000), .deadline = ms(4500), .t_term = ms(4550)});
  write_look(w, {.job = 7, .kind = "TRACK", .track = 1, .t_req = ms(4550), .release = ms(5000), .deadline = ms(5500),
                 .start = ms(5000), .end = ms(5002), .t_term = ms(5002), .k = 2, .look_no = 4, .p_exist = 0.6, .cons_miss = 1,
                 .pd_hat = 0.7});
  write_look(w, {.job = 8, .kind = "TRACK", .track = 1, .t_req = ms(5002), .release = ms(6000), .deadline = ms(6500),
                 .start = ms(6000), .end = ms(6002), .t_term = ms(6002), .k = 2, .look_no = 5, .p_exist = 0.4, .cons_miss = 2,
                 .pd_hat = 0.7, .f1_lost = true});
  write_look(w, {.job = 9, .kind = "TRACK", .track = 1, .state = "CANCELLED", .cause = "TRACK_END", .t_req = ms(6002),
                 .release = ms(8000), .deadline = ms(8500), .t_term = ms(8000)});
  write_look(w, {.job = 10, .kind = "INIT", .track = 2, .state = "RELEASED", .cause = "SCENARIO_END", .t_req = ms(2601),
                 .release = ms(9000), .deadline = ms(9500), .t_term = kEnd});
  if (l3) {
    write_dwell(w, 1, "INIT", 1, ms(1100), 0, 1);
    write_dwell(w, 2, "CONFIRM", 1, ms(1600), 0, 1);
    write_dwell(w, 3, "SEARCH", 0, ms(2500), 0, 1);
    write_dwell(w, 5, "INIT", 2, ms(2600), 0, 1);
    for (std::int64_t i = 0; i < 2; ++i) write_dwell(w, 4, "CONFIRM", 1, ms(3000), i, 2);
    for (std::int64_t i = 0; i < 2; ++i) write_dwell(w, 7, "TRACK", 1, ms(5000), i, 2);
    for (std::int64_t i = 0; i < 2; ++i) write_dwell(w, 8, "TRACK", 1, ms(6000), i, 2);
  }
  // events.csv in time order (JOB_UPDATE and TRACK_UPDATE are L3 events)
  write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));
  write_event(w, EventRow(Event::TRUTH_SPAWN, ms(500)).target(1).tag("AIRCRAFT"));
  write_event(w, EventRow(Event::TRACK_INIT, ms(1000)).track(1).reason("CUE"));
  if (l3) {   // a high-frequency warning class: its rows are written at L3 only (CH12 12.3.2)
    write_event(w, EventRow(Event::WARNING, ms(1300), sim::core::Source::SENSOR)
                       .job(1)
                       .det(1)
                       .code("W-MONODOMAIN")
                       .tag("MDL-RAD-MONOPULSE-v1"));
  }
  write_event(w, EventRow(Event::TRUTH_SPAWN, ms(1500)).target(2).tag("AIRCRAFT"));
  write_event(w, EventRow(Event::TRACK_INIT, ms(2000)).track(2).reason("CUE"));
  write_event(w, EventRow(Event::TRACK_CONFIRM, ms(3000)).track(1).tag("M-OF-N"));
  write_event(w, EventRow(Event::STOP_START, ms(3500)).reason("DECISION").i1(ms(3800)));
  write_event(w, EventRow(Event::STOP_END, ms(3800)).reason("DECISION"));
  if (l3) write_event(w, EventRow(Event::JOB_UPDATE, ms(4200)).job(6).track(1).i1(ms(4000)).i2(ms(4500)).f1(1000.0));
  if (l3) {
    write_event(w, EventRow(Event::JOB_REQUEST, ms(4550)).job(7).track(1).reason("PERIODIC").tag("TRACK").i1(ms(5000))
                       .i2(ms(5500)).f1(1000.0));
  }
  write_event(w, EventRow(Event::BLOCK_START, ms(4600)).i1(1).i2(ms(4800)));
  write_event(w, EventRow(Event::BLOCK_END, ms(4800)).i1(1));
  if (l3) write_event(w, EventRow(Event::TRACK_UPDATE, ms(5500)).track(1).det(9).i1(1).i2(ms(5499)));
  if (l3) {
    write_event(w, EventRow(Event::JOB_REQUEST, ms(6002)).job(9).track(1).reason("EXPLICIT").tag("TRACK").i1(ms(8000))
                       .i2(ms(8500)).f1(1000.0));
  }
  write_event(w, EventRow(Event::TRUTH_END, ms(7000)).target(2).reason("DECLARED_END"));
  write_event(w, EventRow(Event::TRACK_DELETE, ms(8000)).track(1).reason("COUNT_K").i1(2));
  write_event(w, EventRow(Event::SCENARIO_END, kEnd).i1(1).i2(1));
  write_event(w, EventRow(Event::TRACK_DELETE, kEnd).track(2).reason("SCENARIO_END").i1(0));
  write_event(w, EventRow(Event::JOB_UNSERVED, kEnd).job(10).track(2));
  write_event(w, EventRow(Event::PLUGIN_COUNT, kEnd).i1(0).f1(7.0).tag("shed_tracks"));
  write_event(w, EventRow(Event::RUN_END, kEnd).reason("OK"));
  if (l3) {   // updates.csv: an opportunistic update of track 1 after its last own posterior row (job 4, 3.002 s)
    SchemaRow r(fid::kUpdates);
    r.set("run", std::int64_t{7}).set("t_us", ms(7000)).set("track_id", std::int64_t{1});
    r.set("job_id", std::uint64_t{8});
    r.set("opportunistic", true).set("t_post_us", ms(6999)).set("x_e_m", 70.0).set("x_n_m", 71.0).set("x_u_m", 72.0);
    w.row(fid::kUpdates, r.cells());
  }
  // tracks.csv, targets.csv, truth.csv
  for (const auto& [id, create, confirm, end, reason, looks, hits, bound] :
       {std::tuple<std::int64_t, Time, Time, Time, std::string_view, std::int64_t, std::int64_t, std::int64_t>{
            1, ms(1000), ms(3000), ms(8000), "COUNT_K", 5, 2, 1},
        {2, ms(2000), -1, kEnd, "SCENARIO_END", 1, 0, -1}}) {
    SchemaRow r(fid::kTracks);
    r.set("run", std::int64_t{7}).set("track_id", id).set("init_cause", "CUE").set("t_create_us", create).set("t_end_us", end);
    if (confirm >= 0) r.set("t_confirm_us", confirm);
    r.set("end_reason", reason).set("class_id", "aircraft").set("n_looks", looks).set("n_hits", hits);
    if (bound >= 0) r.set("bind_target_id", bound);
    w.row(fid::kTracks, r.cells());
  }
  for (const auto& [id, spawn, end, reason] : {std::tuple<std::int64_t, Time, Time, std::string_view>{1, ms(500), kEnd, "SCENARIO_END"},
                                               {2, ms(1500), ms(7000), "DECLARED_END"}}) {
    SchemaRow r(fid::kTargets);
    r.set("run", std::int64_t{7}).set("target_id", id).set("class_id", "aircraft").set("t_spawn_us", spawn).set("t_end_us", end);
    r.set("end_reason", reason).set("t_in_us", spawn + ms(500)).set("state", "CENSORED").set("cause", "NONE");
    if (id == 1) r.set("t_f1_us", ms(5500));
    w.row(fid::kTargets, r.cells());
  }
  for (Time t = 0; t < kEnd; t += ms(500)) {
    for (const auto& [id, spawn, end] : {std::tuple<std::int64_t, Time, Time>{1, ms(500), kEnd}, {2, ms(1500), ms(7000)}}) {
      if (t < spawn || t >= end) continue;
      SchemaRow r(fid::kTruth);
      r.set("run", std::int64_t{7}).set("t_us", t).set("target_id", id).set("p_e_m", 1000.0 * static_cast<double>(id) + sim::to_seconds(t));
      r.set("in_cov", true);
      w.row(fid::kTruth, r.cells());
    }
  }
  w.touch(fid::kQuant);
  // eval_events.csv: track 1 becomes the primary of target 1 at its confirmation; the evaluator decides F1 for the
  // target at 5.5 s (between the own looks ending at 5.002 s and 6.002 s), the event time of targets.csv t_f1_us.
  write_eval(w, ms(3000), ms(3000), "EVAL_PRIMARY", 1, 1);
  write_eval(w, ms(5500), ms(5500), "EVAL_FAIL", 1, 1);
  // summary.csv WARN_COUNT rows (CH12 12.6.4): every occurrence at every log level
  for (const auto& [cls, n] : {std::pair<std::string_view, std::int64_t>{"W-MONODOMAIN", 5}, {"W-HIGHLOAD", 0}}) {
    SchemaRow r(fid::kSummary);
    r.set("run", std::int64_t{7}).set("status", "OK").set("metric", "WARN_COUNT").set("group", cls);
    r.set("form", "COUNT");
    r.set("value", static_cast<double>(n)).set("n", n);
    w.row(fid::kSummary, r.cells());
  }
  FinishSpec spec;
  spec.level = l3 ? "L3" : "L2";
  spec.config_toml = "[radar]\nbeam_switch_us = 0\ndwell_time_us = 1000\n\n[run]\nend_us = " + std::to_string(kEnd) +
                     "\n\n[track_class.aircraft]\ndwells = 2\nweight = 1.0\n\n[tracker.assoc]\nopportunistic = \"" +
                     std::string(opportunistic) + "\"\n";
  if (own_echo) spec.config_toml += "\n[models]\nMDL-RAD-MULTITGT-v1 = \"OWN-ECHO\"\n";
  spec.scenario_toml = minimal_scenario();
  w.finish(spec);
  return d;
}

// The configuration-only RunStatic with an eta table of two bands: eta(1) = 13.5, eta(2) = 27.0.
const RunStaticBuilder with_eta = [](const RunFolder& f, std::string*) -> std::optional<RunStatic> {
  const sim::serial::TomlParseResult c = sim::serial::parse_toml(f.config_toml);
  const sim::serial::TomlParseResult s = sim::serial::parse_toml(f.scenario_toml);
  RunStatic rs = run_static_without_models(run_identity(f.manifest), c.root, s.root);
  rs.radar.eta = {13.5, 27.0};
  return rs;
};

ReplayIndex& index_of(std::string_view name, bool l3, std::string_view opportunistic = "ON", bool own_echo = false) {
  static std::vector<std::pair<std::string, std::unique_ptr<ReplayIndex>>> cache;
  for (auto& [n, ix] : cache) {
    if (n == name) return *ix;
  }
  std::optional<sim::serial::JsonSchema> schema = embedded_manifest_schema();
  REQUIRE(schema.has_value());
  RunFolder rf;
  const OpenError e = check_run_folder(write_run(name, l3, opportunistic, own_echo), *schema, rf);
  INFO(to_token(e.reason) << " " << e.file << " " << e.detail);
  REQUIRE(e.ok());
  auto ix = std::make_unique<ReplayIndex>();
  REQUIRE(ix->build(std::move(rf), nullptr, nullptr, with_eta));
  cache.emplace_back(std::string(name), std::move(ix));
  return *cache.back().second;
}

ReplayTables at(const ReplayIndex& ix, Time t, std::int64_t n_wedges = 16) {
  ReplayTables out;
  ix.tables_at(t, n_wedges, 5'000'000, out);
  return out;
}

std::vector<TrackId> track_ids(const ReplayTables& t) {
  std::vector<TrackId> v;
  for (const TrackRow& r : t.tracks) v.push_back(r.id);
  return v;
}
std::vector<sim::JobId> job_ids(const ReplayTables& t) {
  std::vector<sim::JobId> v;
  for (const JobRow& j : t.unstarted) v.push_back(j.id);
  return v;
}
std::vector<std::int64_t> target_ids(const ReplayTables& t) {
  std::vector<std::int64_t> v;
  for (const TruthRow& g : t.truth) v.push_back(cell_as_int(g.cells[2]));
  return v;
}

}  // namespace

TEST_CASE("13.2.15 live tracks, status and init_phase", "[gui_replay][13.2.15]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  CHECK(track_ids(at(ix, ms(999))).empty());
  ReplayTables t = at(ix, ms(1000));
  REQUIRE(track_ids(t) == std::vector<TrackId>{1});
  CHECK(t.tracks[0].status == sim::TrackStatus::INIT);
  CHECK(t.tracks[0].init_phase == InitPhase::ACQUIRE);
  CHECK(std::isnan(t.tracks[0].x_upd[0]));  // no row with posterior columns: not drawn
  CHECK(std::isnan(t.tracks[0].p_exist));
  t = at(ix, ms(1101));
  CHECK(t.tracks[0].init_phase == InitPhase::ACQUIRE);  // the INIT look had a least-squares fix only
  CHECK(t.tracks[0].p_exist == 0.5);
  t = at(ix, ms(1600.5));  // t_post_us <= t, but the row is chosen by end_us (13.2.15)
  CHECK(std::isnan(t.tracks[0].x_upd[0]));
  t = at(ix, ms(1601));
  CHECK(t.tracks[0].init_phase == InitPhase::CONFIRMING);
  CHECK(t.tracks[0].x_upd == std::array<double, 6>{1, 2, 3, 4, 5, 6});
  CHECK(t.tracks[0].p_upd[0] == 1.5);
  CHECK(t.tracks[0].p_upd[20] == 21.5);
  CHECK(t.tracks[0].t_last_update_us == ms(1600.5));
  CHECK(t.tracks[0].p_exist == 0.75);
  CHECK(t.tracks[0].t_confirmed_us == sim::gui::kNoTimeUs);
  t = at(ix, ms(2999));
  CHECK(t.tracks[0].status == sim::TrackStatus::INIT);
  t = at(ix, ms(3000));
  CHECK(t.tracks[0].status == sim::TrackStatus::CONFIRMED);
  CHECK(t.tracks[0].init_phase == InitPhase::NONE);
  CHECK(t.tracks[0].t_confirmed_us == ms(3000));
  CHECK(t.tracks[0].x_upd[0] == 1.0);  // job 4 runs until 3.002 s
  t = at(ix, ms(3002));
  CHECK(t.tracks[0].x_upd[0] == 7.0);
  CHECK(t.tracks[0].k_decl == 2);
  CHECK(t.tracks[0].n_looks == 3);
  CHECK(std::string(t.tracks[0].cls.name) == "aircraft");
  REQUIRE(track_ids(t) == std::vector<TrackId>{1, 2});
  CHECK(t.tracks[1].init_phase == InitPhase::ACQUIRE);
  t = at(ix, ms(5002));  // a miss: the posterior stays, p_exist and the misses come from the miss row
  CHECK(t.tracks[0].x_upd[0] == 7.0);
  CHECK(t.tracks[0].p_exist == 0.6);
  CHECK(t.tracks[0].consecutive_misses == 1);
  // An update from another track's look at 5.5 s restarts the count. An L2 run does not record it.
  CHECK(at(ix, ms(5499)).tracks[0].consecutive_misses == 1);
  CHECK(at(ix, ms(5500)).tracks[0].consecutive_misses == 0);
  CHECK(at(ix, ms(6002)).tracks[0].consecutive_misses == 2);  // the next own look brings its own count
  CHECK(at(index_of("rules_l2", false), ms(5500)).tracks[0].consecutive_misses == 1);
  CHECK(track_ids(at(ix, ms(7999))) == std::vector<TrackId>{1, 2});
  CHECK(track_ids(at(ix, ms(8000))) == std::vector<TrackId>{2});
  CHECK(track_ids(at(ix, kEnd)).empty());  // SCENARIO_END deletes the rest
}

TEST_CASE("13.2.15 pending jobs: t_req <= t and start > t, or t_term > t when never started", "[gui_replay][13.2.15]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  ReplayTables t = at(ix, ms(1050));
  REQUIRE(job_ids(t) == std::vector<sim::JobId>{1});
  CHECK(t.unstarted[0].state == JobStateCode::RELEASED);
  CHECK(t.unstarted[0].kind == JobKindCode::INIT);
  CHECK(t.unstarted[0].track == 1);
  CHECK(t.tracks[0].has_pending);
  CHECK(t.tracks[0].pending.release_us == ms(1000));
  CHECK(job_ids(at(ix, ms(1100))).empty());  // job 1 started at 1.1 s
  t = at(ix, ms(1101));
  REQUIRE(job_ids(t) == std::vector<sim::JobId>{2});
  CHECK(t.unstarted[0].state == JobStateCode::PENDING);  // release 1.5 s
  CHECK(t.unstarted[0].release_us == ms(1500));
  CHECK(t.unstarted[0].deadline_us == ms(1700));
  CHECK(job_ids(at(ix, ms(2000))) == std::vector<sim::JobId>{4, 5});
  CHECK(job_ids(at(ix, ms(2500))) == std::vector<sim::JobId>{4, 5});  // job 3 (search) starts as it is requested
  CHECK(job_ids(at(ix, ms(4549))) == std::vector<sim::JobId>{6, 10});
  CHECK(job_ids(at(ix, ms(4550))) == std::vector<sim::JobId>{7, 10});  // job 6 DISCARDED at its expiry
  CHECK(job_ids(at(ix, ms(7999))) == std::vector<sim::JobId>{9, 10});
  CHECK(job_ids(at(ix, ms(8000))) == std::vector<sim::JobId>{10});     // job 9 CANCELLED with its track
  t = at(ix, kEnd);  // 13.2.15: a job left at the run end is still pending at T_end
  REQUIRE(job_ids(t) == std::vector<sim::JobId>{10});
  CHECK(t.unstarted[0].state == JobStateCode::RELEASED);
}

TEST_CASE("13.2.15 beam: the running look, stops (OVERHEAD) and search blocks (RESERVED)", "[gui_replay][13.2.15]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  ReplayTables t = at(ix, ms(1099));
  CHECK(t.beam.state == BeamStateCode::FREE);
  CHECK_FALSE(t.beam.has_running);
  t = at(ix, ms(1100));
  CHECK(t.beam.state == BeamStateCode::LOOK);
  REQUIRE(t.beam.has_running);
  CHECK(t.beam.running.job.id == 1);
  CHECK(t.beam.running.job.state == JobStateCode::RUNNING);
  CHECK(t.beam.busy_until_us == ms(1101));
  CHECK(t.beam.running.threshold_lin == 13.5);
  CHECK(at(ix, ms(1101)).beam.state == BeamStateCode::FREE);
  t = at(ix, ms(3001));
  REQUIRE(t.beam.has_running);
  REQUIRE(t.beam.running.dwells.size() == 2);  // both started dwells of the running look (13.3b.4 running)
  CHECK(t.beam.running.dwells[1].start_us == ms(3001));
  t = at(ix, ms(3500));
  CHECK(t.beam.state == BeamStateCode::OVERHEAD);
  CHECK(t.beam.busy_until_us == ms(3800));
  CHECK(at(ix, ms(3800)).beam.state == BeamStateCode::FREE);
  t = at(ix, ms(4700));
  CHECK(t.beam.state == BeamStateCode::RESERVED);
  CHECK(t.beam.busy_until_us == ms(4800));
  CHECK(at(ix, ms(4000)).beam.next_block_start_us == ms(4600));
}

TEST_CASE("13.2.15 live targets and truth: last grid sample <= t; alive at T_end when the run ended it",
          "[gui_replay][13.2.15]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  CHECK(target_ids(at(ix, ms(499))).empty());
  ReplayTables t = at(ix, ms(749));
  REQUIRE(target_ids(t) == std::vector<std::int64_t>{1});
  CHECK(cell_as_int(t.truth[0].cells[1]) == ms(500));
  CHECK(t.truth[0].state == TargetEvalState::PRE);
  t = at(ix, ms(6999));
  CHECK(target_ids(t) == std::vector<std::int64_t>{1, 2});
  CHECK(cell_as_int(t.truth[1].cells[1]) == ms(6500));
  CHECK(t.truth[0].state == TargetEvalState::OPEN);
  CHECK(target_ids(at(ix, ms(7000))) == std::vector<std::int64_t>{1});  // TRUTH_END at 7 s
  t = at(ix, kEnd);  // 13.2.15: t_end_us = T_end and end_reason SCENARIO_END: still in the live END truth table
  REQUIRE(target_ids(t) == std::vector<std::int64_t>{1});
  CHECK(cell_as_int(t.truth[0].cells[1]) == ms(9500));
}

TEST_CASE("13.2.15 wedges: dwells started at or before t (L3), else the looks.csv aims (L2)", "[gui_replay][13.2.15]") {
  const ReplayIndex& l3 = index_of("rules_l3", true);
  ReplayTables t = at(l3, ms(6500));
  REQUIRE(t.wedges.size() == 10);
  CHECK(t.wedges.front().kind == JobKindCode::INIT);
  CHECK(t.wedges.back().t_us == ms(6001));
  t = at(l3, ms(6500), 3);
  REQUIRE(t.wedges.size() == 3);
  CHECK(t.wedges[0].t_us == ms(5001));
  CHECK(t.wedges[1].t_us == ms(6000));
  CHECK(t.wedges[1].r_hat_m == 60'008.0);
  CHECK_FALSE(t.wedges[1].running);
  t = at(l3, ms(6000));
  CHECK(t.wedges.back().t_us == ms(6000));
  CHECK(t.wedges.back().running);  // its look ends at 6.002 s
  const ReplayIndex& l2 = index_of("rules_l2", false);
  t = at(l2, ms(6500));
  REQUIRE(t.wedges.size() == 7);  // one per started look, in start order: jobs 1, 2, 3, 5, 4, 7, 8
  CHECK(t.wedges.front().kind == JobKindCode::INIT);
  CHECK(t.wedges[2].kind == JobKindCode::SEARCH);
  CHECK(t.wedges.back().t_us == ms(6000));
  CHECK(t.wedges.back().r_hat_m == 50'008.0);

  const auto dir = write_run("unknown_look_kind", false, "ON");
  auto looks = read_file(dir / "looks.csv");
  const auto first_kind = looks.find(",INIT,");
  REQUIRE(first_kind != looks.npos);
  looks.replace(first_kind + 1, 4, "TEST");
  write_file(dir / "looks.csv", looks);
  edit_manifest(dir, [&](auto& manifest) {
    for (auto& file : manifest.find("log")->find("files")->as_array())
      if (file.find("path")->as_string() == "looks.csv")
        file.set("sha256_content", sim::serial::Value::string(sha256_hex(looks)));
  });
  auto schema = embedded_manifest_schema();
  REQUIRE(schema);
  RunFolder folder;
  REQUIRE(check_run_folder(dir, *schema, folder).ok());
  ReplayIndex unknown;
  REQUIRE(unknown.build(std::move(folder), nullptr, nullptr, with_eta));
  const auto first_look = at(unknown, ms(1101));
  REQUIRE(first_look.wedges.size() == 1);
  CHECK_FALSE(first_look.wedges.front().kind);
}

TEST_CASE("13.2.15 equality conditions at L3 and L2", "[gui_replay][13.2.15][REQ-GUI-019]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  ReplayConditions c = ix.conditions_at(ms(1101));
  CHECK(c.posterior_unequal == std::vector<TrackId>{1});  // ACQUIRE: no posterior row
  CHECK(c.wedges_equal);
  CHECK(c.truth_equal);
  c = ix.conditions_at(ms(4000));
  CHECK(c.posterior_unequal == std::vector<TrackId>{2});
  CHECK(c.job_unequal == std::vector<sim::JobId>{6});     // JOB_UPDATE of job 6 at 4.2 s is after t
  CHECK(ix.conditions_at(ms(4300)).job_unequal.empty());
  CHECK(ix.conditions_at(ms(5600)).posterior_unequal == std::vector<TrackId>{1, 2});  // opportunistic update 5.5 s
  CHECK(ix.conditions_at(ms(6002)).posterior_unequal == std::vector<TrackId>{2});     // own look after it

  const ReplayIndex& l2 = index_of("rules_l2", false);
  c = l2.conditions_at(ms(4000));
  CHECK(c.posterior_unequal == std::vector<TrackId>{1, 2});  // L2: an opportunistic update cannot be ruled out
  CHECK(c.job_unequal == std::vector<sim::JobId>{6, 10});    // L2: JOB_UPDATE cannot be checked
  CHECK_FALSE(c.wedges_equal);
  const ReplayIndex& off = index_of("rules_l2_off", false, "OFF");
  CHECK(off.conditions_at(ms(4000)).posterior_unequal == std::vector<TrackId>{2});  // opportunistic OFF
  const ReplayIndex& own = index_of("rules_l2_own_echo", false, "ON", true);
  CHECK(own.conditions_at(ms(4000)).posterior_unequal == std::vector<TrackId>{2});
}

TEST_CASE("13.2.15 ended tracks, eval binding and counters", "[gui_replay]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  ReplayTables t = at(ix, ms(9000));
  REQUIRE(t.ended.size() == 1);
  CHECK(t.ended[0].id == 1);
  CHECK(ix.stores().strings.text(t.ended[0].event) == "TRACK_DELETE");
  CHECK(ix.stores().strings.text(t.ended[0].reason) == "COUNT_K");
  // the ended-track symbol's position without updates.csv (L2): the last row with posterior columns (job 4, x0 = 7)
  const ReplayTables l2 = at(index_of("rules_l2", false), ms(9000));
  REQUIRE(l2.ended.size() == 1);
  CHECK(l2.ended[0].p_last == std::array<double, 3>{7.0, 8.0, 9.0});
  // with updates.csv (L3): its later opportunistic update at 7 s, the position the live tap keeps (13.1.4)
  CHECK(t.ended[0].p_last == std::array<double, 3>{70.0, 71.0, 72.0});
  t = at(ix, ms(3002));
  REQUIRE(t.eval_tracks.size() == 2);
  CHECK(t.eval_tracks[0].target_id == 1);
  CHECK(t.counters.deadline_misses == 0);
}

TEST_CASE("13.2.15 OCC store: the EQ-13-005 bins of the rows (the stop and the search block in their bins)",
          "[gui_replay][TV-GUI-002]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  const RecordStore& occ = ix.stores()[Ring::OCC];
  const Time bin = ix.run_static().gui.util_bin_us;
  REQUIRE(occ.size() == static_cast<std::size_t>((ix.t_end() + bin - 1) / bin));
  Time total = 0;
  for (std::size_t i = 0; i < occ.size(); ++i) {
    for (int k = 1; k < occ.columns(); ++k) total += cell_as_int(occ.row(i)[k]);
  }
  CHECK(total == ix.t_end());
  const OccBin b3 = occ_from_cells(occ.row(static_cast<std::size_t>(ms(3500) / bin)));
  CHECK(b3.o.stop_decision_us == ms(300));   // STOP_START [3.5 s, 3.8 s)
  const OccBin b4 = occ_from_cells(occ.row(static_cast<std::size_t>(ms(4600) / bin)));
  CHECK(b4.o.reserved_us == ms(200));        // BLOCK_START [4.6 s, 4.8 s)
}

TEST_CASE("13.2.8 replay sources: binding and F1 time while seeking; the final tracks.csv record of every track",
          "[gui_replay][13.2.8]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  ReplayTables t = at(ix, ms(5002));   // job 7 is the last DONE row: bound to target 1; F1 not yet decided
  REQUIRE_FALSE(t.eval_tracks.empty());
  CHECK(t.eval_tracks[0].target_id == 1);
  CHECK_FALSE(t.eval_tracks[0].f1_lost);
  CHECK(t.eval_tracks[0].t_f1_us == kNoTimeUs);
  t = at(ix, ms(5750));                // between the own looks: the EVAL_FAIL row of 5.5 s is processed
  REQUIRE_FALSE(t.eval_tracks.empty());
  CHECK(t.eval_tracks[0].f1_lost);
  CHECK(t.eval_tracks[0].t_f1_us == ms(5500));
  t = at(ix, ms(6002));
  REQUIRE_FALSE(t.eval_tracks.empty());
  CHECK(t.eval_tracks[0].f1_lost);
  CHECK(t.eval_tracks[0].t_f1_us == ms(5500));
  t = at(ix, ms(9000));                // track 1 ended at 8 s and keeps the state it had then
  REQUIRE(t.ended_eval.size() == 1);
  CHECK(t.ended_eval[0].id == 1);
  CHECK(t.ended_eval[0].f1_lost);
  CHECK(t.ended_eval[0].t_f1_us == ms(5500));
  const std::vector<TrackFinal>& fin = ix.track_finals();
  REQUIRE(fin.size() == 2);
  CHECK(fin[0].id == 1);
  CHECK(fin[0].n_looks == 5);
  CHECK(fin[0].n_hits == 2);
  CHECK(fin[0].bind_target_id == 1);
  CHECK(fin[0].cls == "aircraft");
  CHECK(fin[1].id == 2);
  CHECK(fin[1].n_looks == 1);
  CHECK(fin[1].n_hits == 0);
  CHECK(fin[1].bind_target_id == kNoTargetId);
}

TEST_CASE("13.2.8 F1 state: the primary's EVAL_FAIL row by processing time, at its event time, kept at the end",
          "[gui_replay][13.2.8]") {
  // Target 1 has the primary track 1 and a second bound track 2. The evaluator records the F1 decision of target 1 at
  // 5.5 s for the event time 5.45 s, between track 1's own looks ending at 5.002 s and 6.002 s; track 1 ends at 5.8 s,
  // before that second look. Track 2's look ending at 5.602 s carries f1_lost = 1 (its bound target failed), but the
  // live evaluator gives F1 only to the primary track (eval::TrackEval).
  const fs::path d = fresh_dir("f1_rows");
  {
    FolderWriter w(d);
    write_look(w, {.job = 1, .kind = "TRACK", .track = 1, .t_req = ms(4000), .release = ms(5000), .deadline = ms(5500),
                   .start = ms(5000), .end = ms(5002), .t_term = ms(5002), .look_no = 3});
    write_look(w, {.job = 2, .kind = "TRACK", .track = 2, .t_req = ms(4000), .release = ms(5600), .deadline = ms(6000),
                   .start = ms(5600), .end = ms(5602), .t_term = ms(5602), .look_no = 2, .f1_lost = true, .target = 1});
    write_look(w, {.job = 3, .kind = "TRACK", .track = 1, .state = "CANCELLED", .cause = "TRACK_END", .t_req = ms(5002),
                   .release = ms(6000), .deadline = ms(6500), .t_term = ms(5800)});
    write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));
    write_event(w, EventRow(Event::TRACK_INIT, ms(1000)).track(1).reason("CUE"));
    write_event(w, EventRow(Event::TRACK_CONFIRM, ms(3000)).track(1).tag("M-OF-N"));
    write_event(w, EventRow(Event::TRACK_INIT, ms(4000)).track(2).reason("CUE"));
    write_event(w, EventRow(Event::TRACK_DELETE, ms(5800)).track(1).reason("COUNT_K").i1(2));
    write_eval(w, ms(3000), ms(3000), "EVAL_PRIMARY", 1, 1);
    write_eval(w, ms(5500), ms(5450), "EVAL_FAIL", 1, 1);
    for (const auto& [id, end, reason] : {std::tuple<std::int64_t, Time, std::string_view>{1, ms(5800), "COUNT_K"},
                                          {2, kEnd, "SCENARIO_END"}}) {
      SchemaRow r(fid::kTracks);
      r.set("run", std::int64_t{7}).set("track_id", id).set("init_cause", "CUE").set("t_create_us", id == 1 ? ms(1000) : ms(4000));
      r.set("t_end_us", end).set("end_reason", reason).set("class_id", "aircraft").set("bind_target_id", std::int64_t{1});
      w.row(fid::kTracks, r.cells());
    }
    for (const sim::core::FileId f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTruth}) w.touch(f);
    FinishSpec spec;
    spec.level = "L2";
    spec.config_toml = minimal_config(kEnd);
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
  }
  std::optional<sim::serial::JsonSchema> schema = embedded_manifest_schema();
  REQUIRE(schema.has_value());
  RunFolder rf;
  const OpenError e = check_run_folder(d, *schema, rf);
  INFO(to_token(e.reason) << " " << e.file << " " << e.detail);
  REQUIRE(e.ok());
  ReplayIndex ix;
  REQUIRE(ix.build(std::move(rf)));
  const auto eval_of = [](const ReplayTables& t, TrackId id) -> const EvalTrackRow& {
    const auto it = std::find_if(t.eval_tracks.begin(), t.eval_tracks.end(), [id](const EvalTrackRow& r) { return r.id == id; });
    REQUIRE(it != t.eval_tracks.end());
    return *it;
  };
  CHECK_FALSE(eval_of(at(ix, ms(5499)), 1).f1_lost);   // the event time has passed; the decision is not processed yet
  ReplayTables t = at(ix, ms(5500));
  CHECK(eval_of(t, 1).f1_lost);
  CHECK(eval_of(t, 1).t_f1_us == ms(5450));
  t = at(ix, ms(5750));
  CHECK(eval_of(t, 1).f1_lost);
  CHECK(eval_of(t, 1).t_f1_us == ms(5450));
  CHECK(eval_of(t, 2).target_id == 1);
  CHECK_FALSE(eval_of(t, 2).f1_lost);
  CHECK(eval_of(t, 2).t_f1_us == kNoTimeUs);
  t = at(ix, ms(6000));                // ended at 5.8 s: the faded row keeps the state of its end
  REQUIRE(t.ended.size() == 1);
  REQUIRE(t.ended_eval.size() == 1);
  CHECK(t.ended_eval[0].id == 1);
  CHECK(t.ended_eval[0].target_id == 1);
  CHECK(t.ended_eval[0].f1_lost);
  CHECK(t.ended_eval[0].t_f1_us == ms(5450));
}

TEST_CASE("replay shows archived event names from events.csv", "[gui_replay][13.2.10]") {
  const auto d = fresh_dir("archived_events");
  {
    FolderWriter w(d);
    w.raw(fid::kEvents, "run,t_us,event,qclass,source,target_id,track_id,job_id,det_id,reason,code,i1,i2,f1,f2,f3,tag\n"
                        "7,1000,RELOOK_ADVANCE,,HOST_JOB,,1,2,,,,400000,320000,,,,\n"
                        "7,2000,RELOOK_CREATE,,HOST_JOB,,2,3,,,,,,,,,\n");
    for (const auto f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks, fid::kEvalEvents, fid::kTruth,
                         fid::kLooks}) w.touch(f);
    FinishSpec spec;
    spec.config_toml = minimal_config(ms(1000));
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
  }
  const auto schema = embedded_manifest_schema();
  REQUIRE(schema);
  RunFolder rf;
  REQUIRE(check_run_folder(d, *schema, rf).ok());
  ReplayIndex ix;
  REQUIRE(ix.build(std::move(rf)));
  const auto& events = ix.stores()[Ring::EVENT];
  REQUIRE(events.size() == 2);
  const auto& col = display::ring_columns(Ring::EVENT)[2];
  CHECK(display::cell_screen_text(events.row(0)[2], col, ix.stores().strings) == "RELOOK_ADVANCE");
  CHECK(display::cell_screen_text(events.row(1)[2], col, ix.stores().strings) == "RELOOK_CREATE");
}

TEST_CASE("Waiting jobs use the releases, clamp and deadline at the replay time", "[gui_replay][13.2.9]") {
  const auto d = fresh_dir("waiting_times");
  {
    FolderWriter w(d);
    write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));
    write_event(w, EventRow(Event::CLAMP_MIN_REVISIT, ms(100)).job(1).track(1).i1(ms(110)).i2(ms(300)));
    write_event(w, EventRow(Event::JOB_REQUEST, ms(100)).job(1).track(1).reason("EXPLICIT").tag("TRACK")
                       .i1(ms(300)).i2(ms(450)).f1(1000.0));
    write_event(w, EventRow(Event::JOB_UPDATE, ms(160)).job(1).track(1).i1(ms(180)).i2(ms(600)).f1(1000.0));
    write_event(w, EventRow(Event::JOB_UPDATE, ms(200)).job(1).track(1).i1(ms(250)).i2(ms(500)).f1(1000.0));
    write_event(w, EventRow(Event::CLAMP_MIN_REVISIT, ms(200)).job(1).track(1).i1(ms(225)).i2(ms(400)));
    write_event(w, EventRow(Event::JOB_UPDATE, ms(200)).job(1).track(1).i1(ms(400)).i2(ms(350)).f1(1000.0));
    write_event(w, EventRow(Event::JOB_UPDATE, ms(240)).job(1).track(1).i1(ms(320)).i2(ms(370)).f1(1000.0));
    write_look(w, {.job = 1, .track = 1, .t_req = ms(100), .release = ms(320), .deadline = ms(370),
                   .start = ms(340), .end = ms(341), .t_term = ms(341), .look_no = 1});
    for (const auto f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks, fid::kEvalEvents, fid::kTruth})
      w.touch(f);
    FinishSpec spec;
    spec.level = "L3";
    spec.config_toml = minimal_config(ms(1000));
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
  }
  const auto schema = embedded_manifest_schema();
  REQUIRE(schema);
  RunFolder rf;
  REQUIRE(check_run_folder(d, *schema, rf).ok());
  ReplayIndex ix;
  REQUIRE(ix.build(std::move(rf)));
  const auto check = [&](Time t, Time requested, Time effective, Time deadline, bool clamped) {
    INFO(t);
    const auto table = at(ix, t);
    REQUIRE(table.unstarted.size() == 1);
    const auto& j = table.unstarted.front();
    CHECK(j.release_req_us == requested);
    CHECK(j.release_us == effective);
    CHECK(j.deadline_us == deadline);
    CHECK(j.clamped == clamped);
    CHECK(j.state == (effective <= t ? JobStateCode::RELEASED : JobStateCode::PENDING));
  };
  check(ms(150), ms(110), ms(300), ms(450), true);
  check(ms(160), ms(180), ms(180), ms(600), false);
  check(ms(190), ms(180), ms(180), ms(600), false);
  check(ms(200), ms(225), ms(400), ms(350), true);
  check(ms(240), ms(320), ms(320), ms(370), false);
  check(ms(199), ms(180), ms(180), ms(600), false);
}

TEST_CASE("A look that v1.0.x repeated early with FAST waits at its new time", "[gui_replay][13.2.9]") {
  // Job 1 misses at 0.101 s. The next look of the track, job 2, moves from 0.5 s to 0.2 s and keeps its relative deadline.
  const auto d = fresh_dir("relook_advance");
  {
    FolderWriter w(d);
    std::string events(rec::log_schema(fid::kEvents)->header);
    events += "\n7,0,RUN_START,,ENGINE,,,,,,,,,,,,SCN-BLAIR-T1\n"
              "7,101000,JOB_REQUEST,,POLICY_L1,,1,2,,PERIODIC,,500000,900000,,,,TRACK\n"
              "7,101000,RELOOK_ADVANCE,,HOST_JOB,,1,2,,,,500000,200000,,,,\n";
    w.raw(fid::kEvents, events);
    w.raw(fid::kLooks, looks_header_1_0());
    for (const auto f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks, fid::kEvalEvents, fid::kTruth})
      w.touch(f);
    FinishSpec spec;
    spec.level = "L3";
    spec.status = "ABORT_USER";
    spec.config_toml = minimal_config(ms(1000));
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
  }
  stop_run(d, ms(190));
  name_looks_1_0(d);
  RunFolder rf;
  REQUIRE(check_run_folder(d, embedded_manifest_schema().value(), rf).ok());
  ReplayIndex ix;
  REQUIRE(ix.build(std::move(rf)));
  const ReplayTables r = at(ix, ms(150));
  REQUIRE(r.unstarted.size() == 1);
  CHECK(r.unstarted.front().release_us == ms(200));
  CHECK(r.unstarted.front().release_req_us == ms(200));
  CHECK(r.unstarted.front().deadline_us == ms(600));
  CHECK_FALSE(r.unstarted.front().clamped);
}

TEST_CASE("The time of a look follows the length of its own dwells", "[gui_replay][13.2.9]") {
  // The configuration has dwells of 1 ms and a beam switch of 0.1 ms. Job 1 has three dwells, requested with 1 ms,
  // updated to 2 ms, at one instant to 1 ms and 1.5 ms, and to the 2 ms of its look. Job 2, one dwell of 1.5 ms, never
  // starts. Only an L3 run records the requests and updates.
  constexpr Time start = ms(340), end = start + 3 * ms(2) + 100;
  for (const bool l3 : {true, false}) {
    INFO((l3 ? "L3" : "L2"));
    const auto d = fresh_dir(l3 ? "look_time_l3" : "look_time_l2");
    {
      FolderWriter w(d);
      write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));
      if (l3) {
        write_event(w, EventRow(Event::JOB_REQUEST, ms(100)).job(1).track(1).reason("EXPLICIT").tag("TRACK")
                           .i1(ms(300)).i2(ms(450)).f1(1000.0));
        write_event(w, EventRow(Event::JOB_UPDATE, ms(160)).job(1).track(1).i1(ms(180)).i2(ms(600)).f1(2000.0));
        write_event(w, EventRow(Event::JOB_UPDATE, ms(200)).job(1).track(1).i1(ms(250)).i2(ms(500)).f1(1000.0));
        write_event(w, EventRow(Event::JOB_UPDATE, ms(200)).job(1).track(1).i1(ms(400)).i2(ms(450)).f1(1500.0));
        write_event(w, EventRow(Event::JOB_UPDATE, ms(240)).job(1).track(1).i1(ms(320)).i2(ms(370)).f1(2000.0));
        write_event(w, EventRow(Event::JOB_REQUEST, end).job(2).track(1).reason("EXPLICIT").tag("TRACK")
                           .i1(ms(900)).i2(ms(990)).f1(1500.0));
        for (std::int64_t i = 0; i < 3; ++i) write_dwell(w, 1, "TRACK", 1, start, i, 3, 2'000, 100);
      }
      write_look(w, {.job = 1, .track = 1, .t_req = ms(100), .release = ms(320), .deadline = ms(370), .start = start,
                     .end = end, .t_term = end, .k = 3, .look_no = 1, .dwell = 2000});
      write_look(w, {.job = 2, .track = 1, .state = "RELEASED", .cause = "SCENARIO_END", .t_req = end,
                     .release = ms(900), .deadline = ms(990), .t_term = ms(1000), .dwell = 1500});
      for (const auto f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks, fid::kEvalEvents, fid::kTruth})
        w.touch(f);
      FinishSpec spec;
      spec.level = l3 ? "L3" : "L2";
      spec.config_toml = minimal_config(ms(1000));
      const std::string no_switch = "beam_switch_us = 0";
      spec.config_toml.replace(spec.config_toml.find(no_switch), no_switch.size(), "beam_switch_us = 100");
      spec.scenario_toml = minimal_scenario();
      w.finish(spec);
    }
    const auto schema = embedded_manifest_schema();
    REQUIRE(schema);
    RunFolder rf;
    REQUIRE(check_run_folder(d, *schema, rf).ok());
    ReplayIndex ix;
    REQUIRE(ix.build(std::move(rf)));
    const auto waiting = [&](Time t) {
      INFO("t = " << t);
      const ReplayTables r = at(ix, t);
      REQUIRE(r.unstarted.size() == 1);
      return r.unstarted.front().exec_us;
    };
    // Three dwells and the switch: the length in force at t (L3), or the length of the look itself (L2).
    CHECK(waiting(ms(100)) == (l3 ? 3'100 : 6'100));
    CHECK(waiting(ms(159)) == (l3 ? 3'100 : 6'100));
    CHECK(waiting(ms(160)) == 6'100);
    CHECK(waiting(ms(199)) == 6'100);
    CHECK(waiting(ms(200)) == (l3 ? 4'600 : 6'100));
    CHECK(waiting(ms(239)) == (l3 ? 4'600 : 6'100));
    CHECK(waiting(ms(240)) == 6'100);
    CHECK(waiting(start - 1) == 6'100);
    CHECK(waiting(ms(199)) == 6'100);   // and back
    for (const Time t : {start, start + 1, end - 1}) {
      INFO("t = " << t);
      const ReplayTables r = at(ix, t);
      REQUIRE(r.beam.has_running);
      CHECK(r.beam.running.job.exec_us == 6'100);
      CHECK(r.beam.running.job.end_us == 346'100);
      CHECK(r.beam.busy_until_us == 346'100);
      CHECK(r.beam.running.first_dwell_us == 340'100);
    }
    CHECK_FALSE(at(ix, end).beam.has_running);
    CHECK(waiting(end) == 1'600);
    CHECK(waiting(ms(1000)) == 1'600);
    // The beams of the look keep the length of its dwells, while it runs and afterwards: one per started dwell from
    // dwells.csv, one for the look from its looks.csv row.
    for (const auto& [t, dwells] : {std::pair<Time, std::size_t>{start + 100, 1}, {start + 2'100, 2}, {end, 3},
                                    {ms(1000), 3}}) {
      INFO("t = " << t);
      const ReplayTables r = at(ix, t);
      CHECK(r.wedges.size() == (l3 ? dwells : 1));
      for (const Wedge& beam : r.wedges) {
        CHECK(beam.dwell_us == 2'000);
        CHECK(beam.running == (t < end));
      }
    }
  }
}

TEST_CASE("Only a recording of looks.csv 1.0 may leave out the length of a dwell", "[gui_replay][13.2.9]") {
  // One job with a request, an update and the start of its look, which runs at the stop. The three rows hold the
  // length in f1; f2, the range that gives it, stays empty.
  const std::string_view kinds[] = {"JOB_REQUEST", "JOB_UPDATE", "LOOK_START"};
  const auto opened = [](std::string_view name, bool old, std::set<int> without, ReplayIndex& ix) {
    const fs::path d = fresh_dir(name);
    {
      FolderWriter w(d);
      write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));                         // line 2
      std::vector<EventRow> rows{
          EventRow(Event::JOB_REQUEST, ms(180)).job(2).track(1).reason("PERIODIC").tag("TRACK").i1(ms(190)).i2(ms(205)),
          EventRow(Event::JOB_UPDATE, ms(185)).job(2).track(1).i1(ms(192)).i2(ms(207)),
          EventRow(Event::LOOK_START, ms(200)).job(2).track(1).tag("TRACK").i1(2).i2(ms(200))};  // lines 3 to 5
      for (int i = 0; i < 3; ++i) {
        if (!without.contains(i)) rows[i].f1(1500.0);
        write_event(w, rows[i]);
      }
      if (old) w.raw(fid::kLooks, looks_header_1_0());
      else w.touch(fid::kLooks);
      for (const auto f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks, fid::kEvalEvents, fid::kTruth})
        w.touch(f);
      FinishSpec spec;
      spec.status = "ABORT_USER";
      spec.config_toml = minimal_config(ms(1000));
      spec.scenario_toml = minimal_scenario();
      w.finish(spec);
    }
    stop_run(d, ms(201));
    if (old) name_looks_1_0(d);
    RunFolder rf;
    REQUIRE(check_run_folder(d, embedded_manifest_schema().value(), rf).ok());
    CHECK(rf.looks_1_0 == old);
    return ix.build(std::move(rf)) ? std::string() : ix.error();
  };
  ReplayIndex complete;
  CHECK(opened("lengths_complete", false, {}, complete).empty());
  CHECK(at(complete, ms(200)).beam.running.job.exec_us == 3'000);
  for (int i = 0; i < 3; ++i) {
    INFO(kinds[i]);
    ReplayIndex damaged;
    CHECK(opened("lengths_without_" + std::to_string(i), false, {i}, damaged) ==
          "events.csv, line " + std::to_string(3 + i) + ": column f1 of the " + std::string(kinds[i]) +
              " row has no dwell length.");
  }
  // A recording of version 1.0 has none of them: every dwell has the length of the configuration, 1 ms.
  ReplayIndex old;
  CHECK(opened("lengths_1_0", true, {0, 1, 2}, old).empty());
  for (const Time t : {ms(180), ms(185)}) {
    const ReplayTables r = at(old, t);
    REQUIRE(r.unstarted.size() == 1);
    CHECK((r.unstarted[0].k > 0 ? r.unstarted[0].exec_us : r.unstarted[0].dwell_us) == (t < ms(185) ? 1'000 : 2'000));
  }
  CHECK(at(old, ms(200)).beam.running.job.exec_us == 2'000);
}

TEST_CASE("A stopped run shows the jobs that waited at the stop from their events", "[gui_replay][13.2.15]") {
  // Beam switch 0.1 ms, stop at 0.241 s. Job 1 runs at the stop, jobs 2, 3 and 5 wait: none of them has a looks.csv row.
  // Job 4 was cancelled and has one. JOB_RELEASE and LOOK_START hold the number of dwells; it can change with every
  // JOB_UPDATE, so each of them gives it from the last request or update on. A search job has one dwell without them.
  const auto folder = [](std::string_view name, std::string_view level, bool stopped) {
    const fs::path d = fresh_dir(name);
    {
      FolderWriter w(d);
      write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));
      for (const TrackId track : {1u, 2u, 3u}) write_event(w, EventRow(Event::TRACK_INIT, ms(50)).track(track).reason("CUE"));
      if (level == "L3") {
        write_event(w, EventRow(Event::CLAMP_MIN_REVISIT, ms(100)).job(1).track(1).i1(ms(110)).i2(ms(300)));
        write_event(w, EventRow(Event::JOB_REQUEST, ms(100)).job(1).track(1).reason("EXPLICIT").tag("TRACK")
                           .i1(ms(300)).i2(ms(450)).f1(1500.0));
        write_event(w, EventRow(Event::JOB_REQUEST, ms(150)).job(3).track(2).reason("PERIODIC").tag("INIT")
                           .i1(ms(260)).i2(ms(500)).f1(2000.0));
        write_event(w, EventRow(Event::JOB_UPDATE, ms(160)).job(1).track(1).i1(ms(200)).i2(ms(400)).f1(2000.0));
        write_event(w, EventRow(Event::JOB_REQUEST, ms(170)).job(4).track(3).reason("EXPLICIT").tag("CONFIRM")
                           .i1(ms(180)).i2(ms(300)).f1(1000.0));
        write_event(w, EventRow(Event::JOB_RELEASE, ms(180)).job(4).track(3).tag("CONFIRM").i1(ms(300)).i2(2));
        write_event(w, EventRow(Event::JOB_RELEASE, ms(200)).job(1).track(1).tag("TRACK").i1(ms(400)).i2(3));
        write_event(w, EventRow(Event::JOB_CANCEL, ms(210)).job(4).track(3).reason("TRACK_END"));
        write_event(w, EventRow(Event::JOB_UPDATE, ms(220)).job(1).track(1).i1(ms(220)).i2(ms(400)).f1(1000.0));
        write_event(w, EventRow(Event::JOB_REQUEST, ms(230)).job(2).reason("EXPLICIT").tag("SEARCH")
                           .i1(ms(235)).i2(ms(900)).f1(1000.0));
        write_event(w, EventRow(Event::JOB_REQUEST, ms(230)).job(5).reason("EXPLICIT").tag("SEARCH")
                           .i1(ms(950)).i2(ms(1900)).f1(1000.0));
        write_event(w, EventRow(Event::JOB_RELEASE, ms(235)).job(2).tag("SEARCH").i1(ms(900)).i2(1));
        write_event(w, EventRow(Event::LOOK_START, ms(240)).job(1).track(1).tag("TRACK").i1(2).i2(ms(240.1)).f1(1000.0));
      }
      write_look(w, {.job = 4, .kind = "CONFIRM", .track = 3, .state = "CANCELLED", .cause = "TRACK_END",
                     .t_req = ms(170), .release = ms(180), .deadline = ms(300), .t_term = ms(210), .k = 2});
      for (const auto f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks, fid::kEvalEvents, fid::kTruth})
        w.touch(f);
      FinishSpec spec;
      spec.level = std::string(level);
      if (stopped) spec.status = "ABORT_USER";
      spec.config_toml = minimal_config(ms(1000));
      const std::string no_switch = "beam_switch_us = 0";
      spec.config_toml.replace(spec.config_toml.find(no_switch), no_switch.size(), "beam_switch_us = 100");
      spec.scenario_toml = minimal_scenario();
      w.finish(spec);
    }
    if (stopped) stop_run(d, ms(241));
    RunFolder rf;
    REQUIRE(check_run_folder(d, embedded_manifest_schema().value(), rf).ok());
    auto ix = std::make_unique<ReplayIndex>();
    REQUIRE(ix->build(std::move(rf)));
    return ix;
  };
  const auto l3 = folder("stopped_waiting_l3", "L3", true);
  CHECK(l3->waiting_recorded());

  struct Waiting {
    sim::JobId job;
    JobKindCode kind;
    TrackId track;
    Time requested, release, deadline;
    int k;         // 0: no event gives it
    Time exec_us;  // the time of the look, or 0
    Time dwell_us; // the length of a dwell where the count is not known
  };
  const auto check = [&l3](Time t, const std::vector<Waiting>& expected) {
    INFO("t = " << t);
    const ReplayTables r = at(*l3, t);
    std::vector<sim::JobId> ids, unknown;
    for (const Waiting& e : expected) {
      ids.push_back(e.job);
      if (e.k == 0) unknown.push_back(e.job);
    }
    REQUIRE(job_ids(r) == ids);
    for (std::size_t i = 0; i < expected.size(); ++i) {
      const Waiting& e = expected[i];
      const JobRow& j = r.unstarted[i];
      INFO("job " << e.job);
      CHECK(j.kind == e.kind);
      CHECK(j.track == e.track);
      CHECK(j.release_req_us == e.requested);
      CHECK(j.release_us == e.release);
      CHECK(j.deadline_us == e.deadline);
      CHECK(j.clamped == (e.release > e.requested));
      CHECK(j.state == (e.release <= t ? JobStateCode::RELEASED : JobStateCode::PENDING));
      CHECK(int{j.k} == e.k);
      CHECK(j.exec_us == e.exec_us);
      if (e.k == 0) CHECK(j.dwell_us == e.dwell_us);
      CHECK(job_dwell_us(j, 100) == (e.k > 0 ? (e.exec_us - 100) / e.k : e.dwell_us));
      // The track's row names the job as its next one.
      for (const TrackRow& track : r.tracks) {
        if (track.id != e.track) continue;
        CHECK(track.has_pending);
        CHECK(track.pending.release_us == e.release);
        CHECK(int{track.pending.k} == e.k);
      }
    }
    CHECK(l3->conditions_at(t).job_unequal == unknown);
  };
  using enum JobKindCode;
  const Waiting first{1, TRACK, 1, ms(110), ms(300), ms(450), 0, 0, 1'500};
  const Waiting updated{1, TRACK, 1, ms(200), ms(200), ms(400), 3, 6'100, 0};
  const Waiting again{1, TRACK, 1, ms(220), ms(220), ms(400), 2, 2'100, 0};
  const Waiting search{2, SEARCH, 0, ms(235), ms(235), ms(900), 1, 1'100, 0};
  const Waiting open{3, INIT, 2, ms(260), ms(260), ms(500), 0, 0, 2'000};
  const Waiting later{5, SEARCH, 0, ms(950), ms(950), ms(1900), 1, 1'100, 0};
  check(ms(99), {});
  check(ms(100), {first});
  check(ms(149), {first});
  check(ms(150), {first, open});
  check(ms(160), {updated, open});
  check(ms(200), {updated, open, {4, CONFIRM, 3, ms(180), ms(180), ms(300), 2, 2'100, 0}});
  check(ms(210), {updated, open});
  check(ms(219), {updated, open});
  check(ms(220), {again, open});
  check(ms(230), {again, search, open, later});
  check(ms(239), {again, search, open, later});
  for (const Time t : {ms(240), ms(241)}) {
    check(t, {search, open, later});
    const ReplayTables r = at(*l3, t);
    REQUIRE(r.beam.has_running);
    CHECK(r.beam.running.job.id == 1);
    CHECK(int{r.beam.running.job.k} == 2);
    CHECK(r.beam.running.job.exec_us == 2'100);
  }
  check(ms(100), {first});   // and back

  // Below L3 the folder does not hold these jobs: the empty list is not a number of waiting jobs.
  const auto l2 = folder("stopped_waiting_l2", "L2", true);
  CHECK_FALSE(l2->waiting_recorded());
  CHECK(at(*l2, ms(241)).unstarted.empty());
  CHECK(folder("finished_waiting_l2", "L2", false)->waiting_recorded());
}

TEST_CASE("13.2.9 pending jobs carry the release mode of their JOB_REQUEST row (L3)", "[gui_replay][13.2.9]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  ReplayTables t = at(ix, ms(4600));
  const auto job = [&t](sim::JobId id) -> const JobRow& {
    const auto it = std::find_if(t.unstarted.begin(), t.unstarted.end(), [id](const JobRow& j) { return j.id == id; });
    REQUIRE(it != t.unstarted.end());
    return *it;
  };
  CHECK(job(7).release_mode == static_cast<std::uint8_t>(sim::plugin::ReleaseMode::PERIODIC));
  t = at(ix, ms(7999));
  CHECK(job(9).release_mode == static_cast<std::uint8_t>(sim::plugin::ReleaseMode::EXPLICIT));
}

TEST_CASE("13.3b.4 the running look's threshold is radar.threshold_lin(k) of RunStatic, for SEARCH looks too",
          "[gui_replay][13.3b.4]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  ReplayTables t = at(ix, ms(2500));   // job 3, SEARCH, k = 1: its threshold_lin cell is empty (CH12 12.5.2)
  REQUIRE(t.beam.has_running);
  CHECK(t.beam.running.job.id == 3);
  CHECK(t.beam.running.threshold_lin == ix.run_static().radar.eta[0]);
  t = at(ix, ms(3001));                // job 4, CONFIRM, k = 2
  REQUIRE(t.beam.has_running);
  CHECK(t.beam.running.threshold_lin == ix.run_static().radar.eta[1]);
}

TEST_CASE("Counters: plug-in counters from PLUGIN_COUNT; WARN_COUNT totals of summary.csv from the run end on",
          "[gui_replay][13.2.9]") {
  const ReplayIndex& l3 = index_of("rules_l3", true);
  ReplayTables t = at(l3, ms(9000));
  CHECK(t.counters.plugin_counters.empty());   // the rows are written after finalize
  REQUIRE(t.counters.warnings.size() == 1);    // the one L3 WARNING row so far
  CHECK(l3.stores().strings.text(t.counters.warnings[0].name) == "W-MONODOMAIN");
  CHECK(t.counters.warnings[0].value == 1);
  t = at(l3, kEnd);
  REQUIRE(t.counters.plugin_counters.size() == 1);
  CHECK(t.counters.plugin_counters[0].plugin == 0);
  CHECK(l3.stores().strings.text(t.counters.plugin_counters[0].name) == "shed_tracks");
  CHECK(t.counters.plugin_counters[0].sum == 7.0);
  REQUIRE(t.counters.warnings.size() == 1);    // W-HIGHLOAD with 0 occurrences is not a row
  CHECK(l3.stores().strings.text(t.counters.warnings[0].name) == "W-MONODOMAIN");
  CHECK(t.counters.warnings[0].value == 5);
  const ReplayIndex& l2 = index_of("rules_l2", false);
  CHECK(at(l2, ms(9000)).counters.warnings.empty());   // L2: no row of the high-frequency class
  t = at(l2, kEnd);
  REQUIRE(t.counters.warnings.size() == 1);
  CHECK(t.counters.warnings[0].value == 5);
}

TEST_CASE("13.2.9 a stopped run: the look running at the stop (LOOK_START, no looks.csv row) is cut at t_last",
          "[gui_replay][TV-GUI-002]") {
  const fs::path d = fresh_dir("stopped_look");
  {
    FolderWriter w(d);
    write_look(w, {.job = 1, .kind = "INIT", .track = 1, .t_req = ms(50), .release = ms(50), .deadline = ms(150),
                   .start = ms(100), .end = ms(101), .t_term = ms(101), .look_no = 1});
    write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));
    write_event(w, EventRow(Event::TRACK_INIT, ms(50)).track(1).reason("CUE"));
    write_event(w, EventRow(Event::LOOK_START, ms(200)).job(2).track(1).tag("TRACK").i1(1).i2(ms(200)).f1(1000.0));
    for (const sim::core::FileId f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks, fid::kEvalEvents,
                                      fid::kTruth}) {
      w.touch(f);
    }
    FinishSpec spec;
    spec.status = "ABORT_USER";
    spec.config_toml = minimal_config(ms(1000));
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
  }
  edit_manifest(d, [](sim::serial::Value& m) {
    sim::serial::Value stop = sim::serial::Value::object();
    stop.set("t_us", sim::serial::Value::string(std::to_string(ms(250))));
    stop.set("code", sim::serial::Value::null());
    stop.set("rule", sim::serial::Value::string("STOP_USER"));
    stop.set("message", sim::serial::Value::string("stopped"));
    m.find("run")->set("stop", std::move(stop));
  });
  std::optional<sim::serial::JsonSchema> schema = embedded_manifest_schema();
  REQUIRE(schema.has_value());
  RunFolder rf;
  const OpenError e = check_run_folder(d, *schema, rf);
  INFO(to_token(e.reason) << " " << e.file << " " << e.detail);
  REQUIRE(e.ok());
  ReplayIndex ix;
  REQUIRE(ix.build(std::move(rf)));
  const RecordStore& occ = ix.stores()[Ring::OCC];
  REQUIRE(occ.size() == 1);   // one bin, cut at the stop time 0.25 s
  CHECK(ix.t_end() == ms(250));
  CHECK(ix.next_record_time(ix.t_end()) == ix.t_end());
  const OccBin b = occ_from_cells(occ.row(0));
  CHECK(b.o.init_us == ms(1));        // job 1, [0.100, 0.101) s
  CHECK(b.o.track_us == ms(50));      // the running TRACK look [0.200, 0.250) s
  CHECK(b.o.idle_us == ms(250) - ms(1) - ms(50));
  // The beam agrees with the bin: the LOOK_START row gives job, kind, k and first dwell start, from its start through
  // the stop time (the live END snapshot still shows the look running).
  CHECK(at(ix, ms(199)).beam.state == BeamStateCode::FREE);
  for (const Time t : {ms(200), ms(225), ms(250)}) {
    INFO("t = " << t);
    const ReplayTables r = at(ix, t);
    CHECK(r.beam.state == BeamStateCode::LOOK);
    REQUIRE(r.beam.has_running);
    CHECK(r.beam.running.job.id == 2);
    CHECK(r.beam.running.job.kind == JobKindCode::TRACK);
    CHECK(r.beam.running.job.track == 1);
    CHECK(r.beam.running.job.k == 1);
    CHECK(r.beam.running.job.state == JobStateCode::RUNNING);
    CHECK(r.beam.running.job.start_us == ms(200));
    CHECK(r.beam.running.first_dwell_us == ms(200));
  }
  CHECK(at(ix, ms(251)).beam.state == BeamStateCode::FREE);   // nothing is recorded after the stop
  CHECK(ix.stores().ended_look.empty());                      // the look did not finish
}

TEST_CASE("A look that finished when the run stopped is over in the replay", "[gui_replay][13.2.9]") {
  // The hook after the look of job 2 stopped the run: looks.csv has no row of the look, LOOK_END has its end. The look
  // takes a beam switch of 0.1 ms and two dwells of 2 ms from 0.2 s, and ends 1.1 ms after its deadline.
  const fs::path d = fresh_dir("stopped_finished");
  {
    FolderWriter w(d);
    write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));
    write_event(w, EventRow(Event::TRACK_INIT, ms(50)).track(1).reason("CUE"));
    write_event(w, EventRow(Event::JOB_REQUEST, ms(180)).job(2).track(1).reason("PERIODIC").tag("TRACK").i1(ms(190))
                       .i2(ms(203)).f1(2000.0));
    write_event(w, EventRow(Event::LOOK_START, ms(200)).job(2).track(1).tag("TRACK").i1(2).i2(ms(200.1)).f1(2000.0));
    write_event(w, EventRow(Event::LOOK_END, ms(204.1)).job(2).track(1).i1(ms(200)).i2(1'100));
    for (std::int64_t i = 0; i < 2; ++i) write_dwell(w, 2, "TRACK", 1, ms(200), i, 2, 2000, 100);
    for (const sim::core::FileId f : {fid::kLooks, fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks,
                                      fid::kEvalEvents, fid::kTruth}) {
      w.touch(f);
    }
    FinishSpec spec;
    spec.status = "ABORT_USER";
    spec.config_toml = minimal_config(ms(1000));
    const std::string no_switch = "beam_switch_us = 0";
    spec.config_toml.replace(spec.config_toml.find(no_switch), no_switch.size(), "beam_switch_us = 100");
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
  }
  stop_run(d, ms(204.1));
  const auto schema = embedded_manifest_schema();
  REQUIRE(schema);
  RunFolder rf;
  REQUIRE(check_run_folder(d, *schema, rf).ok());
  ReplayIndex ix;
  REQUIRE(ix.build(std::move(rf)));
  CHECK(ix.t_end() == ms(204.1));
  CHECK(at(ix, ms(199)).beam.state == BeamStateCode::FREE);
  for (const Time t : {ms(200), ms(202.1), Time{204'099}}) {
    INFO("t = " << t);
    const ReplayTables r = at(ix, t);
    CHECK(r.beam.state == BeamStateCode::LOOK);
    REQUIRE(r.beam.has_running);
    CHECK(r.beam.running.job.id == 2);
    CHECK(r.beam.running.job.state == JobStateCode::RUNNING);
    CHECK(r.beam.busy_until_us == ms(204.1));
    for (const Wedge& w : r.wedges) CHECK(w.running);
  }
  for (const Time t : {ms(204.1), ms(205)}) {
    INFO("t = " << t);
    const ReplayTables r = at(ix, t);
    CHECK(r.beam.state == BeamStateCode::FREE);
    CHECK_FALSE(r.beam.has_running);
    REQUIRE(r.wedges.size() == 2);
    for (const Wedge& w : r.wedges) {
      CHECK_FALSE(w.running);
      CHECK(w.kind == JobKindCode::TRACK);
      CHECK(w.dwell_us == 2'000);
    }
  }
  // The row of the look has what the events and dwells of the folder give, and nothing else.
  const RecordStores& stores = ix.stores();
  const auto columns = display::ring_columns(Ring::LOOK);
  REQUIRE(stores.ended_look.size() == columns.size());
  const std::vector<std::pair<std::string_view, std::int64_t>> numbers{
      {"run", 7}, {"job_id", 2}, {"track_id", 1}, {"t_req_us", 180'000}, {"release_req_us", 190'000},
      {"release_us", 190'000}, {"deadline_us", 203'000}, {"start_us", 200'000}, {"end_us", 204'100},
      {"t_term_us", 204'100}, {"lateness_us", 1'100}, {"k", 2}, {"wf0", 8}, {"dwell_us", 2'000}};
  const std::vector<std::pair<std::string_view, std::string_view>> texts{{"task_kind", "TRACK"}, {"job_state", "DONE"}};
  for (std::size_t c = 0; c < columns.size(); ++c) {
    const std::string_view name = columns[c].name;
    INFO(name);
    const Cell cell = stores.ended_look[c];
    const auto number = std::find_if(numbers.begin(), numbers.end(), [&](const auto& x) { return x.first == name; });
    const auto text = std::find_if(texts.begin(), texts.end(), [&](const auto& x) { return x.first == name; });
    if (number != numbers.end()) CHECK(cell_as_int(cell) == number->second);
    else if (text != texts.end()) CHECK(stores.strings.text(cell) == text->second);
    else if (name == "clamped") CHECK(cell == cell_bool(false));
    else CHECK(cell_empty(cell));
  }
  // The look is no recorded row, and the bin has its time once.
  CHECK(stores[Ring::LOOK].size() == 0);
  REQUIRE(stores[Ring::OCC].size() == 1);
  const OccBin b = occ_from_cells(stores[Ring::OCC].row(0));
  CHECK(b.o.track_us == 4'000);
  CHECK(b.o.sw_us == 100);
  CHECK(b.o.idle_us == 200'000);
}

namespace {

// A stopped L3 run whose TRACK job 2 was requested at 0.180 s (JOB_REQUEST: release 0.190 s, deadline 0.205 s), maybe
// updated at 0.185 s (JOB_UPDATE: release 0.192 s, deadline 0.207 s), started at 0.200 s (LOOK_START) and was still
// running at the stop at 0.2005 s, so that looks.csv has no row of it.
void build_stopped_requested(ReplayIndex& ix, std::string_view name, bool updated) {
  const fs::path d = fresh_dir(name);
  {
    FolderWriter w(d);
    write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));
    write_event(w, EventRow(Event::TRACK_INIT, ms(50)).track(1).reason("CUE"));
    write_event(w, EventRow(Event::JOB_REQUEST, ms(180)).job(2).track(1).reason("PERIODIC").tag("TRACK").i1(ms(190))
                       .i2(ms(205)).f1(1000.0));
    if (updated)
      write_event(w, EventRow(Event::JOB_UPDATE, ms(185)).job(2).track(1).i1(ms(192)).i2(ms(207)).f1(1000.0));
    write_event(w, EventRow(Event::LOOK_START, ms(200)).job(2).track(1).tag("TRACK").i1(1).i2(ms(200)).f1(1000.0));
    for (const sim::core::FileId f : {fid::kLooks, fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks,
                                      fid::kEvalEvents, fid::kTruth}) {
      w.touch(f);
    }
    FinishSpec spec;
    spec.status = "ABORT_USER";
    spec.config_toml = minimal_config(ms(1000));
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
  }
  edit_manifest(d, [](sim::serial::Value& m) {
    sim::serial::Value stop = sim::serial::Value::object();
    stop.set("t_us", sim::serial::Value::string(std::to_string(ms(200.5))));
    stop.set("code", sim::serial::Value::null());
    stop.set("rule", sim::serial::Value::string("STOP_USER"));
    stop.set("message", sim::serial::Value::string("stopped"));
    m.find("run")->set("stop", std::move(stop));
  });
  std::optional<sim::serial::JsonSchema> schema = embedded_manifest_schema();
  REQUIRE(schema.has_value());
  RunFolder rf;
  const OpenError e = check_run_folder(d, *schema, rf);
  INFO(to_token(e.reason) << " " << e.file << " " << e.detail);
  REQUIRE(e.ok());
  REQUIRE(ix.build(std::move(rf)));
}

}  // namespace

TEST_CASE("13.2.9 a stopped run: the running look's job has the release and deadline of its JOB_REQUEST and JOB_UPDATE",
          "[gui_replay][13.2.9]") {
  // CH12 12.3.2: JOB_REQUEST i1 = release, i2 = deadline; JOB_UPDATE i1 = new release, i2 = new deadline. The Gantt
  // readout of the running job (CH13 13.2.9) shows these two columns.
  ReplayIndex requested;
  build_stopped_requested(requested, "stopped_requested", false);
  ReplayIndex updated;
  build_stopped_requested(updated, "stopped_updated", true);
  for (const Time t : {ms(200), ms(200.5)}) {
    INFO("t = " << t);
    const ReplayTables r = at(requested, t);
    REQUIRE(r.beam.has_running);
    CHECK(r.beam.running.job.id == 2);
    CHECK(r.beam.running.job.state == JobStateCode::RUNNING);
    CHECK(r.beam.running.job.release_mode == static_cast<std::uint8_t>(sim::plugin::ReleaseMode::PERIODIC));
    CHECK(r.beam.running.job.release_us == ms(190));
    CHECK(r.beam.running.job.deadline_us == ms(205));
    const ReplayTables u = at(updated, t);
    REQUIRE(u.beam.has_running);
    CHECK(u.beam.running.job.id == 2);
    CHECK(u.beam.running.job.release_us == ms(192));
    CHECK(u.beam.running.job.deadline_us == ms(207));
  }
}

TEST_CASE("The look that runs at a stop has the time of its own dwells", "[gui_replay][13.2.9]") {
  // Two dwells and a beam switch of 0.1 ms from 0.2 s; the run stops 0.5 ms later, so that looks.csv has no row of the
  // look. LOOK_START is an L3 event; in a recording of looks.csv 1.0 it has no dwell length, and the length of the
  // configuration, 1 ms, holds.
  struct Recording {
    std::string_view name, level;
    std::optional<double> dwell_us;
    Time exec_us;
  };
  for (const Recording& saved : {Recording{"stopped_length", "L3", 2000.0, 4'100},
                               Recording{"stopped_1_0", "L3", std::nullopt, 2'100},
                               Recording{"stopped_l2", "L2", std::nullopt, 0}}) {
    INFO(saved.name);
    const bool old = saved.level == "L3" && !saved.dwell_us;
    const fs::path d = fresh_dir(saved.name);
    {
      FolderWriter w(d);
      write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));
      write_event(w, EventRow(Event::TRACK_INIT, ms(50)).track(1).reason("CUE"));
      if (saved.level == "L3") {
        EventRow request(Event::JOB_REQUEST, ms(180));
        request.job(2).track(1).reason("PERIODIC").tag("TRACK").i1(ms(190)).i2(ms(205));
        EventRow look(Event::LOOK_START, ms(200));
        look.job(2).track(1).tag("TRACK").i1(2).i2(ms(200.1));
        if (saved.dwell_us) {
          request.f1(*saved.dwell_us);
          look.f1(*saved.dwell_us);
        }
        write_event(w, request);
        write_event(w, look);
      }
      if (old) w.raw(fid::kLooks, looks_header_1_0());
      else w.touch(fid::kLooks);
      for (const sim::core::FileId f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks, fid::kEvalEvents,
                                        fid::kTruth}) {
        w.touch(f);
      }
      FinishSpec spec;
      spec.level = std::string(saved.level);
      spec.status = "ABORT_USER";
      spec.config_toml = minimal_config(ms(1000));
      const std::string no_switch = "beam_switch_us = 0";
      spec.config_toml.replace(spec.config_toml.find(no_switch), no_switch.size(), "beam_switch_us = 100");
      spec.scenario_toml = minimal_scenario();
      w.finish(spec);
    }
    stop_run(d, ms(200.5));
    if (old) name_looks_1_0(d);
    const auto schema = embedded_manifest_schema();
    REQUIRE(schema);
    RunFolder rf;
    REQUIRE(check_run_folder(d, *schema, rf).ok());
    ReplayIndex ix;
    REQUIRE(ix.build(std::move(rf)));
    CHECK(ix.t_end() == ms(200.5));
    for (const Time t : {ms(200), ms(200.5)}) {
      INFO("t = " << t);
      const ReplayTables r = at(ix, t);
      REQUIRE(r.beam.has_running == (saved.exec_us > 0));
      if (!r.beam.has_running) continue;
      CHECK(r.beam.running.job.exec_us == saved.exec_us);
      CHECK(r.beam.running.job.end_us == 200'000 + saved.exec_us);
      CHECK(r.beam.busy_until_us == 200'000 + saved.exec_us);
      CHECK(r.beam.running.first_dwell_us == 200'100);
    }
  }
}

TEST_CASE("13.2.15 a stopped run with a header-only tracks.csv: the ended track's last posterior from the logs",
          "[gui_replay][13.2.15]") {
  // The run records an own look with posterior columns, a later update and the track's TRACK_DELETE, then stops
  // before the run-end stage writes tracks.csv rows (CH12 12.1.2).
  const fs::path d = fresh_dir("stopped_update");
  {
    FolderWriter w(d);
    write_look(w, {.job = 1, .kind = "CONFIRM", .track = 1, .t_req = ms(50), .release = ms(50), .deadline = ms(150),
                   .start = ms(100), .end = ms(101), .t_term = ms(101), .look_no = 2, .posterior = true, .x0 = 1.0,
                   .t_post = ms(100.5)});
    write_event(w, EventRow(Event::RUN_START, 0).tag("SCN-BLAIR-T1"));
    write_event(w, EventRow(Event::TRACK_INIT, ms(50)).track(1).reason("CUE"));
    write_event(w, EventRow(Event::TRACK_DELETE, ms(180)).track(1).reason("COUNT_K").i1(2));
    SchemaRow u(fid::kUpdates);
    u.set("run", std::int64_t{7}).set("t_us", ms(150)).set("track_id", std::int64_t{1}).set("job_id", std::uint64_t{1});
    u.set("opportunistic", true).set("t_post_us", ms(149)).set("x_e_m", 40.0).set("x_n_m", 41.0).set("x_u_m", 42.0);
    w.row(fid::kUpdates, u.cells());
    for (const sim::core::FileId f : {fid::kSummary, fid::kQuant, fid::kTargets, fid::kTracks, fid::kEvalEvents,
                                      fid::kTruth}) {
      w.touch(f);
    }
    FinishSpec spec;
    spec.status = "ABORT_USER";
    spec.config_toml = minimal_config(ms(1000));
    spec.scenario_toml = minimal_scenario();
    w.finish(spec);
  }
  edit_manifest(d, [](sim::serial::Value& m) {
    sim::serial::Value stop = sim::serial::Value::object();
    stop.set("t_us", sim::serial::Value::string(std::to_string(ms(250))));
    stop.set("code", sim::serial::Value::null());
    stop.set("rule", sim::serial::Value::string("STOP_USER"));
    stop.set("message", sim::serial::Value::string("stopped"));
    m.find("run")->set("stop", std::move(stop));
  });
  std::optional<sim::serial::JsonSchema> schema = embedded_manifest_schema();
  REQUIRE(schema.has_value());
  RunFolder rf;
  const OpenError e = check_run_folder(d, *schema, rf);
  INFO(to_token(e.reason) << " " << e.file << " " << e.detail);
  REQUIRE(e.ok());
  ReplayIndex ix;
  REQUIRE(ix.build(std::move(rf)));
  CHECK(ix.run_static().t_end_us == ms(1000));
  CHECK(ix.t_end() == ms(250));  // the scrubber ends at the recorded stop
  CHECK(ix.track_finals().empty());
  const ReplayTables t = at(ix, ms(200));
  REQUIRE(t.ended.size() == 1);
  CHECK(t.ended[0].id == 1);
  CHECK(t.ended[0].p_last == std::array<double, 3>{40.0, 41.0, 42.0});   // the update after the own look
  CHECK(at(ix, ms(140)).ended.empty());
}

TEST_CASE("replay time index: next record time, event jumps, track and target starts", "[gui_replay]") {
  const ReplayIndex& ix = index_of("rules_l3", true);
  CHECK(ix.t_end() == kEnd);
  CHECK(ix.next_record_time(ms(1100)) == ms(1101));
  CHECK(ix.next_record_time(kEnd) == kEnd);
  CHECK(ix.next_event_time(ms(3000)) == ms(3500));
  CHECK(ix.prev_event_time(ms(3500)) == ms(3000));
  CHECK_FALSE(ix.prev_event_time(0).has_value());
  CHECK(ix.event_row_time(2) == ms(1000));
  CHECK(ix.track_start(2) == ms(2000));
  CHECK(ix.target_spawn(2) == ms(1500));
  CHECK_FALSE(ix.track_start(9).has_value());
  const RunStatic& rs = ix.run_static();
  CHECK(rs.t_end_us == kEnd);
  CHECK(rs.scenario_id == "SCN-BLAIR-T1");
  CHECK(rs.master_seed == 20261023);
  CHECK(rs.run_index == 7);
  CHECK(rs.run_rel_path == "SCN-BLAIR-T1/s20261023-r00007");
  CHECK(rs.log_level == "L3");
  REQUIRE(rs.classes.size() == 1);
  CHECK(rs.classes[0].k_decl == 2);
}
