// SPDX-License-Identifier: MIT
// Target-level terms, class rows and MetricRow: TV-EVL-019 (cell values of EQ-11-024 - 026 over three runs,
// REQ-EVL-016 cell part), the class-row example TV-LOG-011 of CH12 12.10.4, the common survival set of EQ-11-023,
// DECISION / PER_CLASS_MAX rows, DESC intervals against an independent recomputation, and the reading-order rules of
// REQ-EVL-026.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include <pharos/rng.hpp>

#include "eval/stats/estimators.hpp"
#include "eval/stats/metric_row.hpp"
#include "eval/stats/paired.hpp"
#include "eval/stats/target_terms.hpp"

namespace st = sim::eval::stats;

namespace {

st::TargetRow trow(std::uint32_t id, st::TargetState s, st::Cause c, double w, std::int64_t t_in, std::int64_t t_out,
                   std::int64_t t_conf, std::int64_t t_evt, std::int64_t n_dl, const char* sub, double tc) {
  st::TargetRow t;
  t.target_id = id;
  t.class_id = "aircraft";
  t.state = s;
  t.cause = c;
  t.weight = w;
  t.t_in_us = t_in;
  t.t_out_g_us = t_out;
  t.t_conf_us = t_conf;
  t.t_evt_us = t_evt;
  t.n_dl_miss = n_dl;
  t.sub = sub;
  t.tc = tc;
  t.primary_track_id = t_conf >= 0 ? id + 1 : 0;
  if (t.sub == "COVEXIT_PRED") t.covexit_residual_us = t_out - t_evt;
  return t;
}

std::vector<std::vector<st::TargetRow>> tv019() {
  using S = st::TargetState;
  using C = st::Cause;
  return {
      {trow(0, S::kCensored, C::kNone, 1, 1000000, 101000000, 1302000, 101000000, 0, "SCENARIO_END", 49849.0 / 50000),
       trow(1, S::kFailed, C::kF1, 2, 1000000, 101000000, 1302000, 60000000, 0, "GRID", 29349.0 / 50000),
       trow(2, S::kFailed, C::kF0, 1, 2000000, 30000000, -1, 2201000, 0, "NOT_CONFIRMED", 0.0)},
      {trow(0, S::kCensored, C::kNone, 1, 0, 50000000, 201000, 50000000, 2, "COVERAGE", 49799.0 / 50000),
       trow(1, S::kFailed, C::kF2b, 2, 0, 100000000, 201000, 60001000, 0, "NO_UPDATE", 299.0 / 500),
       trow(2, S::kExcluded, C::kNone, 1, 0, 150000, -1, 150000, 0, "SHORT", 0.0)},
      {trow(0, S::kFailed, C::kF3, 1, 0, 40000000, 301000, 20000000, 0, "SHED", 19699.0 / 40000),
       trow(1, S::kCensored, C::kNone, 2, 0, 80000000, 201000, 70000000, 0, "COVEXIT_PRED", 69799.0 / 80000),
       trow(2, S::kFailed, C::kF2a, 1, 5000000, 65000000, 5201000, 60001000, 0, "EXISTENCE", 137.0 / 150)},
  };
}

std::vector<st::RunMetric> runs_of(std::int64_t e, const std::vector<std::vector<st::TargetRow>>& rows,
                                   std::string_view cls = {}) {
  std::vector<st::RunMetric> v;
  for (std::size_t r = 0; r < rows.size(); ++r) {
    v.push_back(st::class_run_metric(e, static_cast<std::int64_t>(r), rows[r], cls, st::AccSampleSet::kMaintained,
                                     st::CostSampleSet::kMaintained));
  }
  return v;
}

bool same_bits(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }

}  // namespace

TEST_CASE("TV-EVL-019 cell values over three runs (EQ-11-024 - EQ-11-026)", "[eval_stats][TV-EVL-019][TST-EVL-016]") {
  const auto rows = tv019();
  const auto m1 = runs_of(1, rows);
  CHECK(m1[0].a == 2.0);
  CHECK(m1[0].b == 3.0);
  CHECK(m1[1].a == 1.0);
  CHECK(m1[1].b == 2.0);
  CHECK(m1[2].a == 2.0);
  CHECK(m1[2].b == 3.0);
  CHECK(m1[0].n_targets + m1[1].n_targets + m1[2].n_targets == 8);
  CHECK(*st::estimate(st::Form::kRatio, 0, m1) == 5.0 / 8.0);
  double cause_sum = 0.0;
  for (std::int64_t e = 2; e <= 6; ++e) {
    const auto m = runs_of(e, rows);
    CHECK(*st::estimate(st::Form::kRatio, 0, m) == 1.0 / 8.0);
    for (const auto& r : m) cause_sum += r.a;
  }
  const double failed = m1[0].a + m1[1].a + m1[2].a;
  CHECK(cause_sum == failed);              // sum of the cause numerators = failure numerator
  CHECK((8.0 - failed) / 8.0 == 3.0 / 8.0);  // TSR = 1 - F exactly on integer numerators
  CHECK(*st::estimate(st::Form::kRatio, 0, runs_of(7, rows)) == 0.25);   // TSR-DL
  CHECK(*st::estimate(st::Form::kRatio, 0, runs_of(63, rows)) == 0.125);  // COVEXIT_PRED fraction
  const auto m8 = runs_of(8, rows);
  CHECK(m8[0].y == 1.0);
  CHECK(m8[1].y == 1.0);
  CHECK(m8[2].y == 2.0);
  CHECK(*st::estimate(st::Form::kMean, 0, m8) == 4.0 / 3.0);
  const double tc = *st::estimate(st::Form::kRatio, 0, runs_of(9, rows));
  CHECK(std::fabs(tc - 6547483.0 / 9600000.0) <= 1e-12 * tc);
  const auto m73 = runs_of(73, rows);
  CHECK(m73[0].b + m73[1].b + m73[2].b == 558000000.0);
  CHECK(std::fabs(*st::estimate(st::Form::kRatio, 0, m73) - 5.0 / 279.0) <= 1e-12 * (5.0 / 279.0));
  CHECK(m1[0].n == 3);  // RATIO n: terms added
}

TEST_CASE("TV-LOG-011 class rows (CH12 12.10.4): estimates and size columns", "[eval_stats][rows][TV-LOG-011]") {
  auto tgt = [](std::uint32_t id, const char* cls, double w, st::TargetState s, std::int64_t n_acc, double sse,
                double man0, std::int64_t n_man0) {
    st::TargetRow t;
    t.target_id = id;
    t.class_id = cls;
    t.weight = w;
    t.state = s;
    t.n_acc = n_acc;
    t.sse_pos_m2 = sse;
    t.sse_pos_man_m2 = {man0};
    t.n_acc_man = {n_man0};
    return t;
  };
  using S = st::TargetState;
  const std::vector<std::vector<st::TargetRow>> rows{
      {tgt(0, "aircraft", 1, S::kCensored, 4, 100, 30, 1), tgt(1, "aircraft", 1, S::kFailed, 3, 900, 0, 0),
       tgt(2, "aircraft_w2", 2, S::kCensored, 5, 50, 20, 2)},
      {tgt(0, "aircraft", 1, S::kCensored, 2, 40, 0, 0), tgt(1, "aircraft", 1, S::kCensored, 6, 60, 15, 2),
       tgt(2, "aircraft_w2", 2, S::kFailed, 1, 10, 0, 0)},
  };
  std::vector<st::TargetRow> all;
  for (const auto& r : rows) all.insert(all.end(), r.begin(), r.end());
  CHECK(st::classes_of(all) == std::vector<std::string>{"aircraft", "aircraft_w2"});
  st::StatParams p;
  st::IndexCache cache(1, p.n_boot);
  st::CellInfo cell;
  cell.n_ok = 2;
  struct Expect {
    const char* cls;
    std::int64_t e;
    double est;
    std::int64_t n_targets, n_samples;
  };
  const Expect ex[] = {
      {"", 1, 0.3333333333333333, 6, 6},           {"", 8, 2.5, 6, 2},
      {"", 10, 3.834824944236852, 6, 17},          {"", 13, 3.926406329796582, 6, 12},
      {"aircraft", 1, 0.25, 4, 4},                 {"aircraft", 8, 1.5, 4, 2},
      {"aircraft", 10, 4.08248290463863, 4, 12},   {"aircraft", 13, 4.14996653266291, 4, 9},
      {"aircraft_w2", 1, 0.5, 2, 2},                       {"aircraft_w2", 8, 1.0, 2, 2},
      {"aircraft_w2", 10, 3.1622776601683795, 2, 5},       {"aircraft_w2", 13, 3.1622776601683795, 2, 3},
  };
  for (const Expect& x : ex) {
    INFO("class '" << x.cls << "', e = " << x.e);
    st::RowSpec spec;
    spec.e = x.e;
    spec.form = st::metric_info(x.e).form;
    spec.group = std::string(x.cls).empty() ? "ALL" : std::string("CLASS:") + x.cls;
    const st::MetricRow row = st::desc_row(cell, spec, runs_of(x.e, rows, x.cls), p, cache);
    REQUIRE(row.estimate.has_value());
    CHECK(same_bits(*row.estimate, x.est));
    CHECK(row.n_runs == 2);
    CHECK(row.n_targets == x.n_targets);
    CHECK(row.n_samples == x.n_samples);
  }
}

TEST_CASE("Per-target table: target sets, indicators and integer differences", "[eval_stats][rows]") {
  st::TargetRow t;
  t.state = st::TargetState::kFailed;
  t.cause = st::Cause::kF1;
  t.t_in_us = 1000;
  t.t_ref_us = 1000;
  t.t_conf_us = 301000;
  t.lambda_del_us = 7001000;
  t.n_acc = 4;
  t.sse_pos_m2 = 9.0;
  t.n_grid = 4;
  t.sse_pos_grid_m2 = 2.0;
  using A = st::AccSampleSet;
  using Co = st::CostSampleSet;
  CHECK_FALSE(st::target_term(10, t, A::kMaintained, Co::kMaintained).has_value());  // failed: not in N_S
  CHECK(st::target_term(10, t, A::kPreFailure, Co::kMaintained)->a == 9.0);
  CHECK(st::target_term(64, t, A::kPreFailure, Co::kMaintained)->a == 0.5);
  CHECK(st::target_term(45, t, A::kMaintained, Co::kMaintained)->a == 300000.0);
  CHECK_FALSE(st::target_term(68, t, A::kMaintained, Co::kMaintained).has_value());  // 68: unused number
  CHECK(st::target_term(57, t, A::kMaintained, Co::kMaintained)->a == 7001000.0);
  CHECK_FALSE(st::target_term(14, t, A::kPreFailure, Co::kMaintained).has_value());  // no second threshold
  CHECK_FALSE(st::target_term(27, t, A::kMaintained, Co::kMaintained).has_value());  // run-level metric
  t.state = st::TargetState::kExcluded;
  CHECK_FALSE(st::target_term(1, t, A::kMaintained, Co::kAll).has_value());
  CHECK(st::metric_info(31).no_interval);
  CHECK(st::metric_info(70).p == 0.95);
  CHECK(st::metric_info(28).form == st::Form::kQuant);
  CHECK(st::metric_info(75).form == st::Form::kKm);
  CHECK(st::metric_info(249).form == st::Form::kAj);
  CHECK_FALSE(st::metric_info(61).known);
  CHECK_FALSE(st::metric_info(68).known);
  for (const std::int64_t e : {87, 88, 89}) {   // run-level RATIO rows of CH11 11.10.10 without class rows
    CAPTURE(e);
    CHECK(st::metric_info(e).known);
    CHECK(st::metric_info(e).form == st::Form::kRatio);
    CHECK_FALSE(st::metric_info(e).target_level);
    CHECK_FALSE(st::metric_info(e).no_interval);
    CHECK_FALSE(st::target_term(e, t, A::kMaintained, Co::kMaintained).has_value());
  }
  CHECK_FALSE(st::metric_info(90).known);
}

TEST_CASE("EQ-11-023 common survival sets K_AB and K^all_AB,e (pair_survivors, equal sample sets)",
          "[eval_stats][rows]") {
  auto t = [](std::uint32_t id, st::TargetState s, std::int64_t n_acc) {
    st::TargetRow r;
    r.target_id = id;
    r.state = s;
    r.n_acc = n_acc;
    r.sse_pos_m2 = static_cast<double>(n_acc);
    return r;
  };
  using S = st::TargetState;
  const std::vector<st::TargetRow> a{t(0, S::kCensored, 3), t(1, S::kFailed, 2), t(2, S::kCensored, 0),
                                     t(3, S::kExcluded, 0)};
  const std::vector<st::TargetRow> b{t(2, S::kCensored, 4), t(1, S::kCensored, 5), t(0, S::kFailed, 1),
                                     t(3, S::kExcluded, 0)};
  const st::SampleSets maintained{st::AccSampleSet::kMaintained, st::CostSampleSet::kMaintained};
  const st::CommonSurvival k = st::pair_survivors(10, a, maintained, b, maintained);
  CHECK(k.surv == 1);  // only target 2 survives in both arms
  REQUIRE(k.a.size() == 1);
  CHECK(k.a[0].target_id == 2);
  CHECK(k.b[0].n_acc == 4);
  const st::SampleSets pre{st::AccSampleSet::kPreFailure, st::CostSampleSet::kMaintained};
  const st::CommonSurvival kall = st::pair_survivors(10, a, pre, b, pre);
  CHECK(kall.surv == 2);  // targets 0 and 1 have samples in both arms; target 2 has none in A
}

TEST_CASE("DECISION and PER_CLASS_MAX rows carry the decision columns", "[eval_stats][rows]") {
  st::StatParams p;
  st::IndexCache cache(1, p.n_boot);
  std::vector<st::DecisionRun> runs;
  for (std::int64_t r = 0; r < 200; ++r) runs.push_back({r, st::RunStatus::kOk, r < 2 ? 1 : 0, 1, 1});
  runs[50].status = st::RunStatus::kAbortPlugin;
  const st::CellDecision d = st::decide_cell(1, runs, st::stage_level(p), p.f_max, p, cache);
  st::CellInfo cell;
  cell.cell = 3;
  cell.arm = "EDF";
  cell.n_ok = 199;
  cell.n_abort = 1;
  const st::MetricRow row = st::decision_row(cell, 1, "FAIL_FRAC", "ALL", d);
  CHECK(row.kind == st::RowKind::kDecision);
  CHECK(*row.ci_level == 0.975);
  CHECK(row.method == st::CiMethod::kCp);
  CHECK(row.n_abort == 1);
  CHECK(row.warnings.aborted);
  CHECK(row.n_runs == 200);
  CHECK(*row.ci_hi == st::cp_upper(3, 200, 0.025));
  CHECK(*row.decision == st::Decision::kUndecided);
  const std::vector<st::CellDecision> cls{d};
  const st::MetricRow pcm = st::per_class_max_row(cell, 1, "FAIL_FRAC", st::per_class_max(cls, false), d);
  CHECK(pcm.group == "PER_CLASS_MAX");
  CHECK(pcm.method == st::CiMethod::kNone);
  CHECK_FALSE(pcm.ci_lo.has_value());
  CHECK(*pcm.decision == st::Decision::kUndecided);
  CHECK(st::token(*pcm.decision) == "UNDECIDED");
  CHECK(st::token(st::CiMethod::kDecMax) == "DEC_MAX");
}

TEST_CASE("DESC row intervals against the independent recomputation", "[eval_stats][rows][reference]") {
  // Expected: tools/python/ch11/ref_stat_rows.py (exact ranks, own CH03 key stream), M = 20261023, N_boot = 9999.
  // Integer and dyadic data make every sum exact, so the values are bit-exact.
  st::StatParams p;
  p.master_seed = 20261023;
  st::IndexCache cache(p.master_seed, p.n_boot);
  st::CellInfo cell;

  SECTION("RMS at ci_level 0.90 and 0.95") {
    const double a[] = {4, 9, 1, 16, 25, 0, 36, 9, 4, 49, 1, 16};
    const std::int64_t b[] = {2, 3, 1, 4, 5, 1, 4, 3, 2, 5, 1, 4};
    std::vector<st::RunMetric> runs(12);
    for (std::size_t r = 0; r < 12; ++r) {
      runs[r].run = static_cast<std::int64_t>(r);
      runs[r].a = a[r];
      runs[r].b = static_cast<double>(b[r]);
      runs[r].n = b[r];
      runs[r].n_targets = b[r];
    }
    st::RowSpec spec;
    spec.e = 10;
    spec.form = st::Form::kRms;
    p.ci_level = 0.90;  // (1 - 0.9) / 2 is 1 ulp below 0.05: the exact EQ-11-043 ranks are 500 and 9500
    const st::MetricRow r90 = st::desc_row(cell, spec, runs, p, cache);
    REQUIRE(r90.method == st::CiMethod::kBootPct);
    CHECK(*r90.estimate == 2.2038926600773587);
    CHECK(*r90.ci_lo == 1.778001778002667);
    CHECK(*r90.ci_hi == 2.518226243734694);
    CHECK(*r90.ci_level == 0.90);
    CHECK(r90.n_runs == 12);
    CHECK(r90.n_targets == 35);
    CHECK(r90.n_samples == 35);
    p.ci_level = 0.95;
    const st::MetricRow r95 = st::desc_row(cell, spec, runs, p, cache);
    CHECK(*r95.ci_lo == 1.70293863659264);
    CHECK(*r95.ci_hi == 2.57390753524675);
  }

  SECTION("QUANT p = 0.5, and p = 0.95 with too few values") {
    const std::vector<std::vector<double>> s{{1, 4, 9}, {2, 2},  {0, 5, 7, 8}, {3},
                                             {6, 6, 10}, {1, 2}, {4, 11},      {0, 3, 3}};
    std::vector<st::RunMetric> runs(8);
    for (std::size_t r = 0; r < 8; ++r) {
      runs[r].run = static_cast<std::int64_t>(r);
      runs[r].samples = s[r];
      runs[r].n = static_cast<std::int64_t>(s[r].size());
      runs[r].n_targets = 3;
    }
    st::RowSpec spec;
    spec.e = 29;
    spec.form = st::Form::kQuant;
    spec.p = 0.5;
    const st::MetricRow row = st::desc_row(cell, spec, runs, p, cache);
    REQUIRE(row.method == st::CiMethod::kBootPct);
    CHECK(*row.estimate == 3.0);
    CHECK(*row.ci_lo == 2.0);
    CHECK(*row.ci_hi == 6.0);
    CHECK(row.n_targets == 24);
    CHECK(row.n_samples == 20);
    // All 20 values lie below the 0.95 quantile with probability 0.95^20 = 0.36 > 0.025 (EQ-11-058).
    spec.p = 0.95;
    const st::MetricRow high = st::desc_row(cell, spec, runs, p, cache);
    CHECK(*high.estimate == 10.0);
    CHECK(high.method == st::CiMethod::kNone);
    CHECK_FALSE(high.ci_lo.has_value());
    CHECK_FALSE(high.ci_level.has_value());
    CHECK_FALSE(high.warnings.boot_undef);
  }

  SECTION("failure shares with few runs, few failures or few targets without one (EQ-11-058, EQ-11-044)") {
    const auto counts = [&](std::int64_t e, std::int64_t n, const std::vector<std::int64_t>& x, double level = 0.95) {
      std::vector<st::RunMetric> runs(x.size());
      for (std::size_t r = 0; r < x.size(); ++r) {
        runs[r].run = static_cast<std::int64_t>(r);
        runs[r].a = static_cast<double>(x[r]);
        runs[r].b = static_cast<double>(n);
        runs[r].n = n;
        runs[r].n_targets = n;
      }
      st::RowSpec spec;
      spec.e = e;
      st::StatParams q = p;
      q.ci_level = level;
      return st::desc_row(cell, spec, runs, q, cache);
    };
    struct Case {
      st::MetricRow row;
      st::CiMethod method;
      double estimate, lo, hi;
      double level = 0.95;
    };
    std::vector<std::int64_t> three(30, 0);
    three[4] = three[11] = three[25] = 1;
    const std::vector<std::int64_t> ten{2, 1, 3, 2, 0, 4, 2, 1, 3, 2};
    std::vector<std::int64_t> thirty;
    for (int i = 0; i < 3; ++i) thirty.insert(thirty.end(), ten.begin(), ten.end());
    std::vector<std::int64_t> one_less(30, 1);
    one_less[7] = 0;
    std::vector<std::int64_t> one_more(30, 39);
    one_more[7] = 40;
    const Case cases[] = {
        {counts(1, 100, std::vector<std::int64_t>(30, 0)), st::CiMethod::kDecMax, 0.0, 0.0, 0.0012288708038255115},
        {counts(1, 100, three), st::CiMethod::kDecMax, 0.001, 0.0, 0.0029196164652532663},
        // 20 failures, but in three of twelve runs: 3.1 effective failures.
        {counts(3, 40, {0, 0, 9, 0, 0, 0, 7, 0, 0, 0, 0, 4}), st::CiMethod::kDecMax, 20.0 / 480.0, 0.0,
         0.1326551412218244},
        // Two targets of 480 without the counted property.
        {counts(7, 40, {40, 40, 39, 40, 40, 40, 40, 40, 39, 40, 40, 40}), st::CiMethod::kDecMax, 478.0 / 480.0,
         0.98503026071225, 1.0},
        // The bootstrap limits stand alone from 30 runs and 30 effective failures on.
        {counts(1, 40, ten), st::CiMethod::kDecMax, 0.05, 0.03080524114326594, 0.07616697275514255},
        {counts(1, 40, thirty), st::CiMethod::kBootPct, 0.05, 49.0 / 1200.0, 72.0 / 1200.0},
        {counts(1, 40, std::vector<std::int64_t>(30, 1)), st::CiMethod::kBootPct, 0.025, 0.025, 0.025},
        {counts(1, 40, one_less), st::CiMethod::kDecMax, 29.0 / 1200.0, 0.01624315265982963, 0.034524033115088705},
        {counts(1, 40, std::vector<std::int64_t>(29, 2)), st::CiMethod::kDecMax, 0.05, 0.03818278041017018,
         0.06416009262663691},
        // 30 and 29 effective targets without the counted property.
        {counts(7, 40, std::vector<std::int64_t>(30, 39)), st::CiMethod::kBootPct, 0.975, 0.975, 0.975},
        {counts(7, 40, one_more), st::CiMethod::kDecMax, 1171.0 / 1200.0, 0.9654759668849113, 0.9837568473401704},
        {counts(1, 100, std::vector<std::int64_t>(30, 0), 0.90), st::CiMethod::kDecMax, 0.0, 0.0, 0.0009980790119965867,
         0.90}};
    for (const Case& c : cases) {
      CAPTURE(c.estimate);
      REQUIRE(c.row.method == c.method);
      CHECK(*c.row.estimate == c.estimate);
      CHECK(std::fabs(*c.row.ci_lo - c.lo) <= 1e-10);   // tolerance of REQ-EVL-018
      CHECK(std::fabs(*c.row.ci_hi - c.hi) <= 1e-10);
      CHECK(*c.row.ci_level == c.level);
    }
  }

  SECTION("MEAN with a run without y") {
    const std::optional<double> y[] = {0.5, 1.25, std::nullopt, 2.0, 0.75, 1.5, 3.0, 0.25, 1.0};
    std::vector<st::RunMetric> runs(9);
    for (std::size_t r = 0; r < 9; ++r) {
      runs[r].run = static_cast<std::int64_t>(r);
      runs[r].has_y = y[r].has_value();
      runs[r].y = y[r].value_or(0.0);
      runs[r].n = 2;
      runs[r].n_targets = 2;
    }
    st::RowSpec spec;
    spec.e = 8;
    spec.form = st::Form::kMean;
    const st::MetricRow row = st::desc_row(cell, spec, runs, p, cache);
    REQUIRE(row.method == st::CiMethod::kBootPct);
    CHECK(*row.estimate == 1.28125);
    CHECK(*row.ci_lo == 0.75);
    CHECK(*row.ci_hi == 1.875);
    CHECK(row.n_runs == 8);
    CHECK(row.n_targets == 16);
  }
}

TEST_CASE("REQ-EVL-026: rows do not depend on the order the run summaries were read", "[eval_stats][rows]") {
  // DESC and KM / AJ rows take the runs in ascending run number (the aggregator sorts them, CH12 12.10.4) and reject
  // any other order; decide_cell and pair_row sort their inputs themselves. Each shuffle uses a fresh index cache.
  sim::rng::Stream rs(42);
  std::vector<std::vector<double>> samples(30);
  std::vector<st::RunMetric> runs(30);
  for (std::int64_t r = 0; r < 30; ++r) {
    auto& s = samples[static_cast<std::size_t>(r)];
    for (int k = 0; k < 7; ++k) s.push_back(rs.uniform(-5.0, 5.0));
    std::sort(s.begin(), s.end());
    auto& m = runs[static_cast<std::size_t>(r)];
    m.run = r;
    m.a = rs.uniform(0.0, 3.0);
    m.b = 3.0;
    m.samples = s;
    m.n = 7;
    m.n_targets = 3;
  }
  st::StatParams p;
  p.master_seed = 99;
  p.n_boot = 999;  // the smallest allowed value keeps the repeated bootstraps fast
  st::CellInfo cell;
  st::RowSpec ratio;
  ratio.e = 10;
  ratio.form = st::Form::kRms;
  st::RowSpec quant;
  quant.e = 28;
  quant.form = st::Form::kQuant;
  quant.p = 0.95;
  std::vector<st::DecisionRun> dec;
  std::vector<st::CellRun> pa;
  std::vector<st::CellRun> pb;
  for (std::int64_t r = 0; r < 30; ++r) {
    dec.push_back({r, st::RunStatus::kOk, r % 3, 3, 3});
    st::RunMetric mb = runs[static_cast<std::size_t>(r)];
    mb.a = mb.a * 0.5;
    pa.push_back({st::RunStatus::kOk, 3, runs[static_cast<std::size_t>(r)]});
    pb.push_back({st::RunStatus::kOk, 3, mb});
  }
  dec[4].status = st::RunStatus::kAbortPlugin;
  st::PairSpec pair;
  pair.e = 10;
  pair.form = st::Form::kRms;
  std::vector<st::RunSurvival> surv(30);
  for (std::int64_t r = 0; r < 30; ++r) {
    surv[static_cast<std::size_t>(r)].run = r;
    surv[static_cast<std::size_t>(r)].samples = {{(r % 7 + 1) * 1'000'000, r % 2 == 0, 1}};
    surv[static_cast<std::size_t>(r)].n_targets = 1;
  }
  st::SurvivalSpec km;
  km.e = 101;
  km.tau_us = 4'000'000;

  st::IndexCache c0(p.master_seed, p.n_boot);
  const st::MetricRow r0 = st::desc_row(cell, ratio, runs, p, c0);
  const st::MetricRow q0 = st::desc_row(cell, quant, runs, p, c0);
  const st::CellDecision d0 = st::decide_cell(1, dec, 0.025, 0.04, p, c0);
  const st::PairRow pr0 = st::pair_row(pair, pa, pb, p, c0);
  int rejected = 0;
  for (int shuffle = 0; shuffle < 20; ++shuffle) {
    std::vector<std::size_t> perm(30);
    for (std::size_t i = 0; i < perm.size(); ++i) perm[i] = i;
    for (std::size_t i = perm.size() - 1; i > 0; --i) {
      std::swap(perm[i], perm[static_cast<std::size_t>(rs.uniform_int(0, static_cast<std::int64_t>(i)))]);
    }
    std::vector<st::RunMetric> v;
    std::vector<st::DecisionRun> dv;
    std::vector<st::CellRun> av;
    std::vector<st::CellRun> bv;
    std::vector<st::RunSurvival> sv;
    for (const std::size_t i : perm) {
      v.push_back(runs[i]);
      dv.push_back(dec[i]);
      av.push_back(pa[i]);
      bv.push_back(pb[i]);
      sv.push_back(surv[i]);
    }
    std::reverse(bv.begin(), bv.end());  // the other cell in yet another order
    st::IndexCache c(p.master_seed, p.n_boot);
    try {
      (void)st::desc_row(cell, ratio, v, p, c);
    } catch (const st::StatsError& e) {
      CHECK(std::string(e.rule) == "STAT_RUN_ORDER");
      ++rejected;
    }
    CHECK_THROWS_AS(st::survival_row(cell, km, sv, p, c), st::StatsError);
    const st::CellDecision d1 = st::decide_cell(1, dv, 0.025, 0.04, p, c);
    CHECK(same_bits(d1.ci_lo, d0.ci_lo));
    CHECK(same_bits(d1.ci_hi, d0.ci_hi));
    CHECK(same_bits(*d1.estimate, *d0.estimate));
    CHECK(d1.decision == d0.decision);
    const st::PairRow pr1 = st::pair_row(pair, av, bv, p, c);
    CHECK(same_bits(*pr1.diff, *pr0.diff));
    CHECK(same_bits(*pr1.ci_lo, *pr0.ci_lo));
    CHECK(same_bits(*pr1.ci_hi, *pr0.ci_hi));
    CHECK(same_bits(*pr1.r_ab, *pr0.r_ab));
    std::sort(v.begin(), v.end(), [](const st::RunMetric& l, const st::RunMetric& r) { return l.run < r.run; });
    const st::MetricRow r1 = st::desc_row(cell, ratio, v, p, c);
    const st::MetricRow q1 = st::desc_row(cell, quant, v, p, c);
    CHECK(same_bits(*r1.estimate, *r0.estimate));
    CHECK(same_bits(*r1.ci_lo, *r0.ci_lo));
    CHECK(same_bits(*r1.ci_hi, *r0.ci_hi));
    CHECK(same_bits(*q1.estimate, *q0.estimate));
    CHECK(same_bits(*q1.ci_lo, *q0.ci_lo));
    CHECK(same_bits(*q1.ci_hi, *q0.ci_hi));
  }
  CHECK(rejected == 20);
}
