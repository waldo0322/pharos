// SPDX-License-Identifier: MIT
// tests/unit/eval/test_evaluator_paths.cpp: the evaluator's call routing through eval::IEvaluator on hand-made event
// sequences, one path of evaluator.cpp per case: the orders inside one us (CH03 event classes, CH11 11.0.3, 11.3,
// 11.5.1), the pending pre-pointing queue with t_sw > 0, GRACE, binding and primary track, primary-track metrics,
// swap counting, POST-UPDATE, the maneuver hold, the domain rule of CH11 11.4, the interface contracts of the record
// bus (updates.csv key, QUANT value in y, every look with a track at check_before_pointing), the look-level metrics
// 88 and 89 of CH11 11.10.10.
// Expected values are derived from CH11 by hand.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <pharos/geo.hpp>

#include "core/errors.hpp"
#include "core/geo/errors.hpp"
#include "core/records/row_builder.hpp"
#include "eval/evaluator.hpp"
#include "eval_fakes.hpp"

using namespace sim;
using namespace sim::eval;
namespace rec = sim::core::records;
using TR = core::TerminationReason;
using Catch::Matchers::WithinRel;

namespace {

constexpr Time kGrid = 50'000;
// Event classes of CH03 3.2.2 that order the calls of one us; DISPATCH follows every queue event of the us.
enum Cls { TRUTH = 1, LOOK_END = 2, TICK = 3, CUE = 5, TM = 6, DISPATCH = 7, SCN_END = 9 };

struct Ev {
  Time t;
  int cls;
  int seq;
  std::function<void(IEvaluator&)> fn;
};

struct Scenario {
  EvaluatorConfig cfg;
  evt::FakeTargets tg;
  evt::FakePredict pr;
  evt::RecordingBus bus;
  std::vector<Ev> evs;
  int seq = 0;
  void at(Time t, int cls, std::function<void(IEvaluator&)> fn) { evs.push_back(Ev{t, cls, seq++, std::move(fn)}); }
};

struct Result {
  std::vector<TargetResult> targets;
  SummaryOut summary;
  std::vector<evt::StoredRow> events;   // eval_events.csv rows
  std::optional<core::RunError> abort;
};

// Grid ticks up to and including T_end and SCENARIO_END are added; the calls run in (t, class, insertion) order.
Result run(Scenario& s) {
  for (Time t = 0; t <= s.cfg.t_end_us; t += kGrid) s.at(t, TICK, [t](IEvaluator& e) { e.on_eval_tick(t); });
  const Time t_end = s.cfg.t_end_us;
  s.at(t_end, SCN_END, [t_end](IEvaluator& e) { e.on_scenario_end(t_end); });
  std::stable_sort(s.evs.begin(), s.evs.end(), [](const Ev& a, const Ev& b) {
    if (a.t != b.t) return a.t < b.t;
    if (a.cls != b.cls) return a.cls < b.cls;
    return a.seq < b.seq;
  });
  Result out;
  Evaluator ev(s.cfg, s.tg, s.pr, s.bus);
  try {
    for (const Ev& e : s.evs) e.fn(ev);
    (void)ev.finish();
    ev.emit_quant();
  } catch (const core::RunAbort& x) {
    out.abort = x.error();
  }
  out.targets = ev.target_results();
  out.summary = ev.summary();
  if (const auto it = s.bus.rows.find(core::file_id::kEvalEvents); it != s.bus.rows.end()) out.events = it->second;
  return out;
}

EvaluatorConfig base_config(Time t_end, std::size_t n_targets) {
  EvaluatorConfig c{};
  c.t_end_us = t_end;
  c.t_cm_us = confirm_min_time_us(3, 0, 1, 100000, 1000, 0);   // 201 000 us
  c.geo = evt::test_geo();
  for (std::size_t i = 0; i < n_targets; ++i)
    c.targets.push_back(EvalTargetInfo{static_cast<world::TargetId>(i), "AIRCRAFT_A", 1.0});
  return c;
}

core::TrackRecordView trec(core::TrackRecordKind kind, TrackId c, Time t) {
  core::TrackRecordView r{};
  r.kind = kind;
  r.track_id = c;
  r.t_us = t;
  r.proc_us = t;
  return r;
}

core::JobRecordView done_job(JobId id, plugin::JobKind kind, TrackId c, Time release, Time start, int k, Time deadline) {
  core::JobRecordView j{};
  j.job_id = id;
  j.kind = kind;
  j.track_id = c;
  j.request_us = release > 1000 ? release - 1000 : 0;
  j.release_req_us = release;
  j.release_us = release;
  j.deadline_req_us = deadline;
  j.deadline_us = deadline;
  j.start_us = start;
  j.end_us = start + k * Time{1000};
  j.k = static_cast<std::int8_t>(k);
  j.dwell_us = 1000;
  j.state = plugin::JobState::DONE;
  j.t_state_us = j.end_us;
  j.mode = plugin::ReleaseMode::PERIODIC;
  return j;
}

core::JobRecordView done_job(JobId id, plugin::JobKind kind, TrackId c, Time start, int k) {
  return done_job(id, kind, c, start, start, k, start + 1'000'000);
}

PredictResult as_pred(const Vec<6>& x) {
  PredictResult p{};
  p.status = PlanStatus::OK;
  p.x_pred = x;
  return p;
}

const Vec<3> kP0 = evt::be2enu(80000.0, 0.0, 15.0);      // inside coverage (TV-EVL-003 start point)
const Vec<3> kP1 = evt::be2enu(90000.0, 0.0, 15.0);
const Vec<3> kLostR = evt::be2enu(83000.0, 0.0, 15.0);   // range error 3000 m: lost on R, not visible
const Vec<3> kHalf = evt::be2enu(81000.0, 0.0, 15.0);    // range error 1000 m: not lost, not visible (> 775 m)

Vec<6> st6(const Vec<3>& p) { return Vec<6>{{p.v[0], p.v[1], p.v[2], 0.0, 0.0, 0.0}}; }

bool same_bits(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }

// Target i stationary at p, cued at 0 (cue_id = i), CUE track c initiated at 0.
void cue_and_init(Scenario& s, world::TargetId i, TrackId c) {
  s.at(0, CUE, [i, c](IEvaluator& e) {
    core::Cue cue{};
    cue.cue_id = i;
    e.on_cue(world::CueEvent{i, 0, cue});
    core::TrackRecordView init = trec(core::TrackRecordKind::TRACK_INIT, c, 0);
    init.cause = rec::InitCause::CUE;
    init.source_id = i;
    e.on_track_record(init);
  });
}

// One stationary target 0 at kP0 alive on [0, t_stop), CUE track 1 confirmed at t_conf (LOOK_END class).
void one_target(Scenario& s, Time t_end, Time t_stop, Time t_conf) {
  s.cfg = base_config(t_end, 1);
  s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, t_stop}, [](Time) { return kP0; }});
  s.at(0, TRUTH, [](IEvaluator& e) { e.on_truth_spawn(0, 0); });
  cue_and_init(s, 0, 1);
  s.at(t_conf, LOOK_END, [t_conf](IEvaluator& e) {
    e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, t_conf));
  });
}

void dispatch(Scenario& s, TrackId c, Time t0, const Vec<3>& est, const DwellAim& aim) {
  s.at(t0, DISPATCH, [c, t0, est, aim](IEvaluator& e) { e.check_before_pointing(c, t0, as_pred(st6(est)), aim); });
}

DwellAim aim_at(const Vec<3>& p) {
  const geo::Rbe a = geo::enu_to_rbe(evt::test_geo().site, p);
  return DwellAim{a.range_m, a.b_rad, a.e_rad};
}

core::TrackRecordView update(TrackId c, JobId job, Time proc, Time t_post, const Vec<6>& x_upd,
                             std::span<const DetectionId> dets = {}) {
  core::TrackRecordView u = trec(core::TrackRecordKind::TRACK_UPDATE, c, proc);
  u.job_id = job;
  u.t_post_us = t_post;
  u.x_pre_pos = Vec<3>{{x_upd.v[0], x_upd.v[1], x_upd.v[2]}};
  u.x_upd = x_upd;
  for (int i = 0; i < 6; ++i) u.p_upd.m[i][i] = 4.0;
  u.det_ids = dets;
  u.d2 = 3.0;
  u.m_dim = 3;
  return u;
}

std::int64_t time_of(const Result& r, const char* kind, std::size_t col) {
  for (const evt::StoredRow& row : r.events)
    if (evt::str(row[3]) == kind) return evt::i64(row[col]);
  return -999;
}

const rec::EvalMetricRec& row_of(const SummaryOut& s, std::uint32_t e) {
  for (const rec::EvalMetricRec& m : s.rows)
    if (m.e == e) return m;
  FAIL("metric row " << e);
  return s.rows.front();
}

std::optional<double> value_of(const SummaryOut& s, std::uint32_t e) {
  for (std::size_t k = 0; k < s.rows.size(); ++k)
    if (s.rows[k].e == e) return s.value[k];
  return std::nullopt;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Orders inside one us.

TEST_CASE("one us: a deletion in LOOK_END (class 2) is judged before the grid tick (class 3)", "[EVL][evaluator]") {
  // 11.5.1: the first event that closes the target wins; the TERM instant of the deletion is an F1 instant.
  Scenario s;
  one_target(s, 2'000'000, 10'000'000, 302'000);
  s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 1'000'000 ? kLostR : kP0)); };
  s.at(1'000'000, LOOK_END, [](IEvaluator& e) { e.check_at_termination(1, 1'000'000, TR::EXISTENCE); });
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  REQUIRE(r.targets.size() == 1);
  const TargetResult& t = r.targets[0];
  CHECK(t.state == rec::EvalState::FAILED);
  CHECK(t.cause == rec::Cause::F1);
  CHECK(t.sub == rec::Sub::TERM);
  CHECK(t.t_evt_us == 1'000'000);
  CHECK(t.t_del_us == 1'000'000);
  CHECK(t.lambda_del_us == 0);
  CHECK(t.acc.n_grid == 13);   // G n [t_a, t_evt) = 350 000 ... 950 000
}

TEST_CASE("one us: the grid tick (class 3) is judged before a TM_TICK deletion (class 6)", "[EVL][evaluator]") {
  Scenario s;
  one_target(s, 2'000'000, 10'000'000, 302'000);
  s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 1'000'000 ? kLostR : kP0)); };
  s.at(1'000'000, TM, [](IEvaluator& e) { e.check_at_termination(1, 1'000'000, TR::NO_UPDATE); });
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const TargetResult& t = r.targets[0];
  CHECK(t.cause == rec::Cause::F1);
  CHECK(t.sub == rec::Sub::GRID);
  CHECK(t.t_evt_us == 1'000'000);
  CHECK(t.t_del_us == 1'000'000);
  CHECK(t.del_reason == rec::TrackEndReason::NO_UPDATE);
  CHECK(t.lambda_del_us == 0);
}

TEST_CASE("a deletion that is not F1: F2A when visible, F2B and Lambda^vis when not (EQ-11-014, EQ-11-016)",
          "[EVL][evaluator]") {
  for (const bool visible : {true, false}) {
    CAPTURE(visible);
    Scenario s;
    one_target(s, 2'000'000, 10'000'000, 302'000);
    s.pr.x = [visible](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 990'000 && !visible ? kHalf : kP0)); };
    s.at(1'020'000, LOOK_END, [](IEvaluator& e) { e.check_at_termination(1, 1'020'000, TR::COUNT_K); });
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    const TargetResult& t = r.targets[0];
    CHECK(t.state == rec::EvalState::FAILED);
    CHECK(t.cause == (visible ? rec::Cause::F2A : rec::Cause::F2B));
    CHECK(t.sub == rec::Sub::COUNT_K);
    CHECK(t.t_evt_us == 1'020'000);
    CHECK(t.t_f1_us == -1);
    CHECK(t.waste_time_us == 0);
    CHECK(t.lambda_vis_us == (visible ? -1 : 20'000));   // V false from the grid instant 1 000 000 on
  }
}

TEST_CASE("a confirmation in LOOK_END at a grid us enters the grid judgement of that us (11.0.3)", "[EVL][evaluator]") {
  Scenario s;
  one_target(s, 2'000'000, 10'000'000, 300'000);
  s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kLostR)); };
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const TargetResult& t = r.targets[0];
  CHECK(t.cause == rec::Cause::F1);
  CHECK(t.sub == rec::Sub::GRID);
  CHECK(t.t_evt_us == 300'000);
  CHECK(t.t_conf_us == 300'000);
  CHECK(t.acc.n_grid == 0);
  CHECK(t.tc == 0.0);
}

TEST_CASE("a PREUPDATE applied in a later LOOK_END closes the target at t_u; later grid samples are dropped",
          "[EVL][evaluator]") {
  // 11.3: the PREUPDATE instant t_u = 990 000 is processed at the LOOK_END 1 020 000, after the grid tick 1 000 000.
  Scenario s;
  one_target(s, 2'000'000, 10'000'000, 302'000);
  s.cfg.misassoc_count = 1;
  s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
  static const DetectionId dets[1] = {5};
  s.at(1'020'000, LOOK_END, [](IEvaluator& e) {
    world::TruthSidecar sc;
    sc.det.push_back(world::TruthDet{5, world::kNoTarget, false, true, 0});   // a false alarm: external source
    e.on_sidecar(sc);
    core::TrackRecordView u = update(1, 77, 1'020'000, 990'000, st6(kP0), dets);
    u.opportunistic = true;
    u.x_pre_pos = kLostR;
    for (int i = 0; i < 6; ++i) u.p_upd.m[i][i] = 100.0;
    e.on_track_record(u);
  });
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const TargetResult& t = r.targets[0];
  CHECK(t.cause == rec::Cause::F1);
  CHECK(t.sub == rec::Sub::PREUPDATE);   // judged before the MISASSOC count of the same update
  CHECK(t.t_evt_us == 990'000);
  CHECK(t.t_mis_us == -1);
  CHECK(time_of(r, "EVAL_FAIL", 1) == 1'020'000);   // t_us: the processing time
  CHECK(time_of(r, "EVAL_FAIL", 2) == 990'000);     // t_evt_us
  CHECK(t.acc.n_grid == 13);                        // 350 000 ... 950 000
  CHECK(t.acc.n_acc == 0);                          // the posterior time 990 000 is not < t_evt
}

// ---------------------------------------------------------------------------------------------------------------------
// The pending pre-pointing queue (t_sw > 0) and the look-start instants of EQ-11-016.

TEST_CASE("t_sw > 0: a pre-pointing judgement and the grid judgement of one us; a late one is applied first",
          "[EVL][evaluator]") {
  SECTION("t_s on the grid: the grid judgement closes first (sub GRID)") {
    Scenario s;
    one_target(s, 2'000'000, 10'000'000, 302'000);
    s.cfg.t_sw_us = 10'000;
    s.cfg.t_cm_us = confirm_min_time_us(3, 0, 1, 100000, 1000, 10'000);
    s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 1'000'000 ? kLostR : kP0)); };
    dispatch(s, 1, 990'000, kLostR, DwellAim{83000.0, 0.0, evt::deg(15.0)});
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    const TargetResult& t = r.targets[0];
    CHECK(t.cause == rec::Cause::F1);
    CHECK(t.sub == rec::Sub::GRID);
    CHECK(t.t_evt_us == 1'000'000);
  }
  SECTION("t_s between grid instants: applied before the next grid judgement, t_evt = t_s, t_us = that grid us") {
    Scenario s;
    one_target(s, 2'000'000, 10'000'000, 302'000);
    s.cfg.t_sw_us = 10'000;
    s.cfg.t_cm_us = confirm_min_time_us(3, 0, 1, 100000, 1000, 10'000);
    s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 970'000 ? kLostR : kP0)); };
    dispatch(s, 1, 960'000, kLostR, DwellAim{83000.0, 0.0, evt::deg(15.0)});
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    const TargetResult& t = r.targets[0];
    CHECK(t.cause == rec::Cause::F1);
    CHECK(t.sub == rec::Sub::PREPOINT);
    CHECK(t.t_evt_us == 970'000);
    CHECK(time_of(r, "EVAL_FAIL", 1) == 1'000'000);
    CHECK(t.acc.n_pt == 0);   // the pointing sample at t_s = t_evt is outside [t_in, t_evt)
  }
}

TEST_CASE("EQ-11-016 t_vis with t_sw > 0: V at a look start t_s enters T^V in time order with the grid instants",
          "[EVL][evaluator]") {
  // t_sw = 10 000. A look is dispatched at 995 000 (t_s = 1 005 000); the grid instant 1 000 000 lies between. V is
  // true up to 1 000 000 and false after it. The track is deleted at 1 220 000. T^V = {..., 1 000 000 (V),
  // 1 005 000 (not V), 1 050 000, ..., 1 200 000, 1 220 000 (not V)}: t_vis = 1 005 000, Lambda^vis = 215 000.
  for (const bool prepoint_off : {false, true}) {
    CAPTURE(prepoint_off);
    Scenario s;
    one_target(s, 2'000'000, 10'000'000, 302'000);
    s.cfg.t_sw_us = 10'000;
    s.cfg.t_cm_us = confirm_min_time_us(3, 0, 1, 100000, 1000, 10'000);
    s.cfg.prepoint_off = prepoint_off;   // V of the look start is kept without the PREPOINT instant
    s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t > 1'000'000 ? kHalf : kP0)); };
    dispatch(s, 1, 995'000, kHalf, DwellAim{81000.0, 0.0, evt::deg(15.0)});
    s.at(1'220'000, LOOK_END, [](IEvaluator& e) { e.check_at_termination(1, 1'220'000, TR::EXISTENCE); });
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    const TargetResult& t = r.targets[0];
    CHECK(t.cause == rec::Cause::F2B);
    CHECK(t.t_evt_us == 1'220'000);
    CHECK(t.lambda_vis_us == 215'000);
  }
}

TEST_CASE("t_sw > 0: a look start at T_end is not a judgement instant; END decides (EQ-11-006)", "[EVL][evaluator]") {
  Scenario s;
  one_target(s, 2'000'000, 10'000'000, 302'000);
  s.cfg.t_sw_us = 10'000;
  s.cfg.t_cm_us = confirm_min_time_us(3, 0, 1, 100000, 1000, 10'000);
  s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 1'995'000 ? kLostR : kP0)); };
  dispatch(s, 1, 1'990'000, kLostR, DwellAim{83000.0, 0.0, evt::deg(15.0)});   // t_s = T_end
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const TargetResult& t = r.targets[0];
  CHECK(t.cause == rec::Cause::F1);
  CHECK(t.sub == rec::Sub::END);
  CHECK(t.t_evt_us == 2'000'000);
}

// ---------------------------------------------------------------------------------------------------------------------
// Exposure ends, GRACE, binding and the run totals.

TEST_CASE("TRUTH_END (class 1) at a grid us closes the exposure before the tick; END at T_end", "[EVL][evaluator]") {
  SECTION("declared end at 1 000 000") {
    Scenario s;
    one_target(s, 2'000'000, 1'000'000, 302'000);
    s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 1'000'000 ? kLostR : kP0)); };
    s.at(1'000'000, TRUTH, [](IEvaluator& e) { e.on_truth_end(0, 1'000'000, world::TruthEndReason::DECLARED_END); });
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    const TargetResult& t = r.targets[0];
    CHECK(t.state == rec::EvalState::CENSORED);
    CHECK(t.sub == rec::Sub::TRUTH_END);
    CHECK(t.out_reason == rec::OutReason::TRUTH_END);
    CHECK(t.t_evt_us == 1'000'000);
    CHECK(t.t_out_g_us == 1'000'000);
    CHECK(t.n_grid_cov == 20);
    CHECK(same_bits(t.tc, 698'000.0 / 1'000'000.0));
    CHECK(t.t_end_us == 1'000'000);
    CHECK(t.acc.n_grid == 13);
  }
  SECTION("lost only at T_end: F1 with sub END at T_end (the T_end grid tick does nothing)") {
    Scenario s;
    one_target(s, 2'000'000, 2'000'000, 302'000);
    s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 2'000'000 ? kLostR : kP0)); };
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    const TargetResult& t = r.targets[0];
    CHECK(t.state == rec::EvalState::FAILED);
    CHECK(t.cause == rec::Cause::F1);
    CHECK(t.sub == rec::Sub::END);
    CHECK(t.t_evt_us == 2'000'000);
    CHECK(t.out_reason == rec::OutReason::SCENARIO_END);
    CHECK(t.t_del_us == -1);
    CHECK(t.lambda_del_us == -1);
    CHECK(t.n_grid_cov == 40);
    CHECK(t.acc.n_grid == 33);   // 350 000 ... 1 950 000
  }
}

TEST_CASE("GRACE through the evaluator: t_out^G = t_term + h_C and one grid instant later", "[EVL][evaluator]") {
  for (const Time t_exit : {Time{900'000}, Time{950'000}}) {
    CAPTURE(t_exit);
    Scenario s;
    s.cfg = base_config(2'000'000, 1);
    s.cfg.covexit_rule = CovexitRule::GRACE;
    s.cfg.covexit_grace_us = 200'000;
    const Vec<3> out_p = evt::be2enu(80000.0, 75.0, 15.0);
    s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000},
                                     [t_exit, out_p](Time t) { return t >= t_exit ? out_p : kP0; }});
    s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
    cue_and_init(s, 0, 1);
    s.at(302'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000)); });
    s.at(700'000, TM, [](IEvaluator& e) { e.check_at_termination(1, 700'000, TR::COVERAGE_EXIT); });
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    const TargetResult& t = r.targets[0];
    CHECK(t.t_out_g_us == t_exit);
    CHECK(t.t_evt_us == 700'000);
    if (t_exit == 900'000) {   // remaining exposure = h_C: COVEXIT_PRED, decided by END_OF_EXPOSURE at 900 000
      CHECK(t.state == rec::EvalState::CENSORED);
      CHECK(t.sub == rec::Sub::COVEXIT_PRED);
      CHECK(t.covexit_residual_us == 200'000);
      CHECK(time_of(r, "EVAL_CENSOR", 1) == 900'000);
    } else {                   // decided at the first grid instant >= t_term + h_C = 900 000: F2A (V true)
      CHECK(t.state == rec::EvalState::FAILED);
      CHECK(t.cause == rec::Cause::F2A);
      CHECK(t.sub == rec::Sub::COVERAGE_EXIT);
      CHECK(t.covexit_residual_us == -1);
      CHECK(time_of(r, "EVAL_FAIL", 1) == 900'000);
    }
    CHECK(t.acc.n_grid == 7);   // 350 000 ... 650 000: no grid sample at or after t_term (HELD)
  }
}

TEST_CASE("binding, primary track, redundant and false tracks, TC, TC^any and cost (EQ-11-003, EQ-11-034)",
          "[EVL][evaluator]") {
  // Tracks 1 and 2 carry the cue id of target 0 and track 3 a cue id without a cue. The v1 tracker makes one track per
  // cue, so metric 59 stays zero in a run (EQ-11-003). Metric 60 also counts tracks confirmed after target
  // scoring ends. This input exercises the primary rule, the experimental counts and TC^any.
  Scenario s;
  s.cfg = base_config(2'000'000, 1);
  s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return kP0; }});
  s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
  s.at(60'000, CUE, [](IEvaluator& e) {
    core::Cue cue{};
    cue.cue_id = 0;
    e.on_cue(world::CueEvent{0, 60'000, cue});
    for (TrackId c = 1; c <= 3; ++c) {
      core::TrackRecordView init = trec(core::TrackRecordKind::TRACK_INIT, c, 60'000);
      init.cause = rec::InitCause::CUE;
      init.source_id = c == 3 ? 9 : 0;
      e.on_track_record(init);
    }
  });
  // The later track 2 is confirmed first: it is the primary.
  s.at(300'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 2, 300'000)); });
  s.at(400'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 400'000)); });
  s.at(450'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 3, 450'000)); });
  s.at(1'000'000, TM, [](IEvaluator& e) { e.check_at_termination(2, 1'000'000, TR::EXISTENCE); });
  s.at(1'200'000, TM, [](IEvaluator& e) { e.check_at_termination(1, 1'200'000, TR::EXISTENCE); });
  // Executed looks: INIT of track 1 (k 1), TRACK of track 2 (k 2), TRACK of track 1 (k 1), one of the false track 3
  // and one SEARCH look; J_i = the first three.
  s.at(101'000, LOOK_END, [](IEvaluator& e) { e.on_job_record(done_job(1, plugin::JobKind::INIT, 1, 100'000, 1)); });
  s.at(502'000, LOOK_END, [](IEvaluator& e) { e.on_job_record(done_job(2, plugin::JobKind::TRACK, 2, 500'000, 2)); });
  s.at(801'000, LOOK_END, [](IEvaluator& e) { e.on_job_record(done_job(3, plugin::JobKind::TRACK, 1, 800'000, 1)); });
  s.at(851'000, LOOK_END, [](IEvaluator& e) { e.on_job_record(done_job(4, plugin::JobKind::TRACK, 3, 850'000, 1)); });
  s.at(905'000, LOOK_END, [](IEvaluator& e) { e.on_job_record(done_job(5, plugin::JobKind::SEARCH, 0, 900'000, 5)); });
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const TargetResult& t = r.targets[0];
  CHECK(t.primary_track_id == 2);
  CHECK(t.t_conf_us == 300'000);
  CHECK(t.t_in_us == 0);
  CHECK(t.t_ref_us == 60'000);   // t_ref = t_cue (EQ-11-002)
  CHECK(t.state == rec::EvalState::FAILED);
  CHECK(t.cause == rec::Cause::F2A);
  CHECK(t.t_evt_us == 1'000'000);
  CHECK(t.t_out_g_us == 2'000'000);
  CHECK(same_bits(t.tc, 700'000.0 / 2'000'000.0));
  CHECK(same_bits(t.tc_any, 900'000.0 / 2'000'000.0));   // [300 000, 1 000 000) u [400 000, 1 200 000)
  CHECK(t.n_looks == 3);
  const double e_d = 1.0e6 * 93.6e-6;
  CHECK(same_bits(t.energy_j, ((0.0 + 1.0 * e_d) + 2.0 * e_d) + 1.0 * e_d));
  CHECK(same_bits(t.radar_time_s, 4000.0 / 1e6));
  CHECK(same_bits(t.cost.e_bar_jps, t.energy_j / 2.0));
  CHECK(same_bits(t.cost.t_bar, t.radar_time_s / 2.0));
  CHECK(same_bits(t.cost.t_samp_s, 2.0 / 3.0));
  CHECK(row_of(r.summary, 59).y == 1.0);   // false tracks
  CHECK(row_of(r.summary, 60).y == 1.0);   // redundant tracks
  CHECK(row_of(r.summary, 45).a == 240'000.0);   // acquisition delay t_conf - t_ref
  CHECK(row_of(r.summary, 45).b == 1.0);
  CHECK(row_of(r.summary, 4).a == 1.0);
}

TEST_CASE("update samples: one per updated look, LOOK_END > t_conf, sums in time order (EQ-11-019, EQ-11-021)",
          "[EVL][evaluator]") {
  Scenario s;
  one_target(s, 2'000'000, 10'000'000, 302'000);
  s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
  s.pr.a = [](TrackId, Time) { return std::optional<Vec<3>>(Vec<3>{{0.5, -0.25, 0.125}}); };
  struct Upd { Time proc, t_post; Vec<3> dp, dv; double d2; };
  static const std::vector<Upd> upds = {
      {302'000, 301'500, {{9.0, 9.0, 9.0}}, {{9.0, 9.0, 9.0}}, 9.0},     // the confirming LOOK_END: not > t_conf
      {502'000, 500'300, {{1.1, 2.2, 3.3}}, {{0.1, 0.2, 0.3}}, 1.5},     // first record of the look 502 000
      {502'000, 501'300, {{0.7, -1.3, 2.9}}, {{0.3, 0.1, -0.2}}, 4.5},   // last record of the look: the sample
      {802'000, 801'100, {{-3.1, 0.4, 1.7}}, {{1.0, -2.0, 0.5}}, 6.0}};
  for (const Upd& u : upds) {
    s.at(u.proc, LOOK_END, [u](IEvaluator& e) {
      core::TrackRecordView r = update(1, 10, u.proc, u.t_post,
                                       Vec<6>{{kP0.v[0] + u.dp.v[0], kP0.v[1] + u.dp.v[1], kP0.v[2] + u.dp.v[2],
                                               u.dv.v[0], u.dv.v[1], u.dv.v[2]}});
      r.x_pre_pos = kP0;
      r.d2 = u.d2;
      e.on_track_record(r);
    });
  }
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const TargetResult& t = r.targets[0];
  const auto err = [](const Upd& u) {
    return Vec<3>{{(kP0.v[0] + u.dp.v[0]) - kP0.v[0], (kP0.v[1] + u.dp.v[1]) - kP0.v[1], (kP0.v[2] + u.dp.v[2]) - kP0.v[2]}};
  };
  const auto sq = [](const Vec<3>& v) { return (v.v[0] * v.v[0] + v.v[1] * v.v[1]) + v.v[2] * v.v[2]; };
  const Vec<3> ep2 = err(upds[2]), ep3 = err(upds[3]);
  CHECK(t.acc.n_acc == 2);
  CHECK(same_bits(t.acc.sse_pos, (0.0 + sq(ep2)) + sq(ep3)));
  CHECK(same_bits(t.acc.sse_vel, (0.0 + sq(upds[2].dv)) + sq(upds[3].dv)));
  const Vec<3> ea{{0.5, -0.25, 0.125}};   // truth acceleration 0
  CHECK(same_bits(t.acc.sse_acc, (0.0 + sq(ea)) + sq(ea)));
  CHECK(t.acc.n_nis == 3);                // every update of the looks in S
  CHECK(same_bits(t.acc.sum_nis, ((0.0 + 1.5 / 3.0) + 4.5 / 3.0) + 6.0 / 3.0));
  CHECK(t.acc.n_nees == 2);
  CHECK(t.acc.n_grid == 33);
  CHECK(t.acc.sse_pos_grid == 0.0);
}

TEST_CASE("primary-track metrics 32 - 35, 71, 72, n_dl_miss, waste with a truth end before the deletion",
          "[EVL][evaluator]") {
  Scenario s;
  s.cfg = base_config(2'000'000, 1);
  s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 1'500'000}, [](Time) { return kP0; }});
  s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 1'020'000 ? kLostR : kP0)); };
  cue_and_init(s, 0, 1);
  s.at(302'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000)); });
  struct J { JobId id; Time rel, start; int k; Time dl; };
  static const std::vector<J> js = {{1, 400'000, 400'000, 1, 500'000},     {2, 600'000, 650'000, 1, 650'500},
                                    {3, 800'000, 900'000, 1, 1'000'000},   {4, 1'000'000, 1'200'000, 1, 1'100'000},
                                    {5, 1'300'000, 1'400'000, 2, 1'350'000}, {6, 1'450'000, 1'600'000, 1, 1'700'000}};
  for (const J& j : js) {
    const Time end = j.start + j.k * Time{1000};
    s.at(end, LOOK_END, [j, end](IEvaluator& e) {
      if (j.id <= 4) e.on_track_record(update(1, j.id, end, end - 500, st6(kP0)));   // posterior 500 us before
      e.on_job_record(done_job(j.id, plugin::JobKind::TRACK, 1, j.rel, j.start, j.k, j.dl));
    });
  }
  s.at(750'001, TM, [](IEvaluator& e) {   // a TRACK job discarded after its deadline 750 000
    core::JobRecordView j = done_job(7, plugin::JobKind::TRACK, 1, 700'000, 0, 1, 750'000);
    j.start_us = plugin::kNoTime;
    j.end_us = plugin::kNoTime;
    j.state = plugin::JobState::DISCARDED;
    j.end_cause = rec::JobEndCause::EXPIRY;
    j.t_state_us = 750'001;
    e.on_job_record(j);
  });
  s.at(1'500'000, TRUTH, [](IEvaluator& e) { e.on_truth_end(0, 1'500'000, world::TruthEndReason::DECLARED_END); });
  s.at(1'700'000, TM, [](IEvaluator& e) { e.check_at_termination(1, 1'700'000, TR::EXISTENCE); });
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const TargetResult& t = r.targets[0];
  CHECK(t.cause == rec::Cause::F1);
  CHECK(t.sub == rec::Sub::GRID);
  CHECK(t.t_evt_us == 1'050'000);
  CHECK(t.t_out_g_us == 1'500'000);
  CHECK(t.out_reason == rec::OutReason::TRUTH_END);
  // EQ-11-016: the track ended at 1 700 000 >= t_end,i = 1 500 000: "not deleted".
  CHECK(t.t_del_us == -1);
  CHECK(t.del_reason == rec::TrackEndReason::NONE);
  CHECK(t.lambda_del_us == -1);
  CHECK(t.lambda_vis_us == -1);
  CHECK(t.waste_time_us == 3'000);   // looks 1 200 000 (k 1) and 1 400 000 (k 2); 1 600 000 is after the truth end
  const double e_d = 1.0e6 * 93.6e-6;
  CHECK(same_bits(t.waste_energy_j, (0.0 + 1.0 * e_d) + 2.0 * e_d));
  CHECK(same_bits(t.tc, 748'000.0 / 1'500'000.0));
  CHECK(t.n_dl_miss == 3);           // jobs 2 (late), 4 (late, released 1 000 000 < t_evt), 7 (discarded past d)
  CHECK(t.acc.n_acc == 3);           // posteriors 400 500, 650 500, 900 500; 1 200 500 is after t_evt
  // EQ-11-030, primary track, pairs whose first start lies in [t_a, t_evt) = [302 000, 1 050 000).
  const SummaryOut& sm = r.summary;
  CHECK(row_of(sm, 32).a == 800'000.0);
  CHECK(row_of(sm, 32).b == 3.0);
  CHECK(value_of(sm, 33) == std::optional<double>(300'000.0));
  CHECK(row_of(sm, 33).y == std::optional<double>(300'000.0));   // a QUANT row carries Q_p in y
  CHECK(row_of(sm, 33).n == 3);
  CHECK(row_of(sm, 34).a == 1.5e10);
  CHECK(row_of(sm, 34).b == 3.0);
  CHECK(row_of(sm, 35).a == 250'000.0);  // {302 000, 400 500, 650 500, 900 500, 1 050 000}
  CHECK(row_of(sm, 35).b == 1.0);
  CHECK(value_of(sm, 71) == std::optional<double>(300'000.0));
  CHECK(value_of(sm, 72) == std::optional<double>(300'000.0));
  // 76 - 79: the same track over its whole life (rt_metrics).
  CHECK(row_of(sm, 76).a == 1'200'000.0);
  CHECK(row_of(sm, 76).b == 5.0);
  CHECK(value_of(sm, 77) == std::optional<double>(300'000.0));
  CHECK(row_of(sm, 78).a == 2.75e10);
  CHECK(row_of(sm, 79).a == 499'500.0);  // {302 000, ..., 1 200 500, 1 700 000}
  CHECK(row_of(sm, 79).b == 1.0);
  CHECK(row_of(sm, 1).a == 1.0);
  CHECK(row_of(sm, 3).a == 1.0);
  CHECK(row_of(sm, 7).a == 0.0);
  CHECK(row_of(sm, 7).b == 1.0);
  CHECK(row_of(sm, 57).b == 0.0);        // Lambda not defined: no deleted F1 target
  CHECK_FALSE(row_of(sm, 57).defined);
  CHECK(row_of(sm, 58).a == 3'000.0);
  CHECK(row_of(sm, 58).b == 2'000'000.0);
  // EQ-11-029 through finish(): J^DL = 6 DONE + the discarded job; misses 2, 4, 5 and 7.
  CHECK(row_of(sm, 27).a == 4.0);
  CHECK(row_of(sm, 27).b == 7.0);
}

TEST_CASE("cost and wasted time of looks with longer dwells (EQ-11-016, EQ-11-034)", "[EVL][evaluator]") {
  // Two looks of two 1 500 us dwells, each after a switch of 200 us: 3 000 us of radar time and 3 200 us of antenna
  // time per look. The energy counts pulses: 93.6 J per dwell whatever its length. The track is lost from 700 000 us
  // on, so that the second look is wasted.
  Scenario s;
  one_target(s, 2'000'000, 10'000'000, 302'000);
  s.cfg.t_sw_us = 200;
  s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 690'000 ? kLostR : kP0)); };
  JobId id = 0;
  for (const Time start : {500'000, 800'000}) {
    ++id;
    s.at(start + 3'200, LOOK_END, [id, start](IEvaluator& e) {
      core::JobRecordView j = done_job(id, plugin::JobKind::TRACK, 1, start, 2);
      j.dwell_us = 1'500;
      j.end_us = start + 3'200;
      j.t_state_us = j.end_us;
      e.on_job_record(j);
    });
  }
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const TargetResult& t = r.targets[0];
  REQUIRE(t.cause == rec::Cause::F1);
  REQUIRE(t.t_evt_us == 700'000);
  CHECK(t.n_looks == 2);
  CHECK(same_bits(t.radar_time_s, 6000.0 / 1e6));
  CHECK_THAT(t.energy_j, WithinRel(4 * 93.6, 1e-12));
  CHECK(t.waste_time_us == 3'200);
  CHECK_THAT(t.waste_energy_j, WithinRel(187.2, 1e-12));
}

TEST_CASE("swap counter and F0 NOT_CONFIRMED through the evaluator (two targets, Algorithm 11.2)", "[EVL][evaluator]") {
  Scenario s;
  s.cfg = base_config(2'000'000, 2);
  s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return kP0; }});
  s.tg.t.push_back(evt::FakeTarget{1, world::Lifetime{0, 10'000'000}, [](Time) { return kP1; }});
  s.pr.x = [](TrackId c, Time t) -> std::optional<Vec<6>> {
    if (c != 1) return std::nullopt;
    return st6(t >= 1'000'000 ? kP1 : kP0);
  };
  cue_and_init(s, 0, 1);
  cue_and_init(s, 1, 2);   // the INIT track 2 of target 1 is never confirmed
  s.at(302'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000)); });
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  REQUIRE(r.targets.size() == 2);
  const TargetResult& a = r.targets[0];
  const TargetResult& b = r.targets[1];
  CHECK(a.cause == rec::Cause::F1);
  CHECK(a.sub == rec::Sub::GRID);
  CHECK(a.t_evt_us == 1'000'000);
  CHECK(a.n_swap == 1);
  // Target 1: no confirmed track until T_end: F0 NOT_CONFIRMED at t_ref + T_cm = 201 000, recorded at T_end.
  CHECK(b.state == rec::EvalState::FAILED);
  CHECK(b.cause == rec::Cause::F0);
  CHECK(b.sub == rec::Sub::NOT_CONFIRMED);
  CHECK(b.t_evt_us == 201'000);
  CHECK(b.tc == 0.0);
  std::vector<std::string> kinds;
  for (const evt::StoredRow& row : r.events) {
    const std::string k = evt::str(row[3]);
    if (k == "EVAL_SWAP") {
      CHECK(evt::i64(row[1]) == 1'000'000);
      CHECK(evt::i64(row[4]) == 0);    // a_c before
      CHECK(evt::i64(row[5]) == 1);    // the track
      CHECK(evt::i64(row[16]) == 1);   // swap_to
    }
    if (k == "EVAL_FAIL" && evt::i64(row[4]) == 1) {
      CHECK(evt::i64(row[1]) == 2'000'000);
      CHECK(evt::i64(row[2]) == 201'000);
      CHECK(evt::missing(row[5]));
    }
    if (evt::i64(row[1]) == 1'000'000) kinds.push_back(k);
  }
  // 11.5.1 last bullet: at one grid instant the target loop comes first, then the swap counting.
  CHECK(kinds == std::vector<std::string>{"EVAL_FAIL", "EVAL_SWAP"});
  CHECK(row_of(r.summary, 56).y == std::optional<double>(1.0));
  CHECK(row_of(r.summary, 1).a == 2.0);
  CHECK(row_of(r.summary, 2).a == 1.0);
  CHECK(row_of(r.summary, 3).a == 1.0);
  CHECK(row_of(r.summary, 45).b == 1.0);   // one confirmed target
  CHECK(row_of(r.summary, 55).b == 1.0);   // one target with a primary track
}

// ---------------------------------------------------------------------------------------------------------------------
// Swap counting with far targets (Algorithm 11.2). The range term of d_N is |r - r_hat| / 2362.5 m (EQ-11-013). The
// slant range of (0, R, 0) is R without rounding.

namespace {

Vec<3> north(double r) { return Vec<3>{{0.0, r, 0.0}}; }

// Track c of a cue id without a cue (bound to no target, EQ-11-003), confirmed at 302 000 us. Only swap counting
// compares it with targets.
void unbound_track(Scenario& s, TrackId c) {
  s.at(0, CUE, [c](IEvaluator& e) {
    core::TrackRecordView init = trec(core::TrackRecordKind::TRACK_INIT, c, 0);
    init.cause = rec::InitCause::CUE;
    init.source_id = 100 + c;
    e.on_track_record(init);
  });
  s.at(302'000, LOOK_END, [c](IEvaluator& e) {
    e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, c, 302'000));
  });
}

struct Swap {
  Time t;
  std::int64_t track, from, to;
  bool operator==(const Swap&) const = default;
};
std::vector<Swap> swaps_of(const Result& r) {
  std::vector<Swap> v;
  for (const evt::StoredRow& row : r.events)
    if (evt::str(row[3]) == "EVAL_SWAP")
      v.push_back(Swap{evt::i64(row[1]), evt::i64(row[5]), evt::i64(row[4]), evt::i64(row[16])});
  return v;
}

struct EstimateWarning {
  std::string w_class;
  Time t;
  std::int64_t track;
  bool operator==(const EstimateWarning&) const = default;
};
std::vector<EstimateWarning> estimate_warnings(const evt::RecordingBus& bus) {
  std::vector<EstimateWarning> v;
  for (const evt::StoredWarn& w : bus.warns)
    if (w.w_class == "W-EVLRMIN" || w.w_class == "W-EVLBWCLAMP")
      v.push_back(EstimateWarning{w.w_class, w.t_us, evt::i64(w.args[6])});
  return v;
}

}  // namespace

TEST_CASE("W-EVLRMIN and W-EVLBWCLAMP come at the first grid instant with a target in Y(t), however far it is",
          "[EVL][evaluator]") {
  // Every target is at least 40 km in range (d_N > 16) from every estimate. Y(t) is empty until target 1 appears at
  // 500 000 us. Track 1 predicts a point 0.5 m from the site, track 2 a bearing of 65 deg and track 3 the same bearing
  // from 700 000 us on.
  Scenario s;
  s.cfg = base_config(1'000'000, 2);
  s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{600'000, 10'000'000},
                                   [](Time) { return evt::be2enu(60000.0, 0.0, 15.0); }});
  s.tg.t.push_back(evt::FakeTarget{1, world::Lifetime{500'000, 10'000'000},
                                   [](Time) { return evt::be2enu(100000.0, 10.0, 15.0); }});
  s.pr.x = [](TrackId c, Time t) -> std::optional<Vec<6>> {
    if (c == 1) return st6(Vec<3>{{0.3, 0.4, 0.0}});
    return st6(evt::be2enu(20000.0, c == 2 || t >= 700'000 ? 65.0 : 0.0, 15.0));
  };
  for (TrackId c = 1; c <= 3; ++c) unbound_track(s, c);
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const std::vector<EstimateWarning> want = {
      {"W-EVLRMIN", 500'000, 1}, {"W-EVLBWCLAMP", 500'000, 2}, {"W-EVLBWCLAMP", 700'000, 3}};
  CHECK(estimate_warnings(s.bus) == want);
  CHECK(swaps_of(r).empty());
}

TEST_CASE("a track leaves its assigned target when d_N exceeds D_th, not when it reaches A_th", "[EVL][evaluator]") {
  // Target 0 is far away and the first of Y(t). The track is assigned to target 1 at the first grid instant after its
  // confirmation, 350 000 us, and moves away along the line of sight, past target 2.
  Scenario s;
  s.cfg = base_config(1'000'000, 3);
  s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return north(130000.0); }});
  s.tg.t.push_back(evt::FakeTarget{1, world::Lifetime{0, 10'000'000}, [](Time) { return north(80000.0); }});
  s.tg.t.push_back(evt::FakeTarget{2, world::Lifetime{0, 10'000'000}, [](Time) { return north(83000.0); }});
  unbound_track(s, 1);
  SECTION("A_th = 1, D_th = 2: steps of 1000 m") {
    // d_N of targets 1 and 2 at 500 000 us: 3000 / 2362.5 = 1.27 and 0, at 600 000 us: 5000 / 2362.5 = 2.12 and 0.85.
    s.cfg.diverge_thr = 2.0;
    s.pr.x = [](TrackId, Time t) {
      const double steps = t > 350'000 ? static_cast<double>((t - 350'000) / kGrid) : 0.0;
      return std::optional<Vec<6>>(st6(north(80000.0 + 1000.0 * steps)));
    };
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    CHECK(swaps_of(r) == std::vector<Swap>{{600'000, 1, 1, 2}});
  }
  SECTION("A_th = D_th = 1: a distance of exactly 1 is no divergence") {
    // d_N of target 1 at 400 000 us: 2362.5 / 2362.5 = 1, at 450 000 us: 2363 / 2362.5 > 1. Target 2 is at 0.27.
    s.pr.x = [](TrackId, Time t) {
      return std::optional<Vec<6>>(st6(north(t >= 450'000 ? 82363.0 : t >= 400'000 ? 82362.5 : 80000.0)));
    };
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    CHECK(swaps_of(r) == std::vector<Swap>{{450'000, 1, 1, 2}});
  }
}

TEST_CASE("swap counting gives the swaps and warnings of a comparison with every target of Y(t)", "[EVL][evaluator]") {
  // 12 targets, 8 of them close together, and 12 unbound tracks. Every third grid instant a track's estimate jumps near
  // a target, to a range below all targets, beyond 60 deg bearing or to within 1 m of the site. Targets 1, 4 and 9
  // leave the coverage, targets 0 and 6 appear late.
  constexpr std::size_t kTargets = 12;
  constexpr TrackId kTracks = 12;
  constexpr Time kEnd = 5'000'000;
  std::mt19937_64 rng(20270303);
  const auto uniform = [&](double lo, double hi) {
    return lo + (hi - lo) * (static_cast<double>(rng() >> 11) * 0x1.0p-53);
  };
  struct Truth {
    double r, b, e;
    Time from, until;   // in coverage on [from, until)
  };
  std::vector<Truth> tru;
  for (std::size_t j = 0; j < kTargets; ++j) {
    const bool group = j < 8;
    tru.push_back(Truth{group ? uniform(60000.0, 72000.0) : uniform(30000.0, 110000.0),
                        group ? uniform(-3.0, 3.0) : uniform(-50.0, 50.0),
                        group ? uniform(12.0, 18.0) : uniform(5.0, 40.0),
                        j == 0 ? 900'000 : j == 6 ? 2'000'000 : 0,
                        j == 1 ? 1'500'000 : j == 4 ? 3'000'000 : j == 9 ? 2'500'000 : kEnd});
  }
  const auto truth_p = [&](std::size_t j, Time t) {
    return evt::be2enu(tru[j].r, t >= tru[j].until ? 75.0 : tru[j].b, tru[j].e);
  };
  const std::size_t n_steps = static_cast<std::size_t>(kEnd / kGrid) + 1;
  std::vector<std::vector<Vec<3>>> est(kTracks + 1, std::vector<Vec<3>>(n_steps));
  for (TrackId c = 1; c <= kTracks; ++c) {
    for (std::size_t k = 0; k < n_steps; ++k) {
      if (k > 0 && k % 3 != 0) {
        est[c][k] = est[c][k - 1];
        continue;
      }
      const double u = uniform(0.0, 1.0);
      const Truth& g = tru[static_cast<std::size_t>(uniform(0.0, static_cast<double>(kTargets)))];
      const double w[3] = {uniform(-1.0, 1.0), uniform(-1.0, 1.0), uniform(-1.0, 1.0)};
      if (u < 0.88) {
        est[c][k] = evt::be2enu(g.r + 3000.0 * w[0], g.b + w[1], g.e + w[2]);
      } else if (u < 0.96) {
        est[c][k] = evt::be2enu(20000.0 + 5000.0 * w[0], 55.0 * w[1], 30.0 + 25.0 * w[2]);
      } else {
        est[c][k] = u < 0.98 ? evt::be2enu(60000.0 + 40000.0 * w[0], 66.0, 20.0) : north(0.45 + 0.45 * w[0]);
      }
    }
  }
  struct Variant {
    LostVariant lost;
    double a_th, d_th;
  };
  for (const Variant& v : {Variant{LostVariant::AXIS, 1.0, 1.0}, Variant{LostVariant::AXIS, 1.0, 2.0},
                           Variant{LostVariant::ANGULAR, 1.0, 1.0}, Variant{LostVariant::ANGULAR, 0.5, 3.0},
                           Variant{LostVariant::AXIS, 10.0, 10.0}}) {
    CAPTURE(static_cast<int>(v.lost), v.a_th, v.d_th);
    Scenario s;
    s.cfg = base_config(kEnd, kTargets);
    s.cfg.lost = v.lost;
    s.cfg.assign_thr = v.a_th;
    s.cfg.diverge_thr = v.d_th;
    for (std::size_t j = 0; j < kTargets; ++j)
      s.tg.t.push_back(evt::FakeTarget{static_cast<world::TargetId>(j), world::Lifetime{tru[j].from, 10'000'000},
                                       [&truth_p, j](Time t) { return truth_p(j, t); }});
    s.pr.x = [&est](TrackId c, Time t) {
      return std::optional<Vec<6>>(st6(est[c][static_cast<std::size_t>(t / kGrid)]));
    };
    for (TrackId c = 1; c <= kTracks; ++c) unbound_track(s, c);
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);

    // Algorithm 11.2 with d_N of every target of Y(t), each warning at the first comparison of the track that meets it.
    const BeamwidthLaw law(s.cfg.bw_source, kBwText0Deg);
    const LostParams params = lost_params(s.cfg);
    std::vector<SwapState> state(kTracks + 1);
    std::vector<bool> rmin(kTracks + 1), clamped(kTracks + 1);
    std::vector<Swap> want;
    std::vector<EstimateWarning> want_warn;
    for (Time t = 350'000; t < kEnd; t += kGrid) {
      for (TrackId c = 1; c <= kTracks; ++c) {
        std::vector<SwapCandidate> y;
        for (std::size_t j = 0; j < kTargets; ++j) {
          if (t < tru[j].from || t >= tru[j].until) continue;
          const LostResult d = classify(
              angle_errors(s.cfg.geo.site, truth_p(j, t), est[c][static_cast<std::size_t>(t / kGrid)], law), params);
          y.push_back(SwapCandidate{static_cast<world::TargetId>(j), d.dn});
          if (d.err.r_min && !rmin[c]) {
            rmin[c] = true;
            want_warn.push_back(EstimateWarning{"W-EVLRMIN", t, static_cast<std::int64_t>(c)});
          }
          if (d.err.clamped && !clamped[c]) {
            clamped[c] = true;
            want_warn.push_back(EstimateWarning{"W-EVLBWCLAMP", t, static_cast<std::int64_t>(c)});
          }
        }
        const SwapStep step = tam_swap_step(state[c], y, v.a_th, v.d_th);
        if (step.swapped) want.push_back(Swap{t, static_cast<std::int64_t>(c), step.from, step.to});
      }
    }
    CHECK(swaps_of(r) == want);
    CHECK(estimate_warnings(s.bus) == want_warn);
    CHECK(want.size() >= 20);
    CHECK(want_warn.size() >= 10);
  }
}

TEST_CASE("POST-UPDATE: F1 at an UPDATE instant (EQ-11-007), applied with the LOOK_END as record time",
          "[EVL][evaluator]") {
  Scenario s;
  s.cfg = base_config(2'000'000, 1);
  s.cfg.sample = SampleVariant::POST_UPDATE;
  s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return kP0; }});
  s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kLostR)); };   // grid predictions lost throughout
  cue_and_init(s, 0, 1);
  s.at(302'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000)); });
  s.at(402'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(update(1, 9, 402'000, 401'000, st6(kP0))); });
  s.at(502'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(update(1, 9, 502'000, 501'000, st6(kLostR))); });
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const TargetResult& t = r.targets[0];
  CHECK(t.cause == rec::Cause::F1);
  CHECK(t.sub == rec::Sub::UPDATE);
  CHECK(t.t_evt_us == 501'000);
  CHECK(time_of(r, "EVAL_FAIL", 1) == 502'000);
  CHECK(t.acc.n_acc == 1);   // the look of 402 000; the look of 502 000 has t_l = t_evt
}

TEST_CASE("EQ-11-022 with h_M > 0: the maneuver flag holds for h_M after the last grid instant above a_th",
          "[EVL][evaluator]") {
  // ||a-dagger|| = 6 m/s^2 on [500 000, 610 000), else 0; h_M = 100 000. Update samples at 520 500 (instant value),
  // 660 500 (grid 600 000 lies within h_M: flagged), 720 500 (grids 650 000, 700 000: not flagged).
  Scenario s;
  s.cfg = base_config(2'000'000, 1);
  s.cfg.maneuver_hold_us = 100'000;
  s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return kP0; },
                                   [](Time) { return Vec<3>{{0.0, 0.0, 0.0}}; },
                                   [](Time t) { return Vec<3>{{t >= 500'000 && t < 610'000 ? 6.0 : 0.0, 0.0, 0.0}}; }});
  s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
  cue_and_init(s, 0, 1);
  s.at(302'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000)); });
  for (const Time proc : {Time{521'000}, Time{661'000}, Time{721'000}}) {
    s.at(proc, LOOK_END, [proc](IEvaluator& e) {
      core::TrackRecordView u = update(1, 3, proc, proc - 500, Vec<6>{{kP0.v[0] + 1.0, kP0.v[1], kP0.v[2], 0, 0, 0}});
      u.x_pre_pos = kP0;
      e.on_track_record(u);
    });
  }
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  const TargetResult& t = r.targets[0];
  CHECK(t.state == rec::EvalState::CENSORED);
  CHECK(t.acc.n_acc == 3);
  CHECK(t.acc.n_acc_man[0] == 2);   // a_th = 5
  CHECK(t.acc.n_acc_man[1] == 2);   // a_th = 1
  CHECK(row_of(r.summary, 12).b == 2.0);
  CHECK(row_of(r.summary, 13).b == 1.0);
  // Grid: kappa true at 500 000 ... 700 000 (600 000 + h_M), one onset (500 000); the estimate's acceleration is 0:
  // undetected.
  CHECK(t.acc.n_man_on == 1);
  CHECK(t.acc.n_man_undet == 1);
}

// ---------------------------------------------------------------------------------------------------------------------
// Domain rule of CH11 11.4 and interface faults.

TEST_CASE("no E-NUM when the truth passes within 1 m of the site (CH11 11.4 domain)", "[EVL][evaluator]") {
  // The target leaves the field of view at 500 000 and is censored; its primary track lives on. On [1 000 000,
  // 1 050 000) the truth is 0.5 m from the site: the V observation of EQ-11-016 at the grid instant 1 000 000 and the
  // pointing sample of a look starting at 1 010 000 meet no coverage test first.
  Scenario s;
  s.cfg = base_config(2'000'000, 1);
  const Vec<3> near_p{{0.0, 0.5, 0.0}};
  const Vec<3> out_p = evt::be2enu(80000.0, 75.0, 15.0);
  s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [near_p, out_p](Time t) {
                                     if (t >= 1'000'000 && t < 1'050'000) return near_p;
                                     return t >= 500'000 ? out_p : kP0;
                                   }});
  s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
  cue_and_init(s, 0, 1);
  s.at(302'000, LOOK_END, [](IEvaluator& e) { e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000)); });
  dispatch(s, 1, 1'010'000, kP0, aim_at(kP0));
  s.at(1'011'000, LOOK_END, [](IEvaluator& e) {
    e.on_sidecar(world::TruthSidecar{});
    e.on_job_record(done_job(40, plugin::JobKind::TRACK, 1, 1'010'000, 1));
    e.fill_look_row(40, 1, 1'011'000);
  });
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  REQUIRE(r.targets.size() == 1);
  CHECK(r.targets[0].state == rec::EvalState::CENSORED);
  CHECK(r.targets[0].sub == rec::Sub::COVERAGE);
  CHECK(r.targets[0].sub_cov == rec::CovReason::FOV_ANGLE);
  CHECK(r.targets[0].t_evt_us == 500'000);
  bool found = false;
  for (const evt::StoredPart& p : s.bus.parts) {
    if (p.file != core::file_id::kLooks || p.key.job != 40) continue;
    found = true;
    for (std::size_t col = 99; col <= 107; ++col) CHECK(evt::missing(p.cells[col - 98]));   // no pointing sample
  }
  CHECK(found);
}

TEST_CASE("a live confirmed track without a prediction ends the run with E-RES INTERNAL",
          "[EVL][evaluator]") {
  Scenario s;
  one_target(s, 2'000'000, 10'000'000, 302'000);
  s.pr.x = [](TrackId, Time t) -> std::optional<Vec<6>> {
    if (t >= 1'000'000) return std::nullopt;   // the tracker forgot the track the evaluator still holds live
    return st6(kP0);
  };
  const Result r = run(s);
  REQUIRE(r.abort);
  CHECK(r.abort->cls == core::ErrorClass::RES);
  CHECK(r.abort->rule == "INTERNAL");
  CHECK(r.abort->src == core::Source::EVALUATOR);
  CHECK(r.abort->t_us == 1'000'000);
}

// ---------------------------------------------------------------------------------------------------------------------
// Interface contracts with the record bus and the resource manager.

TEST_CASE("check_before_pointing for every look with a track: aim columns of INIT looks, W-EVLBWCLAMP only for the "
          "primary's TRACK looks",
          "[EVL][evaluator]") {
  evt::FakeTargets tg;
  tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return kP0; }});
  evt::FakePredict pr;
  pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
  evt::RecordingBus bus;
  const EvaluatorConfig cfg = base_config(1'000'000, 1);
  Evaluator ev(cfg, tg, pr, bus);
  IEvaluator& e = ev;
  e.on_eval_tick(0);
  e.on_cue(world::CueEvent{0, 0, core::Cue{}});
  core::TrackRecordView init = trec(core::TrackRecordKind::TRACK_INIT, 1, 0);
  init.cause = rec::InitCause::CUE;
  e.on_track_record(init);
  const DwellAim wide{80000.0, evt::deg(65.0), evt::deg(15.0)};   // broadside 65 deg: the beamwidth law clamps
  const auto look = [&](JobId job, plugin::JobKind kind, Time t0) {
    e.check_before_pointing(1, t0, as_pred(st6(kP0)), wide);
    e.on_sidecar(world::TruthSidecar{});
    e.on_job_record(done_job(job, kind, 1, t0, 1));
    e.fill_look_row(job, 1, t0 + 1000);
  };
  look(1, plugin::JobKind::INIT, 100'000);
  look(2, plugin::JobKind::CONFIRM, 200'000);
  CHECK(bus.warn_count("W-EVLBWCLAMP") == 0);   // looks of a track that is not confirmed are not judged
  e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 201'000));
  look(3, plugin::JobKind::TRACK, 400'000);
  look(4, plugin::JobKind::TRACK, 500'000);
  CHECK(bus.warn_count("W-EVLBWCLAMP") == 1);   // once per track
  int n = 0;
  for (const evt::StoredPart& p : bus.parts) {
    if (p.file != core::file_id::kLooks) continue;
    ++n;
    CAPTURE(p.key.job);
    const core::RowKey k = rec::looks_key(p.key.job, 1);
    CHECK(p.key.track == k.track);
    CHECK(p.key.seq == k.seq);
    CHECK(evt::i64(p.cells[0]) == 0);                      // 98 truth_target_id
    for (std::size_t col = 99; col <= 107; ++col) CHECK_FALSE(evt::missing(p.cells[col - 98]));   // aim columns
    CHECK(evt::missing(p.cells[120 - 98]) == (p.key.job <= 2));   // f1_pre_ok: own TRACK looks of the primary
  }
  CHECK(n == 4);
  e.on_scenario_end(1'000'000);
  (void)e.finish();
  CHECK(ev.target_results()[0].acc.n_pt == 2);   // pointing samples of the two TRACK looks only
}

TEST_CASE("updates.csv part key is the log unit's update_key(track, first detection)",
          "[EVL][evaluator]") {
  evt::FakeTargets tg;
  tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return kP0; }});
  evt::FakePredict pr;
  pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
  evt::RecordingBus bus;
  Evaluator ev(base_config(1'000'000, 1), tg, pr, bus);
  IEvaluator& e = ev;
  e.on_eval_tick(0);
  e.on_cue(world::CueEvent{0, 0, core::Cue{}});
  core::TrackRecordView init = trec(core::TrackRecordKind::TRACK_INIT, 3, 0);
  init.cause = rec::InitCause::CUE;
  e.on_track_record(init);
  static const DetectionId dets[2] = {17, 18};
  e.on_track_record(update(3, 55, 101'000, 100'500, st6(kP0), dets));
  e.on_track_record(update(3, 56, 201'000, 200'500, st6(kP0)));   // an update without a detection
  std::vector<core::RowKey> keys;
  for (const evt::StoredPart& p : bus.parts)
    if (p.file == core::file_id::kUpdates) {
      CHECK(p.first_col == 51);
      CHECK(p.cells.size() == 11);
      keys.push_back(p.key);
    }
  REQUIRE(keys.size() == 2);
  const core::RowKey want[2] = {rec::update_key(3, 17), rec::update_key(3, 0)};
  for (int k = 0; k < 2; ++k) {
    CHECK(keys[k].job == want[k].job);
    CHECK(keys[k].job == 0);
    CHECK(keys[k].track == want[k].track);
    CHECK(keys[k].dwell.start_us == want[k].dwell.start_us);
    CHECK(keys[k].dwell.idx == want[k].dwell.idx);
    CHECK(keys[k].seq == want[k].seq);
  }
}

TEST_CASE("an ACQUIRE least-squares fix (TrackRecordView::ls_fix) gets no updates.csv columns (CH12 12.5.4)",
          "[EVL][evaluator]") {
  evt::FakeTargets tg;
  tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return kP0; }});
  evt::FakePredict pr;
  pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
  evt::RecordingBus bus;
  Evaluator ev(base_config(1'000'000, 1), tg, pr, bus);
  IEvaluator& e = ev;
  e.on_eval_tick(0);
  e.on_cue(world::CueEvent{0, 0, core::Cue{}});
  core::TrackRecordView init = trec(core::TrackRecordKind::TRACK_INIT, 3, 0);
  init.cause = rec::InitCause::CUE;
  e.on_track_record(init);
  static const DetectionId fix_dets[1] = {11};
  static const DetectionId upd_dets[1] = {12};
  core::TrackRecordView fix = update(3, 54, 51'000, 50'500, st6(kP0), fix_dets);
  fix.ls_fix = true;
  e.on_track_record(fix);
  e.on_track_record(update(3, 55, 101'000, 100'500, st6(kP0), upd_dets));
  std::vector<core::RowKey> keys;
  for (const evt::StoredPart& p : bus.parts)
    if (p.file == core::file_id::kUpdates) keys.push_back(p.key);
  REQUIRE(keys.size() == 1);   // the IMM update only
  CHECK(keys[0].track == rec::update_key(3, 12).track);
  CHECK(keys[0].seq == rec::update_key(3, 12).seq);
}

TEST_CASE("RunEvalSummary rows: a defined QUANT row carries Q_p in y (TV-LOG-003 row 28)",
          "[EVL][summary]") {
  RtValues rt;
  rt.metrics.push_back(RtMetric{28, rec::Form::QUANT, 0.0, 0.0, 0.0, true, {-998'000.0, 2'000.0}});
  rt.metrics.push_back(RtMetric{31, rec::Form::QUANT, 0.0, 0.0, 0.0, true, {-998'000.0, 2'000.0}});
  EvaluatorConfig cfg{};
  cfg.t_end_us = 1'000'000;
  const SummaryOut s = build_summary(std::span<const TargetResult>{}, rt, RunTotals{}, cfg);
  const rec::EvalMetricRec& q0 = row_of(s, 28);
  CHECK(q0.metric == "LATENESS_Q0_US");
  CHECK(q0.form == rec::Form::QUANT);
  CHECK(q0.defined);
  CHECK_FALSE(q0.a);
  CHECK_FALSE(q0.b);
  CHECK(q0.y == std::optional<double>(-998'000.0));
  CHECK(q0.n == 2);
  CHECK(row_of(s, 31).y == std::optional<double>(2'000.0));
  for (std::size_t k = 0; k < s.rows.size(); ++k) {
    const rec::EvalMetricRec& r = s.rows[k];
    if (r.form != rec::Form::QUANT) continue;
    CAPTURE(r.e);
    CHECK(r.y.has_value() == r.defined);   // undefined QUANT rows (no sample) leave y empty
    CHECK(r.y == s.value[k]);
  }
}

TEST_CASE("one maneuver threshold: rows 14, 15, 18, 19 keep a = b = 0 with an empty value and n = 0 (CH12 12.6.4)",
          "[EVL][summary]") {
  TargetResult t{};
  t.state = rec::EvalState::CENSORED;
  t.acc.n_acc = 2;
  t.acc.sse_pos = 8.0;
  t.acc.sse_vel = 2.0;
  EvaluatorConfig cfg{};
  cfg.t_end_us = 1'000'000;
  cfg.maneuver_thr_mps2 = {5.0};
  const SummaryOut s = build_summary(std::span<const TargetResult>(&t, 1), RtValues{}, RunTotals{}, cfg);
  for (const std::uint32_t e : {14u, 15u, 18u, 19u}) {
    CAPTURE(e);
    const rec::EvalMetricRec& r = row_of(s, e);
    CHECK(r.form == rec::Form::RMS);
    CHECK(r.a == std::optional<double>(0.0));
    CHECK(r.b == std::optional<double>(0.0));
    CHECK_FALSE(r.defined);
    CHECK(r.n == 0);
    CHECK_FALSE(value_of(s, e).has_value());
  }
  CHECK(row_of(s, 13).defined);   // the first threshold's rows are computed
  CHECK(row_of(s, 13).a == std::optional<double>(8.0));
}

// ---------------------------------------------------------------------------------------------------------------------
// Look-level metrics 88 (close-target look fraction) and 89 (realized mean dwells per TRACK look), CH11 11.10.10.
// The one-way width of the BLAIR-PI pattern at broadside is 2.224139 deg (CH06 TV-RAD-008): the half width of a look
// commanded to (r, 0 deg, 15 deg) is 1.11207 deg on both axes; the range gate half-length h_V is 775 m.

namespace {

// An executed look of track c: dispatched at t0 with its first dwell commanded to p, DONE at t0 + k * 1000 us.
void look(Scenario& s, JobId id, plugin::JobKind kind, TrackId c, Time t0, int k, const Vec<3>& p) {
  dispatch(s, c, t0, p, aim_at(p));
  s.at(t0 + k * Time{1000}, LOOK_END, [id, kind, c, t0, k](IEvaluator& e) {
    e.on_job_record(done_job(id, kind, c, t0, k));
  });
}

core::JobRecordView discarded_job(JobId id, TrackId c, Time release, Time deadline, int k) {
  core::JobRecordView j = done_job(id, plugin::JobKind::TRACK, c, release, release, k, deadline);
  j.start_us = plugin::kNoTime;
  j.end_us = plugin::kNoTime;
  j.state = plugin::JobState::DISCARDED;
  j.end_cause = rec::JobEndCause::EXPIRY;
  j.t_state_us = deadline + 1;
  return j;
}

void add_target(Scenario& s, world::TargetId i, Time t_stop, std::function<Vec<3>(Time)> p) {
  s.cfg.targets.push_back(EvalTargetInfo{i, "AIRCRAFT_A", 1.0});
  s.tg.t.push_back(evt::FakeTarget{i, world::Lifetime{0, t_stop}, std::move(p)});
}

}  // namespace

TEST_CASE("metrics 88 and 89: close-target looks and dwells over the executed TRACK looks (CH11 11.10.10)",
          "[EVL][evaluator]") {
  Scenario s;
  one_target(s, 1'000'000, 10'000'000, 302'000);   // target 0 at (80 000 m, 0 deg, 15 deg), track 1 bound to it
  s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
  // Target 1 at the start of each look, relative to the command (80 000 m, 0 deg, 15 deg).
  add_target(s, 1, 10'000'000, [](Time t) {
    if (t < 350'000) return evt::be2enu(80100.0, 0.1, 15.0);   // INIT look at 100 000 us: inside
    if (t < 450'000) return evt::be2enu(80700.0, 1.0, 15.5);   // look 11: +700 m, +1.0 deg, +0.5 deg: inside
    if (t < 550'000) return evt::be2enu(80800.0, 0.0, 15.0);   // look 12: +800 m > 775 m
    if (t < 650'000) return evt::be2enu(80000.0, 1.2, 15.0);   // look 13: bearing 1.2 deg > 1.11207 deg
    if (t < 750'000) return evt::be2enu(80000.0, 0.0, 13.8);   // look 14: elevation -1.2 deg
    return evt::be2enu(79300.0, -1.0, 14.0);                   // look 15: -700 m, -1.0 deg, -1.0 deg: inside
  });
  // Target 2 lies on the beam axis inside the gate, but its truth ended before the first TRACK look.
  add_target(s, 2, 350'000, [](Time) { return evt::be2enu(80200.0, 0.0, 15.0); });
  look(s, 10, plugin::JobKind::INIT, 1, 100'000, 4, kP0);   // a host look of the unconfirmed track: not a TRACK look
  look(s, 11, plugin::JobKind::TRACK, 1, 400'000, 1, kP0);
  look(s, 12, plugin::JobKind::TRACK, 1, 500'000, 2, kP0);
  look(s, 13, plugin::JobKind::TRACK, 1, 600'000, 3, kP0);
  look(s, 14, plugin::JobKind::TRACK, 1, 700'000, 1, kP0);
  look(s, 15, plugin::JobKind::TRACK, 1, 800'000, 1, kP0);
  // A TRACK job that was never executed and an executed SEARCH look of five dwells belong to neither metric.
  s.at(900'001, TM, [](IEvaluator& e) { e.on_job_record(discarded_job(16, 1, 850'000, 900'000, 2)); });
  s.at(155'000, LOOK_END, [](IEvaluator& e) {
    e.on_job_record(done_job(20, plugin::JobKind::SEARCH, 0, 150'000, 5));
  });
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  // 88: looks 11 and 15 of the five executed TRACK looks. The bound target 0, at the commanded point, never counts.
  const rec::EvalMetricRec& m88 = row_of(r.summary, 88);
  CHECK(m88.metric == "CROWDED_LOOK_FRAC");
  CHECK(m88.form == rec::Form::RATIO);
  CHECK(m88.a == std::optional<double>(2.0));
  CHECK(m88.b == std::optional<double>(5.0));
  CHECK_FALSE(m88.y);
  CHECK(m88.defined);
  CHECK(m88.n == 5);
  CHECK(value_of(r.summary, 88) == std::optional<double>(2.0 / 5.0));
  // 89: k = 1 + 2 + 3 + 1 + 1 over the same five looks.
  const rec::EvalMetricRec& m89 = row_of(r.summary, 89);
  CHECK(m89.metric == "TRACK_LOOK_DWELLS_MEAN");
  CHECK(m89.form == rec::Form::RATIO);
  CHECK(m89.a == std::optional<double>(8.0));
  CHECK(m89.b == std::optional<double>(5.0));
  CHECK_FALSE(m89.y);
  CHECK(m89.defined);
  CHECK(m89.n == 5);
  CHECK(value_of(r.summary, 89) == std::optional<double>(8.0 / 5.0));
  // The denominator of both is the N_LOOKS row of the TRACK kind (CH12 12.6.4).
  std::int64_t n_track_looks = -1;
  for (const rec::EvalMetricRec& row : r.summary.rows)
    if (row.metric == "N_LOOKS" && row.group == "KIND_TRACK") n_track_looks = row.n;
  CHECK(n_track_looks == 5);
  // 87: the one SEARCH job was executed before its deadline.
  CHECK(row_of(r.summary, 87).a == std::optional<double>(0.0));
  CHECK(row_of(r.summary, 87).b == std::optional<double>(1.0));
  CHECK(value_of(r.summary, 87) == std::optional<double>(0.0));
}

TEST_CASE("metric 88: the other target must be covered; a track without binding counts every covered target",
          "[EVL][evaluator]") {
  // Target 0 at bearing 59.5 deg, track 1 bound to it. Target 1 is 0.9 deg away in bearing, at the same range and
  // elevation, well inside the one-way half width near 60 deg (2.2 deg): beyond the 60 deg field of view until
  // 600 000 us (chi false), inside it afterwards. Target 2 at (80 000 m, 0 deg, 15 deg) is far from both.
  const Vec<3> pe = evt::be2enu(80000.0, 59.5, 15.0);
  Scenario s;
  s.cfg = base_config(1'000'000, 0);
  add_target(s, 0, 10'000'000, [pe](Time) { return pe; });
  add_target(s, 1, 10'000'000, [](Time t) {
    return t < 600'000 ? evt::be2enu(80000.0, 60.4, 15.0) : evt::be2enu(80000.0, 58.6, 15.0);
  });
  add_target(s, 2, 10'000'000, [](Time) { return kP0; });
  s.pr.x = [pe](TrackId c, Time) { return std::optional<Vec<6>>(st6(c == 1 ? pe : kP0)); };
  cue_and_init(s, 0, 1);
  s.at(0, CUE, [](IEvaluator& e) {   // track 2 of a cue id without a cue: bound to no target (EQ-11-003)
    core::TrackRecordView init = trec(core::TrackRecordKind::TRACK_INIT, 2, 0);
    init.cause = rec::InitCause::CUE;
    init.source_id = 100;
    e.on_track_record(init);
  });
  s.at(302'000, LOOK_END, [](IEvaluator& e) {
    e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000));
    e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 2, 302'000));
  });
  look(s, 11, plugin::JobKind::TRACK, 1, 400'000, 1, pe);    // target 1 in the gate and beam, not covered
  look(s, 12, plugin::JobKind::TRACK, 1, 700'000, 1, pe);    // target 1 in the gate and beam, covered
  look(s, 13, plugin::JobKind::TRACK, 2, 500'000, 1, kP0);   // target 2 at the commanded point of an unbound track
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  CHECK(row_of(r.summary, 88).a == std::optional<double>(2.0));   // looks 12 and 13
  CHECK(row_of(r.summary, 88).b == std::optional<double>(3.0));
  CHECK(row_of(r.summary, 88).n == 3);
  CHECK(value_of(r.summary, 88) == std::optional<double>(2.0 / 3.0));
  CHECK(row_of(r.summary, 89).a == std::optional<double>(3.0));
  CHECK(row_of(r.summary, 89).b == std::optional<double>(3.0));
}

TEST_CASE("metric 88 uses the receive window of the look", "[EVL][evaluator]") {
  // Aim at 135 500 m, the other target 400 m behind it: outside the window of 1 ms (135 865.9 m), inside that of
  // 1.5 ms. The evaluator has the window of the longest dwell, 2 ms.
  const Vec<3> aim = evt::be2enu(135500.0, 0.0, 15.0);
  Scenario s;
  s.cfg = base_config(1'000'000, 0);
  s.cfg.geo.td_s = 2e-3;
  add_target(s, 0, 10'000'000, [aim](Time) { return aim; });
  add_target(s, 1, 10'000'000, [](Time) { return evt::be2enu(135900.0, 0.0, 15.0); });
  s.pr.x = [aim](TrackId, Time) { return std::optional<Vec<6>>(st6(aim)); };
  cue_and_init(s, 0, 1);
  s.at(302'000, LOOK_END, [](IEvaluator& e) {
    e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000));
  });
  JobId id = 0;
  for (const Time dwell : {1'000, 1'500}) {
    ++id;
    const Time t0 = 300'000 + static_cast<Time>(id) * 100'000;
    DwellAim a = aim_at(aim);
    a.dwell_us = dwell;
    dispatch(s, 1, t0, aim, a);
    s.at(t0 + dwell, LOOK_END, [id, t0, dwell](IEvaluator& e) {
      core::JobRecordView j = done_job(id, plugin::JobKind::TRACK, 1, t0, 1);
      j.dwell_us = dwell;
      j.end_us = t0 + dwell;
      j.t_state_us = j.end_us;
      e.on_job_record(j);
    });
  }
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  CHECK(row_of(r.summary, 88).a == std::optional<double>(1.0));   // the second look
  CHECK(row_of(r.summary, 88).b == std::optional<double>(2.0));
}

TEST_CASE("metric 88 uses the truth at the first dwell start t_s = t0 + t_sw", "[EVL][evaluator]") {
  Scenario s;
  one_target(s, 1'000'000, 10'000'000, 302'000);
  s.cfg.t_sw_us = 2'000;
  s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
  // Target 1 is inside the gate and beam on [0, 401 000) and [601 000, 700 000) us and 5 km behind otherwise.
  add_target(s, 1, 10'000'000, [](Time t) {
    const bool in = t < 401'000 || (t >= 601'000 && t < 700'000);
    return in ? evt::be2enu(80100.0, 0.0, 15.0) : evt::be2enu(85000.0, 0.0, 15.0);
  });
  look(s, 11, plugin::JobKind::TRACK, 1, 400'000, 1, kP0);   // inside at t0, outside at t_s = 402 000 us
  look(s, 12, plugin::JobKind::TRACK, 1, 600'000, 1, kP0);   // outside at t0, inside at t_s = 602 000 us
  const Result r = run(s);
  REQUIRE_FALSE(r.abort);
  CHECK(row_of(r.summary, 88).a == std::optional<double>(1.0));
  CHECK(row_of(r.summary, 88).b == std::optional<double>(2.0));
  CHECK(value_of(r.summary, 88) == std::optional<double>(0.5));
}

TEST_CASE("metric 88: the range edge |r - r_hat| = h_V counts; positions without a direction or a range",
          "[EVL][evaluator]") {
  // Track 1 is bound to no target, so every target counts. The slant range of (0, R, 0) is R without rounding.
  Scenario s;
  s.cfg = base_config(1'000'000, 0);
  Vec<3> at_860ms = north(50000.0);
  add_target(s, 0, 10'000'000, [&at_860ms](Time t) {
    if (t < 450'000) return north(80775.0);                             // look 11: +775 m
    if (t < 550'000) return north(std::nextafter(80775.0, 90000.0));    // look 12: just above +775 m
    if (t < 650'000) return north(79225.0);                             // look 13: -775 m
    if (t < 750'000) return north(std::nextafter(79225.0, 70000.0));    // look 14: just below -775 m
    if (t < 850'000) return north(0.5);                                 // look 15: 0.5 m from the site
    return t == 860'000 ? at_860ms : north(50000.0);
  });
  s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(north(80000.0))); };
  unbound_track(s, 1);
  for (int k = 0; k < 4; ++k)
    look(s, static_cast<JobId>(11 + k), plugin::JobKind::TRACK, 1, 400'000 + k * Time{100'000}, 1, north(80000.0));
  // A command at 700 m: the target near the site is in the range gate. It has no direction and is not covered.
  look(s, 15, plugin::JobKind::TRACK, 1, 800'000, 1, north(700.0));
  SECTION("looks 11 and 13 have a close target") {
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    CHECK(row_of(r.summary, 88).a == std::optional<double>(2.0));
    CHECK(row_of(r.summary, 88).b == std::optional<double>(5.0));
  }
  SECTION("a NaN position at a look start stops the run") {
    at_860ms = Vec<3>{{0.0, std::numeric_limits<double>::quiet_NaN(), 0.0}};   // read by the look only: no grid instant
    dispatch(s, 1, 860'000, north(80000.0), aim_at(north(80000.0)));
    std::string rule;
    try {
      (void)run(s);
    } catch (const geo::DomainError& e) {
      rule = e.rule;
    }
    CHECK(rule == "GEO_R_MIN");
  }
}

TEST_CASE("metrics 87 - 89 without a job in their denominator: a = b = 0, no value, n = 0 (CH11 11.8, CH12 12.6.4)",
          "[EVL][evaluator][summary]") {
  SECTION("a run whose only executed look is a host look and whose only TRACK job was discarded") {
    Scenario s;
    one_target(s, 1'000'000, 10'000'000, 302'000);
    s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
    add_target(s, 1, 10'000'000, [](Time) { return evt::be2enu(80100.0, 0.0, 15.0); });   // inside every look cell
    look(s, 10, plugin::JobKind::INIT, 1, 100'000, 1, kP0);
    s.at(500'001, TM, [](IEvaluator& e) { e.on_job_record(discarded_job(11, 1, 400'000, 500'000, 2)); });
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    for (const std::uint32_t e : {87u, 88u, 89u}) {
      CAPTURE(e);
      const rec::EvalMetricRec& m = row_of(r.summary, e);
      CHECK(m.form == rec::Form::RATIO);
      CHECK(m.a == std::optional<double>(0.0));
      CHECK(m.b == std::optional<double>(0.0));
      CHECK_FALSE(m.y);
      CHECK_FALSE(m.defined);
      CHECK(m.n == 0);
      CHECK_FALSE(value_of(r.summary, e).has_value());
    }
  }
  SECTION("build_summary: the rows from the run totals") {
    EvaluatorConfig cfg{};
    cfg.t_end_us = 1'000'000;
    const SummaryOut none = build_summary(std::span<const TargetResult>{}, RtValues{}, RunTotals{}, cfg);
    for (const std::uint32_t e : {87u, 88u, 89u}) {
      CAPTURE(e);
      CHECK(row_of(none, e).a == std::optional<double>(0.0));
      CHECK(row_of(none, e).b == std::optional<double>(0.0));
      CHECK_FALSE(row_of(none, e).defined);
      CHECK(row_of(none, e).n == 0);
    }
    RunTotals totals{};
    totals.n_track_looks = 4;
    totals.n_close_looks = 1;
    totals.track_look_dwells = 10;
    const SummaryOut some = build_summary(std::span<const TargetResult>{}, RtValues{}, totals, cfg);
    CHECK(row_of(some, 88).a == std::optional<double>(1.0));
    CHECK(row_of(some, 88).b == std::optional<double>(4.0));
    CHECK(row_of(some, 88).n == 4);
    CHECK(value_of(some, 88) == std::optional<double>(0.25));
    CHECK(row_of(some, 89).a == std::optional<double>(10.0));
    CHECK(row_of(some, 89).b == std::optional<double>(4.0));
    CHECK(row_of(some, 89).n == 4);
    CHECK(value_of(some, 89) == std::optional<double>(2.5));
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// Deferred admission (PolicyAction DEFER and ADMIT): a confirmed track that was never admitted.

TEST_CASE("metrics 76 - 79 leave out a confirmed track that was never admitted (EQ-11-030)", "[EVL][evaluator]") {
  // Track 1 is admitted at its confirmation. Track 2: 0 admitted at once, 1 deferred and rejected later, 2 deferred
  // and ended by the tracker, 3 deferred and admitted later, 4 deferred until T_end, 5 rejected at its confirmation.
  for (const int how : {0, 1, 2, 3, 4, 5}) {
    CAPTURE(how);
    Scenario s;
    s.cfg = base_config(2'000'000, 2);
    s.tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return kP0; }});
    s.tg.t.push_back(evt::FakeTarget{1, world::Lifetime{0, 10'000'000}, [](Time) { return kP1; }});
    s.pr.x = [](TrackId c, Time) { return std::optional<Vec<6>>(st6(c == 1 ? kP0 : kP1)); };
    s.at(0, TRUTH, [](IEvaluator& e) {
      e.on_truth_spawn(0, 0);
      e.on_truth_spawn(1, 0);
    });
    cue_and_init(s, 0, 1);
    cue_and_init(s, 1, 2);
    s.at(302'000, LOOK_END, [](IEvaluator& e) {
      e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000));
      e.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 2, 302'000));
    });
    if (how >= 1 && how <= 4)
      s.at(302'000, TM, [](IEvaluator& e) { e.on_policy_action(2, 302'000, core::PolicyAction::DEFER); });
    if (how == 5)
      s.at(302'000, TM, [](IEvaluator& e) {
        e.on_policy_action(2, 302'000, core::PolicyAction::REJECT);
        e.check_at_termination(2, 302'000, TR::REJECT);
      });
    if (how == 1)
      s.at(800'000, TM, [](IEvaluator& e) {
        e.on_policy_action(2, 800'000, core::PolicyAction::REJECT);
        e.check_at_termination(2, 800'000, TR::REJECT);
      });
    if (how == 2) s.at(800'000, TM, [](IEvaluator& e) { e.check_at_termination(2, 800'000, TR::COVARIANCE); });
    if (how == 3) s.at(800'000, TM, [](IEvaluator& e) { e.on_policy_action(2, 800'000, core::PolicyAction::ADMIT); });
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    // g_c of a track without an update: T_end - t_conf = 1 698 000 (track 2 in case 3: its whole life counts).
    const double tracks = (how == 0 || how == 3) ? 2.0 : 1.0;
    CHECK(row_of(r.summary, 79).b == tracks);
    CHECK(row_of(r.summary, 79).a == tracks * 1'698'000.0);
  }
}

TEST_CASE("Admission notifications leave pending PREPOINT event rows unchanged", "[EVL][admission]") {
  enum class Notification { None, DeferAndAdmit, Timeout, UnknownTrack };
  const auto replay = [](Notification notification) {
    Scenario s;
    one_target(s, 1'100'000, 10'000'000, 302'000);
    s.cfg.t_sw_us = 10'000;
    s.cfg.t_cm_us = confirm_min_time_us(3, 0, 1, 100000, 1000, 10'000);
    s.pr.x = [](TrackId, Time t) { return std::optional<Vec<6>>(st6(t >= 970'000 ? kLostR : kP0)); };
    // B is confirmed but unbound. It never contributes a judgement about A.
    s.at(100, CUE, [](IEvaluator& ev) {
      auto init = trec(core::TrackRecordKind::TRACK_INIT, 2, 100);
      init.cause = rec::InitCause::CUE;
      init.source_id = 99;
      ev.on_track_record(init);
    });
    s.at(303'000, LOOK_END, [notification](IEvaluator& ev) {
      ev.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 2, 303'000));
      if (notification == Notification::Timeout) ev.on_policy_action(2, 303'000, core::PolicyAction::DEFER);
    });
    dispatch(s, 1, 960'000, kLostR, aim_at(kLostR));
    if (notification == Notification::DeferAndAdmit)
      s.at(970'100, TM, [](IEvaluator& ev) { ev.on_policy_action(2, 970'100, core::PolicyAction::DEFER); });
    if (notification == Notification::DeferAndAdmit || notification == Notification::Timeout) {
      s.at(971'000, TM, [](IEvaluator& ev) { ev.on_policy_action(2, 971'000, core::PolicyAction::ADMIT); });
    } else if (notification == Notification::UnknownTrack) {
      s.at(970'100, TM, [](IEvaluator& ev) { ev.on_policy_action(999, 970'100, core::PolicyAction::DEFER); });
    }
    s.at(972'000, LOOK_END, [](IEvaluator& ev) {
      auto j = done_job(10, plugin::JobKind::TRACK, 1, 960'000, 2);
      j.t_state_us = j.end_us = 972'000;   // switch for 10 ms, then two 1 ms dwells
      ev.on_job_record(j);
    });
    return run(s);
  };
  const Result baseline = replay(Notification::None);
  REQUIRE_FALSE(baseline.abort);
  REQUIRE(baseline.targets.size() == 1);
  REQUIRE(baseline.targets[0].sub == rec::Sub::PREPOINT);
  REQUIRE(baseline.targets[0].t_evt_us == 970'000);
  REQUIRE(time_of(baseline, "EVAL_FAIL", 1) == 972'000);
  for (const auto which : {Notification::DeferAndAdmit, Notification::Timeout, Notification::UnknownTrack}) {
    CAPTURE(static_cast<int>(which));
    const Result r = replay(which);
    REQUIRE_FALSE(r.abort);
    CHECK(r.events == baseline.events);   // every cell of every row, including judged and processing times
    CHECK(row_of(r.summary, 79).a == row_of(baseline.summary, 79).a);
    CHECK(row_of(r.summary, 79).b == row_of(baseline.summary, 79).b);
  }
}

TEST_CASE("Metrics 76 through 79 follow the admission through termination", "[EVL][admission]") {
  enum class Path { RejectAtConfirmation, EndWhileDeferred, AdmitThenEnd, TimeoutThenShed };
  for (const auto path : {Path::RejectAtConfirmation, Path::EndWhileDeferred, Path::AdmitThenEnd, Path::TimeoutThenShed}) {
    CAPTURE(static_cast<int>(path));
    Scenario s;
    s.cfg = base_config(1'000'000, 0);
    s.pr.x = [](TrackId, Time) { return std::optional<Vec<6>>(st6(kP0)); };
    s.at(0, CUE, [](IEvaluator& ev) {
      auto init = trec(core::TrackRecordKind::TRACK_INIT, 7, 0);
      init.cause = rec::InitCause::CUE;
      init.source_id = 99;
      ev.on_track_record(init);
    });
    s.at(302'000, LOOK_END, [path](IEvaluator& ev) {
      ev.on_track_record(trec(core::TrackRecordKind::TRACK_CONFIRM, 7, 302'000));
      ev.on_policy_action(7, 302'000, core::PolicyAction::DEFER);
      if (path == Path::RejectAtConfirmation) {
        ev.on_policy_action(7, 302'000, core::PolicyAction::REJECT);
        ev.check_at_termination(7, 302'000, TR::REJECT);
      }
    });
    const bool included = path == Path::AdmitThenEnd || path == Path::TimeoutThenShed;
    if (path == Path::EndWhileDeferred)
      s.at(902'000, TM, [](IEvaluator& ev) { ev.check_at_termination(7, 902'000, TR::COVARIANCE); });
    if (included) {
      // Explicit admission and the time limit both send ADMIT to the evaluator.
      const Time at = path == Path::TimeoutThenShed ? 602'000 : 402'000;
      s.at(at, TM, [at](IEvaluator& ev) { ev.on_policy_action(7, at, core::PolicyAction::ADMIT); });
      s.at(651'000, LOOK_END, [](IEvaluator& ev) {
        ev.on_job_record(done_job(11, plugin::JobKind::TRACK, 7, 650'000, 650'000, 1, 700'000));
      });
      s.at(761'000, LOOK_END, [](IEvaluator& ev) {
        ev.on_job_record(done_job(12, plugin::JobKind::TRACK, 7, 750'000, 760'000, 1, 800'000));
      });
      s.at(902'000, TM, [path](IEvaluator& ev) {
        if (path == Path::TimeoutThenShed) ev.on_policy_action(7, 902'000, core::PolicyAction::SHED);
        ev.check_at_termination(7, 902'000, path == Path::TimeoutThenShed ? TR::SHED : TR::COVARIANCE);
      });
    }
    const Result r = run(s);
    REQUIRE_FALSE(r.abort);
    const double n = included ? 1.0 : 0.0;
    const auto& mean = row_of(r.summary, 76);
    CHECK(mean.a == n * 110'000.0);
    CHECK(mean.b == n);
    const auto& quantile = row_of(r.summary, 77);
    CHECK(quantile.n == (included ? 1 : 0));
    CHECK(quantile.y == (included ? std::optional<double>(110'000.0) : std::nullopt));
    const auto& jitter = row_of(r.summary, 78);
    CHECK(jitter.a == n * 100'000'000.0);   // (110000 between starts - 100000 between releases)^2
    CHECK(jitter.b == n);
    const auto& gap = row_of(r.summary, 79);
    CHECK(gap.a == n * 600'000.0);          // from confirmation at 302000 to termination at 902000
    CHECK(gap.b == n);
  }
}
