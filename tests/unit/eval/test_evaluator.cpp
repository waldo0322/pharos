// SPDX-License-Identifier: MIT
// tests/unit/eval/test_evaluator.cpp: the evaluator through eval::IEvaluator with a fake target simulation, a stub
// predictor and a recording bus: TV-EVL-003 (evaluation-instant variants and wasted resources), TV-EVL-013 case 5
// (the T_end grid instant), the once-per-track warnings of TV-EVL-001 / TV-EVL-002 J, and the outputs of CH11 11.12
// (eval_events.csv, targets.csv, the RunEvalSummary rows of CH12 12.6.4, QUANT records).

#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <pharos/geo.hpp>

#include "core/records/log_codes.hpp"
#include "eval/evaluator.hpp"
#include "eval_fakes.hpp"

using Catch::Matchers::WithinRel;
using Catch::Matchers::WithinAbs;
using namespace sim;
using namespace sim::eval;
namespace rec = sim::core::records;
using evt::i64;

namespace {

constexpr Time kGrid = 50'000;

core::TrackRecordView record(core::TrackRecordKind kind, TrackId c, Time t) {
  core::TrackRecordView r{};
  r.kind = kind;
  r.track_id = c;
  r.t_us = t;
  r.proc_us = t;
  return r;
}

core::JobRecordView done_job(JobId id, TrackId c, Time start, int k) {
  core::JobRecordView j{};
  j.job_id = id;
  j.kind = plugin::JobKind::TRACK;
  j.track_id = c;
  j.request_us = start;
  j.release_req_us = start;
  j.release_us = start;
  j.deadline_req_us = start + 1'000'000;
  j.deadline_us = start + 1'000'000;
  j.start_us = start;
  j.end_us = start + k * Time{1000};
  j.k = static_cast<std::int8_t>(k);
  j.dwell_us = 1000;
  j.state = plugin::JobState::DONE;
  j.t_state_us = j.end_us;
  j.mode = plugin::ReleaseMode::PERIODIC;
  return j;
}

PredictResult as_pred(const Vec<6>& x) {
  PredictResult p{};
  p.status = PlanStatus::OK;
  p.x_pred = x;
  return p;
}

EvaluatorConfig base_config(Time t_end, std::size_t n_targets) {
  EvaluatorConfig c{};
  c.t_end_us = t_end;
  c.t_cm_us = confirm_min_time_us(3, 0, 1, 100000, 1000, 0);
  c.geo = evt::test_geo();
  for (std::size_t i = 0; i < n_targets; ++i)
    c.targets.push_back(EvalTargetInfo{static_cast<world::TargetId>(i), "AIRCRAFT_A", 1.0});
  return c;
}

// ---------------------------------------------------------------------------------------------------------------------
// TV-EVL-003: p(t) = p0 + v0 t + a (t - 10)^2 / 2 [t > 10]; the track is exact until its update at 10 s and then
// predicts at constant velocity; own TRACK looks at 11 521 811 + j 1 000 000 us, all misses; deleted at 25 522 811 us.

struct Tv003 {
  Vec<3> p0 = evt::be2enu(80000.0, 0.0, 15.0);
  static Vec<3> add(const Vec<3>& a, const Vec<3>& b, double s) {
    return Vec<3>{{a.v[0] + s * b.v[0], a.v[1] + s * b.v[1], a.v[2] + s * b.v[2]}};
  }
  Vec<3> truth_p(Time t) const {
    const double s = to_seconds(t);
    Vec<3> p = add(p0, Vec<3>{{300.0, 0.0, 0.0}}, s);
    if (s > 10.0) p.v[0] += 0.5 * 60.0 * (s - 10.0) * (s - 10.0);
    return p;
  }
  Vec<3> truth_v(Time t) const {
    const double s = to_seconds(t);
    return Vec<3>{{300.0 + (s > 10.0 ? 60.0 * (s - 10.0) : 0.0), 0.0, 0.0}};
  }
  Vec<6> est(Time t) const {
    const Vec<3> p = t < 10'000'000 ? truth_p(t) : add(truth_p(10'000'000), Vec<3>{{300.0, 0.0, 0.0}},
                                                       to_seconds(t - 10'000'000));
    const Vec<3> v = t < 10'000'000 ? truth_v(t) : Vec<3>{{300.0, 0.0, 0.0}};
    return Vec<6>{{p.v[0], p.v[1], p.v[2], v.v[0], v.v[1], v.v[2]}};
  }
};

struct RunOut {
  evt::RecordingBus bus;
  std::vector<TargetResult> results;
  SummaryOut summary;
};

RunOut run_tv003(SampleVariant sample, bool prepoint_off, PointingVariant pointing) {
  RunOut out;
  const Tv003 m;
  evt::FakeTargets tg;
  tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 40'000'000}, [m](Time t) { return m.truth_p(t); },
                                 [m](Time t) { return m.truth_v(t); },
                                 [](Time t) { return Vec<3>{{t > 10'000'000 ? 60.0 : 0.0, 0.0, 0.0}}; }});
  evt::FakePredict pr;
  bool alive = true;
  pr.x = [&](TrackId c, Time t) -> std::optional<Vec<6>> {
    if (c != 1 || !alive) return std::nullopt;
    return m.est(t);
  };
  EvaluatorConfig cfg = base_config(30'000'000, 1);
  cfg.sample = sample;
  cfg.prepoint_off = prepoint_off;
  cfg.pointing = pointing;
  Evaluator ev(cfg, tg, pr, out.bus);
  IEvaluator& e = ev;

  const std::vector<Time> looks = [] {
    std::vector<Time> v;
    for (Time j = 0; j < 15; ++j) v.push_back(11'521'811 + j * 1'000'000);
    return v;
  }();
  std::size_t next_look = 0;
  const Time t_del = 25'522'811;
  e.on_truth_spawn(0, 0);
  for (Time t = 0; t <= cfg.t_end_us; t += kGrid) {
    // Events between the previous grid instant and t, in time order.
    while (next_look < looks.size() && looks[next_look] < t) {
      const Time t0 = looks[next_look];
      const geo::Rbe aim = geo::enu_to_rbe(cfg.geo.site, Vec<3>{{m.est(t0).v[0], m.est(t0).v[1], m.est(t0).v[2]}});
      // LOOK-START hands the prediction at t_s; under REQUEST-TIME the evaluator must ignore x and predict itself.
      const PredictResult x = as_pred(pointing == PointingVariant::LOOK_START ? m.est(t0) : m.est(t0 - 900'000));
      e.check_before_pointing(1, t0, x, DwellAim{aim.range_m, aim.b_rad, aim.e_rad});
      e.on_sidecar(world::TruthSidecar{});
      e.on_job_record(done_job(100 + next_look, 1, t0, 1));
      e.fill_look_row(100 + next_look, 1, t0 + 1000);
      if (t0 + 1000 == t_del) {
        e.check_at_termination(1, t_del, TerminationReason::EXISTENCE);
        alive = false;
      }
      ++next_look;
    }
    if (t == 10'050'000) {   // the last update, applied at the LOOK_END 10 001 000 us

      core::TrackRecordView u = record(core::TrackRecordKind::TRACK_UPDATE, 1, 10'001'000);
      u.job_id = 50;
      u.t_post_us = 10'000'000;
      u.x_upd = m.est(10'000'000);
      for (int i = 0; i < 6; ++i) u.p_upd.m[i][i] = 100.0;
      u.x_pre_pos = Vec<3>{{u.x_upd.v[0], u.x_upd.v[1], u.x_upd.v[2]}};
      u.d2 = 3.0;
      u.m_dim = 3;
      e.on_track_record(u);
    }
    e.on_eval_tick(t);
    if (t == 0) {
      world::CueEvent cue{0, 0, core::Cue{}};
      e.on_cue(cue);
      core::TrackRecordView init = record(core::TrackRecordKind::TRACK_INIT, 1, 0);
      init.cause = rec::InitCause::CUE;
      init.source_id = 0;
      e.on_track_record(init);
    }
    if (t == 300'000) e.on_track_record(record(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000));
  }
  e.on_scenario_end(cfg.t_end_us);
  const RunEvalSummary rs = e.finish();
  e.emit_quant();
  out.results = ev.target_results();
  out.summary = ev.summary();
  CHECK(rs.rows.size() == out.summary.rows.size());
  return out;
}

const rec::EvalMetricRec& metric_row(const SummaryOut& s, std::uint32_t e) {
  for (const rec::EvalMetricRec& r : s.rows)
    if (r.e == e) return r;
  FAIL("metric row " << e);
  return s.rows.front();
}

}  // namespace

TEST_CASE("TV-EVL-003 evaluation-instant variants and wasted resources", "[TV][EVL][evaluator][TST-EVL-004]") {
  SECTION("GRID-PREDWELL-EVENT: F1 at the pre-pointing instant 18 521 811 us, axis B") {
    for (const PointingVariant pv : {PointingVariant::LOOK_START, PointingVariant::REQUEST_TIME}) {
      CAPTURE(static_cast<int>(pv));
      const RunOut o = run_tv003(SampleVariant::GRID_PREDWELL_EVENT, false, pv);
      REQUIRE(o.results.size() == 1);
      const TargetResult& r = o.results[0];
      CHECK(r.state == rec::EvalState::FAILED);
      CHECK(r.cause == rec::Cause::F1);
      CHECK(r.sub == rec::Sub::PREPOINT);
      CHECK(r.t_evt_us == 18'521'811);
      CHECK(r.t_f1_us == 18'521'811);
      CHECK(r.t_del_us == 25'522'811);
      CHECK(r.del_reason == rec::TrackEndReason::EXISTENCE);
      CHECK(r.lambda_del_us == 7'001'000);
      CHECK(r.waste_time_us == 8'000);   // 8 looks 18 521 811 ... 25 521 811 us
      CHECK_THAT(r.waste_energy_j, WithinRel(748.8, 1e-12));
      CHECK(r.lambda_vis_us == 9'472'811);   // t_vis = 16 050 000 us
      // The EVAL_FAIL row of eval_events.csv: axes B and the errors at 18 521 811 us.
      const auto& rows = o.bus.rows.at(core::file_id::kEvalEvents);
      const evt::StoredRow* fail = nullptr;
      for (const evt::StoredRow& row : rows)
        if (evt::str(row[3]) == "EVAL_FAIL") fail = &row;
      REQUIRE(fail != nullptr);
      CHECK(i64((*fail)[1]) == 18'521'811);
      CHECK(evt::str((*fail)[9]) == "B");
      CHECK_THAT(evt::f64((*fail)[10]), WithinRel(180.348805, 1e-7));    // dr = r - r_hat
      CHECK_THAT(geo::rad_to_deg(evt::f64((*fail)[11])), WithinRel(1.6034141, 1e-7));
      CHECK_THAT(geo::rad_to_deg(evt::f64((*fail)[13])), WithinRel(1.5978114, 1e-7));
    }
  }
  SECTION("test.eval.prepoint_off: F1 at the grid instant 18 550 000 us") {
    const RunOut o = run_tv003(SampleVariant::GRID_PREDWELL_EVENT, true, PointingVariant::LOOK_START);
    const TargetResult& r = o.results[0];
    CHECK(r.cause == rec::Cause::F1);
    CHECK(r.sub == rec::Sub::GRID);
    CHECK(r.t_evt_us == 18'550'000);
  }
  SECTION("POST-UPDATE: no F1 after 10 s; the deletion at 25 522 811 us is F2B (EXISTENCE)") {
    const RunOut o = run_tv003(SampleVariant::POST_UPDATE, false, PointingVariant::LOOK_START);
    const TargetResult& r = o.results[0];
    CHECK(r.state == rec::EvalState::FAILED);
    CHECK(r.cause == rec::Cause::F2B);
    CHECK(r.sub == rec::Sub::EXISTENCE);
    CHECK(r.t_evt_us == 25'522'811);
    CHECK(r.t_f1_us == -1);
    CHECK(r.waste_time_us == 0);
  }
}

TEST_CASE("RunEvalSummary rows, targets.csv and the eval stream (CH11 11.12, CH12 12.6.4)", "[EVL][evaluator]") {
  const RunOut o = run_tv003(SampleVariant::GRID_PREDWELL_EVENT, false, PointingVariant::LOOK_START);
  const SummaryOut& s = o.summary;
  REQUIRE(s.rows.size() == 84 + 27);   // metric rows, then the 27 count rows without WARN_COUNT
  std::uint32_t prev = 0;
  for (std::size_t k = 0; k < 84; ++k) {
    CHECK(s.rows[k].e > prev);
    prev = s.rows[k].e;
    CHECK(s.rows[k].group == "ALL");
  }
  CHECK(s.rows[0].metric == "FAIL_FRAC");
  CHECK(s.rows[80].metric == "DEADLINE_NONIMPLICIT_FRAC");
  CHECK(s.rows[81].e == 87);
  CHECK(s.rows[81].metric == "DEADLINE_MISS_SEARCH_FRAC");
  CHECK(s.rows[82].e == 88);
  CHECK(s.rows[82].metric == "CROWDED_LOOK_FRAC");
  CHECK(s.rows[83].e == 89);
  CHECK(s.rows[83].metric == "TRACK_LOOK_DWELLS_MEAN");
  CHECK(s.rows[84].metric == "N_TARGETS");
  CHECK(s.rows[110].metric == "N_MAN_UNDETECTED");
  CHECK(s.rows[84 + 7].metric == "N_LOOKS");
  CHECK(s.rows[84 + 7].group == "KIND_TRACK");
  CHECK(s.rows[84 + 7].n == 15);
  CHECK(s.rows[84 + 24].metric == "N_STOPS");
  CHECK(s.rows[84 + 24].group == "DECISION");
  CHECK(s.rows[84 + 25].metric == "N_DECISIONS");
  for (const rec::EvalMetricRec& r : s.rows) {
    CHECK(r.metric != "WARN_COUNT");
    CHECK(r.e != 68);   // an unused number (CH12 12.6.4)
  }
  // The rows are the fixed set of CH12 12.6.4 that ILogSink::emit_run_metrics accepts: every metric row and every
  // count row of core/records/log_codes.hpp, in its order, with the same e, token, group and form.
  REQUIRE(rec::kCh11MetricRows.size() == 84);
  REQUIRE(rec::kCountRows.size() == 27);
  for (std::size_t k = 0; k < s.rows.size(); ++k) {
    CAPTURE(k);
    const rec::SummaryRowDef& d = k < 84 ? rec::kCh11MetricRows[k] : rec::kCountRows[k - 84];
    CHECK(s.rows[k].e == d.e);
    CHECK(s.rows[k].metric == d.metric);
    CHECK(s.rows[k].group == d.group);
    CHECK(s.rows[k].form == d.form);
  }
  // The run has 15 executed TRACK looks of one dwell, one target and no SEARCH job: 87 has denominator 0 (a = b = 0,
  // no value, n = 0), 88 is 0 / 15 and 89 is 15 / 15 (CH11 11.10.10).
  const rec::EvalMetricRec& m87 = metric_row(s, 87);
  CHECK(m87.form == rec::Form::RATIO);
  CHECK(m87.a == std::optional<double>(0.0));
  CHECK(m87.b == std::optional<double>(0.0));
  CHECK_FALSE(m87.defined);
  CHECK(m87.n == 0);
  const rec::EvalMetricRec& m88 = metric_row(s, 88);
  CHECK(m88.a == std::optional<double>(0.0));
  CHECK(m88.b == std::optional<double>(15.0));
  CHECK(m88.defined);
  CHECK(m88.n == 15);
  CHECK(*s.value[82] == 0.0);
  const rec::EvalMetricRec& m89 = metric_row(s, 89);
  CHECK(m89.a == std::optional<double>(15.0));
  CHECK(m89.b == std::optional<double>(15.0));
  CHECK(m89.defined);
  CHECK(m89.n == 15);
  CHECK(*s.value[83] == 1.0);
  // Values (EQ-12-015): F = 1/1, F_F1 = 1/1; the value column is defined where the row says so.
  CHECK(*metric_row(s, 1).a == 1.0);
  CHECK(*metric_row(s, 1).b == 1.0);
  CHECK(*metric_row(s, 3).a == 1.0);
  REQUIRE(s.value.size() == s.rows.size());
  for (std::size_t k = 0; k < s.rows.size(); ++k) CHECK(s.rows[k].defined == s.value[k].has_value());
  CHECK(*s.value[0] == 1.0);
  CHECK_FALSE(metric_row(s, 51).defined);   // GOSPA OFF
  // One targets.csv row (80 cells) per scenario target; TARGET, EVENT and QUANT records in the eval stream.
  REQUIRE(o.bus.rows.at(core::file_id::kTargets).size() == 1);
  CHECK(o.bus.rows.at(core::file_id::kTargets)[0].size() == 80);
  const std::int64_t n_events = static_cast<std::int64_t>(o.bus.rows.at(core::file_id::kEvalEvents).size());
  CHECK(o.bus.n_hash.at(core::StreamId::EVAL) == n_events + 1 + 10);   // events, TARGET, 10 QUANT metrics
  // looks.csv parts: one per filled row, columns 98 - 125.
  int n_look_parts = 0;
  for (const evt::StoredPart& p : o.bus.parts)
    if (p.file == core::file_id::kLooks) {
      ++n_look_parts;
      CHECK(p.first_col == 98);
      CHECK(p.cells.size() == 28);
    }
  CHECK(n_look_parts == 15);
  // tracks.csv part of track 1: bound to target 0, PRIMARY.
  bool track_part = false;
  for (const evt::StoredPart& p : o.bus.parts)
    if (p.file == core::file_id::kTracks && p.key.track == 1) {
      track_part = true;
      CHECK(p.first_col == 21);
      CHECK(i64(p.cells[0]) == 0);
      CHECK(evt::str(p.cells[1]) == "PRIMARY");
      CHECK(evt::str(p.cells[4]) == "FAILED");
    }
  CHECK(track_part);
}

TEST_CASE("IEvalReadView: binding, track and target states", "[EVL][evaluator]") {
  evt::FakeTargets tg;
  tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return evt::be2enu(50000, 0, 15); }});
  evt::FakePredict pr;
  pr.x = [](TrackId, Time) -> std::optional<Vec<6>> {
    const Vec<3> p = evt::be2enu(50000, 0, 15);
    return Vec<6>{{p.v[0], p.v[1], p.v[2], 0, 0, 0}};
  };
  evt::RecordingBus bus;
  Evaluator ev(base_config(1'000'000, 1), tg, pr, bus);
  IEvaluator& e = ev;
  e.on_eval_tick(0);
  e.on_cue(world::CueEvent{0, 0, core::Cue{}});
  core::TrackRecordView init = record(core::TrackRecordKind::TRACK_INIT, 1, 0);
  init.cause = rec::InitCause::CUE;
  e.on_track_record(init);
  CHECK(e.bound_target(1) == world::TargetId{0});
  CHECK_FALSE(e.bound_target(2).has_value());
  CHECK(e.target_eval(0).state == TargetEvalState::OPEN);
  CHECK(e.target_eval(0).t_in_us == 0);
  e.on_track_record(record(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000));
  CHECK(e.track_eval(1).target == 0);
  CHECK_FALSE(e.track_eval(1).f1_lost);
  e.check_at_termination(1, 400'000, TerminationReason::SHED);
  CHECK(e.target_eval(0).state == TargetEvalState::FAILED);
  CHECK(e.target_eval(0).cause == rec::Cause::F3);
  CHECK_FALSE(e.bound_target(1).has_value());   // not live
}

TEST_CASE("TV-EVL-013 case 5: the T_end grid instant does not enter the GOSPA mean", "[TV][EVL][gospa]") {
  const std::vector<Vec<3>> x = {{{10000, 50000, 3000}}, {{12050, 49800, 3100}}, {{30000, 30000, 2000}},
                                 {{-5000, 70000, 4000}}};
  const std::vector<Vec<3>> y = {{{10120, 50160, 3000}}, {{12000, 50000, 3000}}, {{31500, 30200, 2000}}};
  evt::FakeTargets tg;
  for (world::TargetId i = 0; i < 3; ++i)
    tg.t.push_back(evt::FakeTarget{i, world::Lifetime{0, 10'000'000}, [p = y[i]](Time) { return p; }});
  evt::FakePredict pr;
  pr.x = [&](TrackId c, Time) -> std::optional<Vec<6>> {
    const Vec<3>& p = x[c - 1];
    return Vec<6>{{p.v[0], p.v[1], p.v[2], 0, 0, 0}};
  };
  evt::RecordingBus bus;
  EvaluatorConfig cfg = base_config(200'000, 3);
  cfg.gospa_enable = true;
  cfg.gospa_c_m = 1000.0;
  Evaluator ev(cfg, tg, pr, bus);
  IEvaluator& e = ev;
  for (TrackId c = 1; c <= 4; ++c) {   // tracks of cue ids without a cue: bound to no target (EQ-11-003)
    core::TrackRecordView init = record(core::TrackRecordKind::TRACK_INIT, c, 0);
    init.cause = rec::InitCause::CUE;
    init.source_id = 100 + c;
    e.on_track_record(init);
    e.on_track_record(record(core::TrackRecordKind::TRACK_CONFIRM, c, 0));
  }
  for (Time t = 0; t <= cfg.t_end_us; t += kGrid) e.on_eval_tick(t);
  e.on_scenario_end(cfg.t_end_us);
  (void)e.finish();
  REQUIRE(bus.rows.at(core::file_id::kGospa).size() == 4);   // G_T = {0, 50 000, 100 000, 150 000}
  for (const evt::StoredRow& r : bus.rows.at(core::file_id::kGospa)) {
    CHECK_THAT(evt::f64(r[2]), WithinRel(1261.9429464124, 1e-12));
    CHECK(i64(r[6]) == 4);
    CHECK(i64(r[7]) == 3);
    CHECK(i64(r[8]) == 2);
  }
  const rec::EvalMetricRec& g = metric_row(ev.summary(), 51);
  REQUIRE(g.defined);
  CHECK_THAT(*g.y, WithinRel(1261.9429464124, 1e-12));
  CHECK(ev.summary().rows.size() == 111);
  CHECK(*metric_row(ev.summary(), 59).y == 4.0);   // four confirmed tracks without a binding: false tracks
}

TEST_CASE("W-EVLBWCLAMP and W-EVLRMIN are recorded once per track (TV-EVL-001, TV-EVL-002 J)", "[TV][EVL][evaluator][TST-EVL-005][TST-EVL-006]") {
  evt::FakeTargets tg;
  tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [](Time) { return evt::be2enu(60000, 59, 15); }});
  evt::FakePredict pr;
  pr.x = [](TrackId c, Time) -> std::optional<Vec<6>> {
    const Vec<3> p = c == 1 ? evt::be2enu(60000, 65, 15) : Vec<3>{{0.3, 0.4, 0.0}};   // 65 deg broadside; r_hat 0.5 m
    return Vec<6>{{p.v[0], p.v[1], p.v[2], 0, 0, 0}};
  };
  evt::RecordingBus bus;
  EvaluatorConfig cfg = base_config(1'000'000, 1);
  Evaluator ev(cfg, tg, pr, bus);
  IEvaluator& e = ev;
  for (TrackId c = 1; c <= 2; ++c) {   // tracks of cue ids without a cue: bound to no target (EQ-11-003)
    core::TrackRecordView init = record(core::TrackRecordKind::TRACK_INIT, c, 0);
    init.cause = rec::InitCause::CUE;
    init.source_id = 100 + c;
    e.on_track_record(init);
    e.on_track_record(record(core::TrackRecordKind::TRACK_CONFIRM, c, 0));
  }
  for (Time t = 0; t < 500'000; t += kGrid) e.on_eval_tick(t);   // swap counting judges both tracks every instant
  CHECK(bus.warn_count("W-EVLBWCLAMP") == 1);
  CHECK(bus.warn_count("W-EVLRMIN") == 1);
  for (const evt::StoredWarn& w : bus.warns) CHECK(evt::str(w.args[4]) == "EVALUATOR");
}

TEST_CASE("Provenance binding, MISASSOC and a PREUPDATE F1 through the evaluator (EQ-11-003, EQ-11-004, 11.3)",
          "[EVL][evaluator]") {
  const Vec<3> p0 = evt::be2enu(50000, 0, 15);
  const Vec<3> p1 = evt::be2enu(50000, 5, 15);
  evt::FakeTargets tg;
  tg.t.push_back(evt::FakeTarget{0, world::Lifetime{0, 10'000'000}, [p0](Time) { return p0; }});
  tg.t.push_back(evt::FakeTarget{1, world::Lifetime{0, 10'000'000}, [p1](Time) { return p1; }});
  evt::FakePredict pr;
  pr.x = [&](TrackId, Time) -> std::optional<Vec<6>> { return Vec<6>{{p0.v[0], p0.v[1], p0.v[2], 0, 0, 0}}; };
  evt::RecordingBus bus;
  EvaluatorConfig cfg = base_config(5'000'000, 2);
  cfg.misassoc_count = 2;
  Evaluator ev(cfg, tg, pr, bus);
  IEvaluator& e = ev;
  const auto update = [&](Time proc, DetectionId det, bool opp, const Vec<3>& pre, double p_diag) {
    core::TrackRecordView u = record(core::TrackRecordKind::TRACK_UPDATE, 1, proc);
    const std::vector<DetectionId> dets = {det};
    u.det_ids = dets;
    u.job_id = 7;
    u.opportunistic = opp;
    u.t_post_us = proc - 500;
    u.x_pre_pos = pre;
    u.x_upd = Vec<6>{{p0.v[0] + 10.0, p0.v[1], p0.v[2], 0, 0, 0}};
    for (int i = 0; i < 6; ++i) u.p_upd.m[i][i] = p_diag;
    u.d2 = 6.0;
    u.m_dim = 3;
    e.on_track_record(u);
  };
  world::TruthSidecar sc;
  sc.det = {world::TruthDet{1, 0}, world::TruthDet{2, 1}, world::TruthDet{3, world::kNoTarget}};
  for (Time t = 0; t < cfg.t_end_us; t += kGrid) {
    if (t == 650'000) {   // an own TRACK look of the primary at 600 000 us whose first dwell has no row of target 0
      const geo::Rbe aim = geo::enu_to_rbe(cfg.geo.site, p0);
      e.check_before_pointing(1, 600'000, as_pred(Vec<6>{{p0.v[0], p0.v[1], p0.v[2], 0, 0, 0}}),
                              DwellAim{aim.range_m, aim.b_rad, aim.e_rad});
      e.on_sidecar(world::TruthSidecar{});
      e.on_job_record(done_job(5, 1, 600'000, 1));
    }
    if (t == 1'050'000) {
      e.on_sidecar(sc);
      update(1'001'000, 1, false, p0, 0.0);   // own detection; P not positive definite: W-NEESPD
    }
    if (t == 2'050'000) update(2'001'000, 2, true, p0, 100.0);   // from target 1: n = 1
    if (t == 3'050'000) update(3'001'000, 3, true, p0, 100.0);   // false alarm: n = 2 = M_sw
    if (t == 4'050'000) {
      update(4'001'000, 2, true, Vec<3>{{p0.v[0], p0.v[1] + 3000.0, p0.v[2]}}, 100.0);   // PREUPDATE lost (range)
    }
    e.on_eval_tick(t);
    if (t == 0) {
      e.on_cue(world::CueEvent{0, 0, core::Cue{}});
      core::TrackRecordView init = record(core::TrackRecordKind::TRACK_INIT, 1, 0);
      init.cause = rec::InitCause::CUE;
      e.on_track_record(init);
    }
    if (t == 300'000) e.on_track_record(record(core::TrackRecordKind::TRACK_CONFIRM, 1, 302'000));
  }
  e.on_eval_tick(cfg.t_end_us);
  e.on_scenario_end(cfg.t_end_us);
  (void)e.finish();
  const TargetResult& r0 = ev.target_results()[0];
  CHECK(r0.primary_track_id == 1);
  CHECK(r0.t_mis_us == 3'000'500);
  CHECK(r0.state == rec::EvalState::FAILED);
  CHECK(r0.cause == rec::Cause::F1);
  CHECK(r0.sub == rec::Sub::MISASSOC);
  CHECK(r0.t_evt_us == 4'000'500);
  CHECK(r0.acc.n_pt == 1);
  CHECK(r0.acc.n_norow == 1);
  CHECK(r0.acc.n_acc == 3);    // the updated looks before t_evt: 1 001 000, 2 001 000, 3 001 000
  CHECK(r0.acc.n_nees == 2);   // the first sample's covariance is not positive definite
  CHECK(r0.n_grid_cov == 100);
  CHECK(r0.n_lowelev == 0);
  CHECK(bus.warn_count("W-NEESPD") == 1);
  const TargetResult& r1 = ev.target_results()[1];   // never cued: excluded NO_CUE with W-UNCUED
  CHECK(r1.state == rec::EvalState::EXCLUDED);
  CHECK(r1.sub == rec::Sub::NO_CUE);
  CHECK(bus.warn_count("W-UNCUED") == 1);
  // EVAL_MISASSOC at the processing us with t_evt = t_mis; the EVAL_FAIL of the PREUPDATE at its LOOK_END.
  bool mis = false, fail = false;
  for (const evt::StoredRow& row : bus.rows.at(core::file_id::kEvalEvents)) {
    if (evt::str(row[3]) == "EVAL_MISASSOC") {
      mis = true;
      CHECK(i64(row[1]) == 3'001'000);
      CHECK(i64(row[2]) == 3'000'500);
    }
    if (evt::str(row[3]) == "EVAL_FAIL") {
      fail = true;
      CHECK(i64(row[1]) == 4'001'000);
      CHECK(i64(row[2]) == 4'000'500);
      CHECK(evt::str(row[9]) == "R");
    }
  }
  CHECK(mis);
  CHECK(fail);
  CHECK(*metric_row(ev.summary(), 55).a == 1.0);   // MISASSOC ratio: 1 / 1 target with a primary track
  CHECK(*metric_row(ev.summary(), 55).b == 1.0);
}

TEST_CASE("EQ-11-002: T_cm takes T_min as given, the resolved radar.min_set_interval_us", "[EVL][evaluator]") {
  // (n_init - 1 + m_c) T_min + k_h t_d + t_sw, worked by hand.
  CHECK(confirm_min_time_us(3, 0, 1, 100000, 1000, 0) == 201000);    // the [INFO] value of CH11 EQ-11-002
  CHECK(confirm_min_time_us(8, 0, 1, 100000, 1000, 0) == 701000);    // 7 x 100 000 + 1 000
  CHECK(confirm_min_time_us(8, 0, 1, 200000, 1000, 0) == 1401000);   // 7 x 200 000 + 1 000
  CHECK(confirm_min_time_us(8, 1, 2, 150000, 1000, 500) == 1202500);  // 8 x 150 000 + 2 x 1 000 + 500
}
