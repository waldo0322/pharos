// SPDX-License-Identifier: MIT
// Clopper-Pearson limits and failure-fraction decisions: TV-EVL-007 (REQ-EVL-017), TV-EVL-008 (thresholds and
// operating characteristics), TV-EVL-012 decision bounds, TV-EVL-025 (abort imputation and the empty cell), and the
// INVALID and injected-stop cases of REQ-EVL-018, and the decision cases of the bootstrap term, the W-BOOTUNDEF
// fallback, a stopped run in a multi-target cell, the n' knife edge and the domain errors.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <vector>

#include "eval/stats/decision.hpp"
#include "vvstat/vvstat.hpp"

namespace st = sim::eval::stats;
namespace vv = sim::test::vvstat;

namespace {

struct CpRow {
  std::int64_t x;
  std::int64_t n;
  double a;
  double u_table;  // TV-EVL-007, 10 decimals
  double l_table;
  double u_beta;   // Beta^{-1}(1 - a; x + 1, n - x), 40-digit mpmath value rounded to binary64
  double l_beta;   // Beta^{-1}(a; x, n - x + 1)
};

// TV-EVL-007 table; beta quantiles computed for this test with mpmath (betainc root, 40 digits).
const CpRow kCp[] = {
    {0, 50, 0.05, 0.0581550791, 0.0, 0.058155079116972267923, 0.0},
    {0, 74, 0.05, 0.0396743839, 0.0, 0.03967438387031346252, 0.0},
    {0, 91, 0.025, 0.0397264977, 0.0, 0.039726497691849596784, 0.0},
    {3, 200, 0.05, 0.0383097085, 0.0041006133, 0.038309708498569346949, 0.0041006133350699120435},
    {3, 200, 0.025, 0.0432082819, 0.0031041076, 0.043208281917712609882, 0.0031041076215535096283},
    {2, 200, 0.025, 0.0356546684, 0.0012133490, 0.035654668397239780222, 0.0012133490137360304549},
    {29, 1000, 0.05, 0.0393318759, 0.0208219917, 0.039331875918747404695, 0.020821991694032944307},
    {26, 1000, 0.025, 0.0378651225, 0.0170527863, 0.037865122478921444405, 0.017052786345629423212},
    {27, 1000, 0.025, 0.0390417468, 0.0178669059, 0.039041746805970161548, 0.01786690592524968907},
    {8, 200, 0.025, 0.0772919682, 0.0174248090, 0.077291968226016092688, 0.01742480899448059767},
    {40, 1000, 0.025, 0.0540726968, 0.0287276253, 0.054072696819368486284, 0.028727625285890790341},
    {15, 200, 0.025, 0.1206842254, 0.0425828037, 0.12068422539966130451, 0.04258280373709265066},
    {16, 200, 0.025, 0.1266648560, 0.0464176084, 0.12666485602208168106, 0.046417608399822565332},
    {56, 1000, 0.025, 0.0721077463, 0.0425755497, 0.072107746283252748448, 0.042575549686617179228},
    {57, 1000, 0.025, 0.0732227295, 0.0434535819, 0.073222729460662269723, 0.043453581936958596198},
};

std::int64_t max_pass(std::int64_t n, double a) {
  std::int64_t best = -1;
  for (std::int64_t x = 0; x <= n && st::cp_upper(x, n, a) <= 0.04; ++x) best = x;
  return best;
}
std::int64_t min_fail(std::int64_t n, double a) {
  for (std::int64_t x = 0; x <= n; ++x) {
    if (st::cp_lower(x, n, a) > 0.04) return x;
  }
  return -1;
}

std::vector<st::DecisionRun> single_target_cell(std::int64_t ok_runs, std::int64_t failures, std::int64_t stopped) {
  std::vector<st::DecisionRun> v;
  std::int64_t run = 0;
  for (std::int64_t i = 0; i < ok_runs; ++i, ++run) v.push_back({run, st::RunStatus::kOk, i < failures ? 1 : 0, 1, 1});
  for (std::int64_t i = 0; i < stopped; ++i, ++run) v.push_back({run, st::RunStatus::kAbortNumeric, 0, 0, 1});
  return v;
}

}  // namespace

TEST_CASE("TV-EVL-007 Clopper-Pearson limits (REQ-EVL-017)", "[eval_stats][TV-EVL-007][TST-EVL-017]") {
  for (const CpRow& r : kCp) {
    INFO("x = " << r.x << ", n = " << r.n << ", a = " << r.a);
    const double u = st::cp_upper(r.x, r.n, r.a);
    const double l = st::cp_lower(r.x, r.n, r.a);
    CHECK(std::fabs(u - r.u_table) <= 1e-10);
    CHECK(std::fabs(l - r.l_table) <= 1e-10);
    CHECK(u >= r.u_beta - 1e-14);  // conservative against the beta quantile
    CHECK(l <= r.l_beta + 1e-14);
  }
  // Decision thresholds: largest x with U <= 0.04, smallest x with L > 0.04.
  CHECK(max_pass(200, 0.05) == 3);
  CHECK(min_fail(200, 0.05) == 14);
  CHECK(max_pass(1000, 0.05) == 29);
  CHECK(min_fail(1000, 0.05) == 51);
  CHECK(max_pass(200, 0.025) == 2);
  CHECK(min_fail(200, 0.025) == 15);
  CHECK(max_pass(1000, 0.025) == 27);
  CHECK(min_fail(1000, 0.025) == 54);
  CHECK(max_pass(50, 0.05) == -1);  // 50 runs cannot show 4 % (U(0, 50) = 0.0582)
  CHECK(min_fail(50, 0.05) == 5);
  // [INFO] of 11.10.6: zero failures pass from 74 runs (one-sided 95 %) and 91 runs (97.5 %).
  CHECK(st::cp_upper(0, 74, 0.05) <= 0.04);
  CHECK(st::cp_upper(0, 73, 0.05) > 0.04);
  CHECK(st::cp_upper(0, 91, 0.025) <= 0.04);
  CHECK(st::cp_upper(0, 90, 0.025) > 0.04);
}

TEST_CASE("TV-EVL-008 two-stage rule thresholds and operating characteristics (REQ-EVL-018)",
          "[eval_stats][TV-EVL-008]") {
  struct OcRow {
    double f, pass, fail, undecided, extend, runs;
  };
  const OcRow rows[] = {
      {0.005, 1.000000, 0.000000, 0.000000, 0.079839, 263.87}, {0.01, 0.999998, 0.000000, 0.000002, 0.323321, 458.66},
      {0.02, 0.951656, 0.000015, 0.048329, 0.764837, 811.87},  {0.03, 0.350282, 0.001180, 0.648537, 0.939562, 951.65},
      {0.04, 0.028427, 0.030787, 0.940786, 0.972261, 977.81},  {0.05, 0.002525, 0.327035, 0.670440, 0.919529, 935.62},
      {0.06, 0.000401, 0.816277, 0.183322, 0.777319, 821.86},  {0.08, 0.000010, 0.999463, 0.000527, 0.359694, 487.76},
  };
  for (const OcRow& r : rows) {
    INFO("F = " << r.f);
    const vv::TwoStage t = vv::two_stage(r.f);
    CHECK(t.pass1 == 2);
    CHECK(t.fail1 == 15);
    CHECK(t.pass2 == 27);
    CHECK(t.fail2 == 54);
    CHECK(std::fabs(t.p_pass - r.pass) <= 1e-6);
    CHECK(std::fabs(t.p_fail - r.fail) <= 1e-6);
    CHECK(std::fabs(t.p_undecided - r.undecided) <= 1e-6);
    CHECK(std::fabs(t.p_extend - r.extend) <= 1e-6);
    CHECK(std::fabs(t.expected_runs - r.runs) <= 0.005);  // printed with two decimals
  }
  const vv::TwoStage t4 = vv::two_stage(0.04);
  CHECK(std::fabs(t4.p_pass_stage1 - 0.012489) <= 1e-6);
  CHECK(std::fabs(t4.p_pass_stage2 - 0.015937) <= 1e-6);
  // [INFO] one stage at one-sided 95 %: PASS up to 3 of 200 and 29 of 1000.
  CHECK(max_pass(200, 0.05) == 3);
  CHECK(max_pass(1000, 0.05) == 29);
  // The same thresholds come out of the cell decision itself.
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  const double a_s = st::stage_level(p);
  CHECK(a_s == 0.025);
  CHECK(st::decide_cell(1, single_target_cell(200, 2, 0), a_s, 0.04, p, cache).decision == st::Decision::kPass);
  CHECK(st::decide_cell(1, single_target_cell(200, 3, 0), a_s, 0.04, p, cache).decision == st::Decision::kUndecided);
  CHECK(st::decide_cell(1, single_target_cell(200, 14, 0), a_s, 0.04, p, cache).decision ==
        st::Decision::kUndecided);
  CHECK(st::decide_cell(1, single_target_cell(200, 15, 0), a_s, 0.04, p, cache).decision == st::Decision::kFail);
  CHECK(st::decide_cell(1, single_target_cell(1000, 27, 0), a_s, 0.04, p, cache).decision == st::Decision::kPass);
  CHECK(st::decide_cell(1, single_target_cell(1000, 28, 0), a_s, 0.04, p, cache).decision ==
        st::Decision::kUndecided);
  CHECK(st::decide_cell(1, single_target_cell(1000, 53, 0), a_s, 0.04, p, cache).decision ==
        st::Decision::kUndecided);
  CHECK(st::decide_cell(1, single_target_cell(1000, 54, 0), a_s, 0.04, p, cache).decision == st::Decision::kFail);
  CHECK(st::extend_to_stage2(st::Decision::kUndecided));
  CHECK_FALSE(st::extend_to_stage2(st::Decision::kInvalid));
}

TEST_CASE("TV-EVL-025 decision cells with deterministic stops, and the empty cell", "[eval_stats][TV-EVL-025]") {
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  struct Case {
    const char* name;
    std::int64_t ok, fail, stopped;
    double u, l;
    st::Decision d, d_ok_only;
    double u_ok_only;
  };
  const Case cases[] = {
      {"A", 990, 27, 10, 0.0506411231, 0.0178669059, st::Decision::kUndecided, st::Decision::kPass, 0.0394336345},
      {"B", 990, 60, 10, 0.0876162335, 0.0460950354, st::Decision::kFail, st::Decision::kFail, -1.0},
      {"C", 198, 1, 2, 0.0432082819, 0.0001265810, st::Decision::kUndecided, st::Decision::kPass, 0.0278168933},
      {"D", 199, 0, 1, 0.0275418985, 0.0, st::Decision::kPass, st::Decision::kPass, 0.0183663277},
  };
  for (const Case& c : cases) {
    INFO("case " << c.name);
    const st::CellDecision d = st::decide_cell(1, single_target_cell(c.ok, c.fail, c.stopped), 0.025, 0.04, p, cache);
    CHECK(d.single_target);
    CHECK(d.method == st::CiMethod::kCp);
    CHECK(std::fabs(d.ci_hi - c.u) <= 1e-10);
    CHECK(std::fabs(d.ci_lo - c.l) <= 1e-10);
    CHECK(d.decision == c.d);
    CHECK(d.n_abort == c.stopped);
    CHECK(d.warnings.aborted);
    CHECK(d.n_runs == c.ok + c.stopped);
    CHECK(d.n_targets == c.ok + c.stopped);
    const st::CellDecision o = st::decide_cell(1, single_target_cell(c.ok, c.fail, 0), 0.025, 0.04, p, cache);
    CHECK(o.decision == c.d_ok_only);  // what the rule does not use
    if (c.u_ok_only > 0.0) CHECK(std::fabs(o.ci_hi - c.u_ok_only) <= 1e-10);
  }
  CHECK(std::fabs(st::cp_lower(60, 990, 0.025) - 0.0465638578) <= 1e-10);

  // Case E: no evaluated target. U(0, 0) = 1 and L(0, 0) = 0 (EQ-11-042) give UNDECIDED with W-EMPTYCELL.
  std::vector<st::DecisionRun> empty;
  for (std::int64_t r = 0; r < 200; ++r) empty.push_back({r, st::RunStatus::kOk, 0, 0, 1});
  const st::CellDecision e = st::decide_cell(1, empty, 0.025, 0.04, p, cache);
  CHECK(e.ci_hi == 1.0);
  CHECK(e.ci_lo == 0.0);
  CHECK(e.decision == st::Decision::kUndecided);
  CHECK(e.warnings.empty_cell);
  CHECK_FALSE(e.estimate.has_value());
}

TEST_CASE("REQ-EVL-018: REJECTED makes the cell INVALID; an injected stop is a failure in D+", "[eval_stats][decision]") {
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  std::vector<st::DecisionRun> runs = single_target_cell(200, 0, 0);
  runs[17].status = st::RunStatus::kRejected;
  const st::CellDecision d = st::decide_cell(1, runs, 0.025, 0.04, p, cache);
  CHECK(d.decision == st::Decision::kInvalid);
  CHECK(d.n_rejected == 1);
  CHECK_FALSE(st::extend_to_stage2(d.decision));
  // One deterministic stop in a single-target cell: the decision upper limit is, bit for bit, the Clopper-Pearson
  // upper limit with that run counted as a failure.
  std::vector<st::DecisionRun> one = single_target_cell(199, 4, 1);
  const st::CellDecision s = st::decide_cell(1, one, 0.025, 0.04, p, cache);
  CHECK(s.ci_hi == st::cp_upper(5, 200, 0.025));
  CHECK(s.ci_lo == st::cp_lower(4, 200, 0.025));
  CHECK(s.ci_level == 0.975);
}

TEST_CASE("TV-EVL-012 decision bounds DEC_MAX with the design-effect term", "[eval_stats][TV-EVL-012]") {
  const std::int64_t x[] = {0, 1, 0, 2, 0, 0, 3, 1};
  std::vector<st::CountRun> d;
  for (std::int64_t r = 0; r < 8; ++r) d.push_back({r, x[r], 10});
  const st::DesignEffect de = st::design_effect(d);
  CHECK(de.x == 7);
  CHECK(de.n == 80);
  CHECK(std::fabs(de.deff - 1.5879228404) <= 1e-10);
  CHECK(std::fabs(de.v_c - 0.0015848214) <= 1e-10);
  CHECK(std::fabs(de.v_b - 0.0009980469) <= 1e-10);
  CHECK(de.n_prime == 50);
  CHECK(de.x_up == 5);
  CHECK(de.x_down == 4);
  const st::ResampleIndices ix(20261023, 1, 8, 9999);
  const st::DecBound u = st::dec_upper(d, 0.025, false, &ix, 0.01);
  const st::DecBound l = st::dec_lower(d, 0.025, false, &ix, 0.01);
  REQUIRE(u.boot_ok);
  REQUIRE(l.boot_ok);
  CHECK(u.boot == 0.1625);
  CHECK(std::fabs(u.cp - 0.1720083384) <= 1e-10);
  CHECK(std::fabs(u.cp_deff - 0.2181353664) <= 1e-10);
  CHECK(u.value == u.cp_deff);
  CHECK(l.boot == 0.025);
  CHECK(std::fabs(l.cp - 0.0359063590) <= 1e-10);
  CHECK(std::fabs(l.cp_deff - 0.0222279637) <= 1e-10);
  CHECK(l.value == l.cp_deff);
  // Through the cell decision (multi-target cell, a_s = 0.025, e = 1): the same bounds and method DEC_MAX.
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  std::vector<st::DecisionRun> runs;
  for (std::int64_t r = 0; r < 8; ++r) runs.push_back({r, st::RunStatus::kOk, x[r], 10, 10});
  const st::CellDecision c = st::decide_cell(1, runs, 0.025, 0.04, p, cache);
  CHECK(c.method == st::CiMethod::kDecMax);
  CHECK(c.ci_hi == u.value);
  CHECK(c.ci_lo == l.value);
  CHECK(c.decision == st::Decision::kUndecided);
  CHECK(*c.estimate == 0.0875);
}

TEST_CASE("DEFF = 1 cases and the third term from given parts (TV-EVL-009 extra case)", "[eval_stats][TV-EVL-009]") {
  std::vector<st::CountRun> zero{{0, 0, 10}, {1, 0, 10}};
  CHECK(st::design_effect(zero).deff == 1.0);
  std::vector<st::CountRun> one{{0, 3, 10}};
  CHECK(st::design_effect(one).deff == 1.0);  // R' <= 1
  // n = 125 with DEFF = 2.0 given: (x_up, n') = (228, 6250), U_0.025(228, 6250) = 0.0414294624 > 0.04.
  CHECK(std::fabs(st::cp_upper_deff(455, 12500, 2.0, 0.025) - 0.0414294624) <= 1e-10);
  CHECK(std::fabs(st::cp_upper(228, 6250, 0.025) - 0.0414294624) <= 1e-10);
}

namespace {
std::vector<st::DecisionRun> multi(std::initializer_list<st::DecisionRun> v) { return v; }
constexpr auto kOk = st::RunStatus::kOk;
}  // namespace

TEST_CASE("Decision limits decided by the bootstrap term and the W-BOOTUNDEF fallback",
          "[eval_stats][decision]") {
  // Unit values, with beta quantiles, exact DEFF and ranks, and the CH03 key stream of EQ-11-043; N_boot = 9999,
  // M = 20261023, e = 1, a_s = 0.025, F_max = 0.04. CP terms come from num N13: abs 1e-14.
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);

  SECTION("upper limit = bootstrap term") {
    const auto runs = multi({{0, kOk, 5, 5, 100}, {1, kOk, 0, 100, 100}});
    const st::CellDecision d = st::decide_cell(1, runs, 0.025, 0.04, p, cache);
    CHECK(d.method == st::CiMethod::kDecMax);
    REQUIRE(d.upper.boot_ok);
    CHECK(d.upper.boot == 1.0);
    CHECK(std::fabs(d.upper.cp - 0.1076345657860614) <= 1e-14);
    CHECK(std::fabs(d.upper.cp_deff - 0.71641793611808957) <= 1e-14);
    CHECK(d.upper.deff.n_prime == 5);
    CHECK(d.upper.deff.x_up == 1);
    CHECK(d.ci_hi == 1.0);
    CHECK(d.ci_lo == 0.0);
    CHECK(d.decision == st::Decision::kUndecided);
    CHECK_FALSE(d.warnings.boot_undef);
  }

  SECTION("W-BOOTUNDEF: max / min over the two CP terms") {
    // Run 2 has no evaluated target: 3.7 % of the replicates draw it three times (0/0).
    const auto runs = multi({{0, kOk, 5, 5, 100}, {1, kOk, 0, 100, 100}, {2, kOk, 0, 0, 100}});
    const st::CellDecision d = st::decide_cell(1, runs, 0.025, 0.04, p, cache);
    CHECK(d.warnings.boot_undef);
    CHECK_FALSE(d.upper.boot_ok);
    CHECK(d.method == st::CiMethod::kDecMax);
    CHECK(std::fabs(d.ci_hi - 0.71641793611808957) <= 1e-14);
    CHECK(d.ci_hi == std::max(d.upper.cp, d.upper.cp_deff));
    CHECK(d.ci_lo == 0.0);
    CHECK(d.decision == st::Decision::kUndecided);
  }

  SECTION("upper limit = DEFF term, lower limit = 0 from the bootstrap and DEFF terms") {
    std::vector<st::DecisionRun> runs;
    for (std::int64_t r = 0; r < 7; ++r) runs.push_back({r, kOk, 0, 10, 10});
    runs.push_back({7, kOk, 3, 10, 10});
    const st::CellDecision d = st::decide_cell(1, runs, 0.025, 0.04, p, cache);
    CHECK(d.upper.boot == 0.1125);
    CHECK(std::fabs(d.upper.cp - 0.10570198501650857) <= 1e-14);
    CHECK(d.upper.deff.deff == 3.1168831168831166);  // 240/77
    CHECK(d.upper.deff.n_prime == 25);
    CHECK(d.upper.deff.x_up == 1);
    CHECK(std::fabs(d.ci_hi - 0.20351691392241403) <= 1e-14);
    CHECK(d.lower.boot == 0.0);
    CHECK(std::fabs(d.lower.cp - 0.0078011872657166633) <= 1e-14);
    CHECK(d.lower.cp_deff == 0.0);
    CHECK(d.ci_lo == 0.0);
    CHECK(*d.estimate == 0.0375);
    CHECK(d.decision == st::Decision::kUndecided);
  }

  SECTION("multi-target cell with a stopped run: D+ and D- differ") {
    // TV-EVL-012 data with run 2 ABORT_NUMERIC, N^max = 10: D+ counts it as 10 failures of 10, D- as 0 of 10.
    const std::int64_t x[] = {0, 1, 0, 2, 0, 0, 3, 1};
    std::vector<st::DecisionRun> runs;
    for (std::int64_t r = 0; r < 8; ++r) runs.push_back({r, kOk, x[r], 10, 10});
    runs[2].status = st::RunStatus::kAbortNumeric;
    const st::CellDecision d = st::decide_cell(1, runs, 0.025, 0.04, p, cache);
    CHECK(d.n_abort == 1);
    CHECK(d.warnings.aborted);
    CHECK(d.upper.boot == 0.4625);
    CHECK(std::fabs(d.upper.cp - 0.31828580855965583) <= 1e-14);  // U(17, 80)
    CHECK(d.upper.deff.deff == 6.7333600106709346);
    CHECK(d.upper.deff.n_prime == 11);
    CHECK(d.upper.deff.x_up == 3);
    CHECK(std::fabs(d.ci_hi - 0.60974255957242129) <= 1e-14);
    CHECK(std::fabs(d.ci_lo - 0.022227963654929711) <= 1e-14);  // the TV-EVL-012 L^dec: D- is that data
    CHECK(d.lower.deff.n_prime == 50);
    CHECK(*d.estimate == 0.1);
    CHECK(d.n_runs == 8);
    CHECK(d.n_targets == 80);
    CHECK(d.decision == st::Decision::kUndecided);
  }
}

TEST_CASE("n' = floor(N / DEFF) on its knife edge: today's operation order pinned",
          "[eval_stats][decision]") {
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  // One failure in 5 runs of 20 targets: exact DEFF = 100/99 and n' = 99; the binary64 order of EQ-11-044 used here
  // (that of ch11_tv.py) gives DEFF 1 ulp above 100/99 and n' = 98 (U = 0.05499682319943018 with n' = 99).
  std::vector<st::CountRun> e{{0, 1, 20}, {1, 0, 20}, {2, 0, 20}, {3, 0, 20}, {4, 0, 20}};
  const st::DesignEffect de = st::design_effect(e);
  CHECK(de.deff == 1.0101010101010104);
  CHECK(de.n_prime == 98);
  CHECK(de.x_up == 1);
  CHECK(de.x_down == 0);
  std::vector<st::DecisionRun> runs;
  for (const st::CountRun& c : e) runs.push_back({c.run, kOk, c.x, c.n, c.n});
  const st::CellDecision d = st::decide_cell(1, runs, 0.025, 0.04, p, cache);
  CHECK(std::fabs(d.ci_hi - 0.055544971663313951) <= 1e-14);
  CHECK(d.upper.boot == 0.03);
  CHECK(d.ci_lo == 0.0);
  CHECK(d.decision == st::Decision::kUndecided);
  // Runs (6/6, 4/6, 0/0): exact DEFF = 12/5 and n' = 5; here DEFF = 2.4000000000000004, n' = 4,
  // (x_up, x_down) = (4, 3).
  std::vector<st::CountRun> f{{0, 6, 6}, {1, 4, 6}, {2, 0, 0}};
  const st::DesignEffect df = st::design_effect(f);
  CHECK(df.deff == 2.4000000000000004);
  CHECK(df.n_prime == 4);
  CHECK(df.x_up == 4);
  CHECK(df.x_down == 3);
  const auto fr = multi({{0, kOk, 6, 6, 6}, {1, kOk, 4, 6, 6}, {2, kOk, 0, 0, 6}});
  const st::CellDecision g = st::decide_cell(1, fr, 0.025, 0.04, p, cache);
  CHECK(std::fabs(g.ci_lo - 0.1941204496832433) <= 1e-14);  // L(4, 5) = 0.2835820638819105 with the exact n'
  CHECK(g.ci_hi == 1.0);
  CHECK(g.warnings.boot_undef);
  CHECK(g.decision == st::Decision::kFail);
}

TEST_CASE("Decision inputs outside the domain are errors", "[eval_stats][decision]") {
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  CHECK_THROWS_AS(st::decide_cell(1, multi({{0, kOk, 3, 2, 2}, {1, kOk, 0, 2, 2}}), 0.025, 0.04, p, cache),
                  st::StatsError);
  CHECK_THROWS_AS(st::decide_cell(1, multi({{0, kOk, -1, 2, 2}}), 0.025, 0.04, p, cache), st::StatsError);
  CHECK_THROWS_AS(st::decide_cell(1, multi({{0, st::RunStatus::kAbortIo, 0, 0, -1}}), 0.025, 0.04, p, cache),
                  st::StatsError);
  CHECK_NOTHROW(st::decide_cell(1, multi({{0, st::RunStatus::kRejected, 5, 0, 0}}), 0.025, 0.04, p, cache));
}
