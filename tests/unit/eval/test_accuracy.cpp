// SPDX-License-Identifier: MIT
// tests/unit/eval/test_accuracy.cpp: TV-EVL-005 (update-sample RMSE), TV-EVL-006 (NEES), TV-EVL-014 (Blair cost),
// TV-EVL-016 (completeness), TV-EVL-019 (run ratios and mission metrics), TV-EVL-020 (grid RMSE, maneuver detection
// delay), CH11 11.13.1. The run sums go through build_summary; the cell values are the sums over runs (EQ-11-040).

#include <cmath>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "eval/accuracy.hpp"
#include "eval/summary.hpp"

using Catch::Matchers::WithinRel;
using namespace sim;
using namespace sim::eval;
namespace rec = sim::core::records;

namespace {

double sqn(const Vec<3>& v) { return sq_norm(v); }

const rec::EvalMetricRec& row(const SummaryOut& s, std::uint32_t e) {
  for (const rec::EvalMetricRec& r : s.rows)
    if (r.e == e) return r;
  FAIL("row " << e << " missing");
  return s.rows.front();
}

// Sum of a / b of metric e over runs (EQ-11-040 RATIO, RMS).
std::pair<double, double> cell(const std::vector<SummaryOut>& runs, std::uint32_t e) {
  double a = 0.0, b = 0.0;
  for (const SummaryOut& s : runs) {
    a += row(s, e).a.value_or(0.0);
    b += row(s, e).b.value_or(0.0);
  }
  return {a, b};
}
double rms(const std::vector<SummaryOut>& runs, std::uint32_t e) {
  const auto [a, b] = cell(runs, e);
  return std::sqrt(a / b);
}

TargetResult target(world::TargetId id, rec::EvalState st, rec::Cause cause = rec::Cause::NONE) {
  TargetResult t{};
  t.target_id = id;
  t.cls = rec::TargetClass::AIRCRAFT;
  t.state = st;
  t.cause = cause;
  return t;
}

}  // namespace

TEST_CASE("TV-EVL-005 update-sample accuracy", "[TV][EVL][acc][TST-EVL-013]") {
  struct S {
    int run;
    world::TargetId tgt;
    double t_s;
    Vec<3> ep, ev, ea;
    double adag;
  };
  const std::vector<S> samples = {
      {0, 1, 10.0, {{30, -40, 0}}, {{2, 1, -2}}, {{1, 0, 0}}, 0.2},
      {0, 1, 11.0, {{60, 80, 0}}, {{-3, 4, 0}}, {{-2, 2, 1}}, 6.0},
      {0, 1, 12.0, {{-10, 0, 10}}, {{1, 1, 1}}, {{0, 0, 0.5}}, 2.0},
      {0, 2, 10.5, {{100, 0, 0}}, {{5, 0, 0}}, {{0, 0, 0}}, 0.0},
      {0, 2, 11.5, {{0, 120, 50}}, {{0, 12, 5}}, {{3, 0, 4}}, 8.0},
      {0, 3, 10.2, {{20, 20, 10}}, {{1, 2, 2}}, {{0.5, 0.5, 0}}, 0.5},
      {1, 1, 10.0, {{10, 0, 0}}, {{1, 0, 0}}, {{0, 1, 0}}, 0.1},
      {1, 2, 10.5, {{0, 0, 40}}, {{0, 0, 3}}, {{0, 0, 2}}, 1.5},
  };
  const double thr[2] = {5.0, 1.0};
  // Target rows per (run, target): run 0 target 2 failed by F1 at 11.0 s; t_in = 0, t_conf = 0.5 s.
  const auto results = [&](const std::set<std::pair<int, world::TargetId>>& failed) {
    std::map<std::pair<int, world::TargetId>, std::vector<UpdateSample>> by;
    for (const S& s : samples) {
      UpdateSample u{};
      u.t_l = static_cast<Time>(std::llround(s.t_s * 1e6));
      u.proc_us = u.t_l + 1000;
      u.e_p = s.ep;
      u.e_v = s.ev;
      u.e_a = s.ea;
      for (int k = 0; k < 2; ++k) u.man[static_cast<std::size_t>(k)] = s.adag > thr[k];
      by[{s.run, s.tgt}].push_back(u);
    }
    std::vector<std::vector<TargetResult>> runs(2);
    for (int r = 0; r < 2; ++r) {
      for (world::TargetId i = 1; i <= 3; ++i) {
        const bool f = failed.count({r, i}) != 0;
        TargetResult t = target(i, f ? rec::EvalState::FAILED : rec::EvalState::CENSORED,
                                f ? rec::Cause::F1 : rec::Cause::NONE);
        t.t_in_us = 0;
        t.t_evt_us = f ? 11'000'000 : 100'000'000;
        if (const auto it = by.find({r, i}); it != by.end())
          add_update_samples(t.acc, it->second, 0, t.t_evt_us, 500'000, 2);
        runs[static_cast<std::size_t>(r)].push_back(t);
      }
    }
    return runs;
  };
  const auto summaries = [&](const std::vector<std::vector<TargetResult>>& runs, AccSampleSet set) {
    EvaluatorConfig cfg{};
    cfg.acc_sample_set = set;
    std::vector<SummaryOut> out;
    for (const auto& r : runs) out.push_back(build_summary(r, RtValues{}, RunTotals{}, cfg));
    return out;
  };
  const auto policy_a = results({{0, 2}});
  struct Expect {
    AccSampleSet set;
    double n, pos, vel, acc, man0, noman0, man1, noman1;
    double n_man0, n_noman0, n_man1, n_noman1;
  };
  const std::vector<Expect> exp = {
      {AccSampleSet::MAINTAINED, 6, 50.4975246918, 3.0550504633, 1.6201851746, 100.0, 32.5576411922, 62.7162924074,
       34.1565025532, 1, 5, 3, 3},
      {AccSampleSet::PRE_FAILURE, 7, 60.1189297500, 3.4016802571, 1.5000000000, 100.0, 50.4975246918, 62.7162924074,
       58.0947501931, 1, 6, 3, 4},
  };
  for (const Expect& x : exp) {
    CAPTURE(static_cast<int>(x.set));
    const std::vector<SummaryOut> s = summaries(policy_a, x.set);
    CHECK(cell(s, 10).second == x.n);
    CHECK_THAT(rms(s, 10), WithinRel(x.pos, 1e-10));
    CHECK_THAT(rms(s, 11), WithinRel(x.vel, 1e-10));
    CHECK_THAT(rms(s, 82), WithinRel(x.acc, 1e-10));
    CHECK_THAT(rms(s, 12), WithinRel(x.man0, 1e-10));
    CHECK_THAT(rms(s, 13), WithinRel(x.noman0, 1e-10));
    CHECK_THAT(rms(s, 14), WithinRel(x.man1, 1e-10));
    CHECK_THAT(rms(s, 15), WithinRel(x.noman1, 1e-10));
    CHECK(cell(s, 12).second == x.n_man0);
    CHECK(cell(s, 13).second == x.n_noman0);
    CHECK(cell(s, 14).second == x.n_man1);
    CHECK(cell(s, 15).second == x.n_noman1);
  }
  // Common survival set K_A,B (EQ-11-023): policy B also failed run 0 target 3.
  double a = 0.0, b = 0.0, aa = 0.0;
  for (int r = 0; r < 2; ++r)
    for (const TargetResult& t : policy_a[static_cast<std::size_t>(r)]) {
      const bool in_k = t.state == rec::EvalState::CENSORED && !(r == 0 && t.target_id == 3);
      if (!in_k) continue;
      a += t.acc.sse_pos;
      aa += t.acc.sse_acc;
      b += static_cast<double>(t.acc.n_acc);
    }
  CHECK_THAT(std::sqrt(a / b), WithinRel(53.6656314600, 1e-10));
  CHECK_THAT(std::sqrt(aa / b), WithinRel(1.7464249197, 1e-10));
}

TEST_CASE("TV-EVL-006 NEES", "[TV][EVL][acc]") {
  Mat<6, 6> p{};
  const double d[6] = {900, 1600, 400, 4, 4, 9};
  for (int i = 0; i < 6; ++i) p.m[i][i] = d[i];
  p.m[0][1] = p.m[1][0] = 300;
  p.m[3][4] = p.m[4][3] = 1;
  const Nees n = nees(Vec<3>{{30, -40, 10}}, Vec<3>{{2, 1, -2}}, p);
  REQUIRE(n.ok);
  CHECK_THAT(n.eta3, WithinRel(2.9166666667, 1e-10));
  CHECK_THAT(n.eta6, WithinRel(4.4277777778, 1e-10));
  CHECK_THAT(n.eta3 / 3.0, WithinRel(0.9722222222, 1e-10));
  CHECK_THAT(n.eta6 / 6.0, WithinRel(0.7379629630, 1e-10));
  Mat<6, 6> bad = p;   // not positive definite: W-NEESPD, no sample
  bad.m[2][2] = -1.0;
  CHECK_FALSE(nees(Vec<3>{{30, -40, 10}}, Vec<3>{{2, 1, -2}}, bad).ok);
}

TEST_CASE("TV-EVL-014 Blair cost and sample period", "[TV][EVL][cost][TST-EVL-023]") {
  const double e_d = 1.0e6 * 93.6e-6;   // P_t tau_e(w), EQ-06-076
  const auto run = [&](Time h_s, const std::vector<std::pair<int, int>>& looks) {   // (count, k)
    double energy = 0.0;
    Time dwell_us = 0;
    std::int64_t n = 0;
    for (const auto& [count, k] : looks)
      for (int j = 0; j < count; ++j) {
        energy = energy + static_cast<double>(k) * e_d;
        dwell_us += k * Time{1000};
        ++n;
      }
    return cost_terms(h_s * 1'000'000, n, energy, to_seconds(dwell_us), 1000.0, 100000.0);
  };
  const CostTerms a = run(165, {{3, 1}, {100, 1}, {60, 2}});
  REQUIRE(a.has_cost);
  CHECK_THAT(a.e_bar_jps, WithinRel(126.5018181818, 1e-10));
  CHECK_THAT(a.t_bar, WithinRel(1.3515151515e-3, 1e-10));
  CHECK_THAT(a.c1, WithinRel(127.8533333333, 1e-10));
  CHECK_THAT(a.c2, WithinRel(261.6533333333, 1e-10));
  CHECK_THAT(a.t_samp_s, WithinRel(1.0122699387, 1e-10));
  const CostTerms b = run(150, {{2, 1}, {125, 1}});
  CHECK_THAT(b.e_bar_jps, WithinRel(79.2480000000, 1e-10));
  CHECK_THAT(b.t_bar, WithinRel(8.4666666667e-4, 1e-10));
  CHECK_THAT(b.c1, WithinRel(80.0946666667, 1e-10));
  CHECK_THAT(b.c2, WithinRel(163.9146666667, 1e-10));

  const std::vector<double> c1 = {100, 110, 90, 120, 130, 95};
  std::vector<TargetResult> targets;
  for (std::size_t i = 0; i < c1.size(); ++i) {
    auto t = target(static_cast<world::TargetId>(i + 1), rec::EvalState::CENSORED);
    t.weight = i == 0 ? 2.0 : 1.0;
    const double period = static_cast<double>(i + 1);
    const double fraction = 0.001 * period;
    t.cost = {true, c1[i] - period, fraction, c1[i], c1[i] + 99.0 * period, true, period};
    targets.push_back(t);
  }
  const auto check_mean = [](const SummaryOut& summary, std::uint32_t e, double mean, std::int64_t count) {
    CAPTURE(e);
    const auto& r = row(summary, e);
    REQUIRE(r.a);
    REQUIRE(r.b);
    CHECK(r.n == count);
    CHECK(*r.b == static_cast<double>(count));
    CHECK_THAT(*r.a / *r.b, WithinRel(mean, 1e-10));
  };
  const auto summary = build_summary(targets, RtValues{}, RunTotals{}, EvaluatorConfig{});
  check_mean(summary, 46, 104.0, 6);
  check_mean(summary, 47, 0.0035, 6);
  check_mean(summary, 48, 107.5, 6);
  check_mean(summary, 49, 454.0, 6);
  check_mean(summary, 50, 3.5, 6);

  // A seventh target with exposure but no looks contributes zero cost and no sampling period.
  auto idle = target(7, rec::EvalState::CENSORED);
  idle.weight = 3.0;
  idle.cost = cost_terms(1'000'000, 0, 0.0, 0.0, 1000.0, 100000.0);
  targets.push_back(idle);
  const auto with_idle = build_summary(targets, RtValues{}, RunTotals{}, EvaluatorConfig{});
  check_mean(with_idle, 48, 645.0 / 7.0, 7);
  check_mean(with_idle, 50, 3.5, 6);
}

TEST_CASE("TV-EVL-016 track completeness and re-acquisition", "[TV][EVL][cap][TST-EVL-016]") {
  CHECK_THAT(completeness(1'000'000, 101'000'000, 1'302'000, 60'000'000), WithinRel(0.58698, 1e-12));
  CHECK_THAT(completeness(1'000'000, 101'000'000, 1'302'000, 60'001'000), WithinRel(58699.0 / 100000.0, 1e-12));
  const std::vector<Interval> ivs = {{1'302'000, 60'001'000}, {62'000'000, 180'000'000}};
  CHECK_THAT(completeness_any(1'000'000, 101'000'000, ivs), WithinRel(97699.0 / 100000.0, 1e-12));
}

TEST_CASE("TV-EVL-019 run ratios and mission metrics over three runs", "[TV][EVL][cap][TST-EVL-016]") {
  using St = rec::EvalState;
  using C = rec::Cause;
  struct Row {
    St st;
    C cause;
    double w;
    Time t_in, t_out, t_conf, t_evt;
    std::int32_t n_dl;
    rec::Sub sub;
  };
  const std::vector<std::vector<Row>> table = {
      {{St::CENSORED, C::NONE, 1, 1'000'000, 101'000'000, 1'302'000, 101'000'000, 0, rec::Sub::SCENARIO_END},
       {St::FAILED, C::F1, 2, 1'000'000, 101'000'000, 1'302'000, 60'000'000, 0, rec::Sub::GRID},
       {St::FAILED, C::F0, 1, 2'000'000, 30'000'000, -1, 2'201'000, 0, rec::Sub::NOT_CONFIRMED}},
      {{St::CENSORED, C::NONE, 1, 0, 50'000'000, 201'000, 50'000'000, 2, rec::Sub::COVERAGE},
       {St::FAILED, C::F2B, 2, 0, 100'000'000, 201'000, 60'001'000, 0, rec::Sub::NO_UPDATE},
       {St::EXCLUDED, C::NONE, 1, 0, 150'000, -1, 150'000, 0, rec::Sub::SHORT}},
      {{St::FAILED, C::F3, 1, 0, 40'000'000, 301'000, 20'000'000, 0, rec::Sub::SHED},
       {St::CENSORED, C::NONE, 2, 0, 80'000'000, 201'000, 70'000'000, 0, rec::Sub::COVEXIT_PRED},
       {St::FAILED, C::F2A, 1, 5'000'000, 65'000'000, 5'201'000, 60'001'000, 0, rec::Sub::EXISTENCE}},
  };
  const std::vector<double> tc_expect = {49849.0 / 50000, 29349.0 / 50000, 0.0,      49799.0 / 50000,
                                         299.0 / 500,     19699.0 / 40000, 69799.0 / 80000, 137.0 / 150};
  std::vector<SummaryOut> runs;
  std::vector<double> tcs;
  for (const std::vector<Row>& run : table) {
    std::vector<TargetResult> rows;
    world::TargetId id = 0;
    for (const Row& r : run) {
      TargetResult t = target(id++, r.st, r.cause);
      t.weight = r.w;
      t.t_in_us = r.t_in;
      t.t_out_g_us = r.t_out;
      t.t_conf_us = r.t_conf;
      t.t_evt_us = r.t_evt;
      t.n_dl_miss = r.n_dl;
      t.sub = r.sub;
      if (r.t_conf >= 0) t.primary_track_id = 1;
      t.tc = r.t_conf >= 0 ? completeness(r.t_in, r.t_out, r.t_conf, r.t_evt) : 0.0;
      if (r.sub == rec::Sub::COVEXIT_PRED) t.covexit_residual_us = r.t_out - r.t_evt;
      if (r.st != St::EXCLUDED) tcs.push_back(t.tc);
      rows.push_back(t);
    }
    runs.push_back(build_summary(rows, RtValues{}, RunTotals{}, EvaluatorConfig{}));
  }
  REQUIRE(tcs.size() == tc_expect.size());
  for (std::size_t k = 0; k < tcs.size(); ++k) CHECK_THAT(tcs[k], WithinRel(tc_expect[k], 1e-12));
  CHECK(cell(runs, 1) == std::pair<double, double>{5.0, 8.0});   // F = 5/8
  for (std::uint32_t e = 2; e <= 6; ++e) CHECK(cell(runs, e) == std::pair<double, double>{1.0, 8.0});
  CHECK(cell(runs, 7) == std::pair<double, double>{2.0, 8.0});   // TSR-DL = 1/4
  CHECK(cell(runs, 63) == std::pair<double, double>{1.0, 8.0});  // COVEXIT_PRED ratio
  // TSR + sum of the cause ratios = 1 exactly in integer numerators: 3 + 5 = 8.
  CHECK(cell(runs, 2).first + cell(runs, 3).first + cell(runs, 4).first + cell(runs, 5).first +
            cell(runs, 6).first ==
        cell(runs, 1).first);
  const double sw[3] = {1.0, 1.0, 2.0};
  double sw_sum = 0.0;
  for (std::size_t r = 0; r < 3; ++r) {
    CHECK(*row(runs[r], 8).y == sw[r]);
    sw_sum += *row(runs[r], 8).y;
  }
  CHECK_THAT(sw_sum / 3.0, WithinRel(4.0 / 3.0, 1e-12));
  const auto [tc_a, tc_b] = cell(runs, 9);
  CHECK_THAT(tc_a / tc_b, WithinRel(6547483.0 / 9600000.0, 1e-12));
  CHECK(*row(runs[0], 1).a == 2.0);
  CHECK(*row(runs[0], 1).b == 3.0);
  CHECK(*row(runs[1], 1).a == 1.0);
  CHECK(*row(runs[1], 1).b == 2.0);
  CHECK(*row(runs[2], 1).a == 2.0);
  CHECK(*row(runs[2], 1).b == 3.0);
  const auto [ra, rb] = cell(runs, 73);
  CHECK(ra == 10'000'000.0);
  CHECK(rb == 558'000'000.0);
  CHECK_THAT(ra / rb, WithinRel(5.0 / 279.0, 1e-12));
}

TEST_CASE("TV-EVL-020 grid-instant accuracy and maneuver detection delay", "[TV][EVL][acc][TST-EVL-013]") {
  struct G {
    double t_s;
    Vec<3> ep, ev, adag, ahat;
  };
  const auto sample = [](const G& g) {
    GridSample s{};
    s.t = static_cast<Time>(std::llround(g.t_s * 1e6));
    s.track = 1;
    s.e2_pos = sqn(g.ep);
    s.e2_vel = sqn(g.ev);
    s.e2_acc = sqn(Vec<3>{{g.ahat.v[0] - g.adag.v[0], g.ahat.v[1] - g.adag.v[1], g.ahat.v[2] - g.adag.v[2]}});
    s.a_hat_norm = std::sqrt(sqn(g.ahat));
    s.kappa1 = std::sqrt(sqn(g.adag)) > 5.0;
    return s;
  };
  const std::vector<std::vector<G>> tg = {
      {{10.00, {{30, 40, 0}}, {{1, 0, 0}}, {{2, 0, 0}}, {{0.5, 0, 0}}},
       {10.05, {{0, 60, 0}}, {{0, 2, 0}}, {{6, 0, 0}}, {{1, 0, 0}}},
       {10.10, {{0, 0, 80}}, {{0, 0, 3}}, {{7, 0, 0}}, {{4, 0, 0}}},
       {10.15, {{60, 80, 0}}, {{0, 4, 0}}, {{7, 0, 0}}, {{6.5, 0, 0}}},
       {10.20, {{10, 0, 0}}, {{1, 1, 0}}, {{3, 0, 0}}, {{6, 0, 0}}}},
      {{20.00, {{100, 0, 0}}, {{5, 0, 0}}, {{0, 0, 0}}, {{0, 0, 0}}},
       {20.05, {{0, 0, 0}}, {{0, 0, 0}}, {{0, 8, 0}}, {{0, 1, 0}}}},
      {{5.00, {{20, 0, 0}}, {{2, 0, 0}}, {{0, 0, 0}}, {{0, 0, 0}}},
       {5.05, {{0, 20, 0}}, {{2, 0, 0}}, {{0, 0, 0}}, {{0, 0, 0}}},
       {5.10, {{0, 0, 20}}, {{2, 0, 0}}, {{0, 0, 0}}, {{0, 0, 0}}}},
  };
  const double mse[3][3] = {{4520, 6.4, 9.1}, {5000, 12.5, 24.5}, {400, 4, 0}};
  std::vector<TargetResult> results;
  for (std::size_t k = 0; k < tg.size(); ++k) {
    std::vector<GridSample> s;
    for (const G& g : tg[k]) s.push_back(sample(g));
    TargetResult t = target(static_cast<world::TargetId>(k + 1), rec::EvalState::CENSORED);
    t.t_in_us = 0;
    const std::vector<GridSample> kept = add_grid_samples(t.acc, s, s.front().t, s.back().t + 1, 5.0);
    CHECK(kept.size() == s.size());
    const double n = static_cast<double>(t.acc.n_grid);
    CHECK_THAT(t.acc.sse_pos_grid / n, WithinRel(mse[k][0], 1e-10));
    CHECK_THAT(t.acc.sse_vel_grid / n, WithinRel(mse[k][1], 1e-10));
    if (mse[k][2] != 0.0) CHECK_THAT(t.acc.sse_acc_grid / n, WithinRel(mse[k][2], 1e-10));
    else CHECK(t.acc.sse_acc_grid == 0.0);
    results.push_back(t);
  }
  CHECK(results[0].acc.n_man_on == 1);
  CHECK(results[0].acc.n_man_undet == 0);
  CHECK(results[0].acc.sum_lambda_man == 100'000);
  CHECK(results[1].acc.n_man_on == 1);
  CHECK(results[1].acc.n_man_undet == 1);
  const std::vector<TargetResult> run0 = {results[0], results[1]};
  const std::vector<TargetResult> run1 = {results[2]};
  const std::vector<SummaryOut> s = {build_summary(run0, RtValues{}, RunTotals{}, EvaluatorConfig{}),
                                     build_summary(run1, RtValues{}, RunTotals{}, EvaluatorConfig{})};
  CHECK(*row(s[0], 64).a == 9520.0);
  CHECK(*row(s[0], 64).b == 2.0);
  CHECK(*row(s[1], 64).a == 400.0);
  CHECK(*row(s[1], 64).b == 1.0);
  CHECK_THAT(rms(s, 64), WithinRel(57.5036230743, 1e-10));
  CHECK_THAT(rms(s, 65), WithinRel(2.7628487713, 1e-10));
  CHECK_THAT(rms(s, 66), WithinRel(3.3466401061, 1e-10));
  const auto [la, lb] = cell(s, 67);
  CHECK(la / lb == 100'000.0);
  // N_MAN_UNDETECTED (count row) of run 0.
  bool found = false;
  for (std::size_t k = 0; k < s[0].rows.size(); ++k)
    if (s[0].rows[k].metric == "N_MAN_UNDETECTED") {
      found = true;
      CHECK(s[0].rows[k].n == 1);
    }
  CHECK(found);
}
