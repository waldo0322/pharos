// SPDX-License-Identifier: MIT
// Paired comparisons and multiple comparisons of CH11 11.10.7 - 11.10.8: TV-EVL-010 (t quantiles, McNemar, Holm)
// and TV-EVL-027 (stopped-pair rule), plus the run-set rules of REQ-EVL-020 and the pair-row cases of the p range, zero
// variance and fixed rows against an independent recomputation.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/num/stat_bounds.hpp"
#include "eval/stats/paired.hpp"

namespace st = sim::eval::stats;

TEST_CASE("TV-EVL-010 t quantiles (rel 1e-9)", "[eval_stats][TV-EVL-010][TST-EVL-020]") {
  struct Q {
    std::int64_t df;
    double q, t;
  };
  const Q rows[] = {{4, 0.95, 2.1318467863},   {4, 0.975, 2.7764451052},   {4, 0.995, 4.6040948713},
                    {49, 0.95, 1.6765508926},  {49, 0.975, 2.0095752371},  {49, 0.995, 2.6799519736},
                    {199, 0.95, 1.6525467462}, {199, 0.975, 1.9719565443}, {199, 0.995, 2.6007602161},
                    {999, 0.95, 1.6463803454}, {999, 0.975, 1.9623414611}, {999, 0.995, 2.5807596373}};
  for (const Q& r : rows) {
    INFO("df = " << r.df << ", q = " << r.q);
    const sim::num::Scalar t = sim::num::t_quantile(r.q, r.df);
    REQUIRE(t.ok());
    CHECK(std::fabs(t.value - r.t) <= 1e-9 * r.t);
  }
}

TEST_CASE("TV-EVL-010 exact McNemar (abs 1e-10)", "[eval_stats][TV-EVL-010][TST-EVL-020]") {
  struct M {
    std::int64_t n10, n01;
    double p2, p1;
  };
  const M rows[] = {{0, 0, 1.0, 1.0},           {3, 0, 0.25, 0.125},
                    {6, 0, 0.03125, 0.015625},  {10, 2, 0.0385742188, 0.0192871094},
                    {15, 5, 0.0413894653, 0.0206947327}, {40, 25, 0.0816815339, 0.0408407670}};
  for (const M& r : rows) {
    INFO("(" << r.n10 << ", " << r.n01 << ")");
    const st::McNemar m = st::mcnemar(r.n10, r.n01);
    CHECK(std::fabs(m.p2s - r.p2) <= 1e-10);
    CHECK(std::fabs(m.p1s - r.p1) <= 1e-10);
  }
}

TEST_CASE("TV-EVL-010 Holm (alpha = 0.05)", "[eval_stats][TV-EVL-010][TST-EVL-020]") {
  const std::vector<double> p{0.0100, 0.0400, 0.0300, 0.0050, 0.2000};
  const std::vector<std::string> ids{"H1", "H2", "H3", "H4", "H5"};
  const st::Holm h = st::holm(p, ids, 0.05);
  const double adj[] = {0.04, 0.09, 0.09, 0.025, 0.2};
  const bool rej[] = {true, false, false, true, false};
  for (std::size_t i = 0; i < 5; ++i) {
    INFO("i = " << i);
    CHECK(std::fabs(h.adjusted[i] - adj[i]) <= 1e-15);  // binary64 products of the decimal p
    CHECK(h.reject[i] == rej[i]);
  }
  const std::vector<double> q{0.012, 0.012, 0.030};
  const std::vector<std::string> qid{"H-B", "H-A", "H-C"};  // a tie in p, ordered by ID
  const st::Holm g = st::holm(q, qid, 0.05);
  for (std::size_t i = 0; i < 3; ++i) {
    CHECK(std::fabs(g.adjusted[i] - 0.036) <= 1e-15);  // 3 * 0.012 = 0.036000000000000004 in binary64
    CHECK(g.reject[i]);
  }
}

namespace {
st::CellRun ok_run(std::int64_t run, std::int64_t x, std::int64_t n) {
  st::CellRun c;
  c.status = st::RunStatus::kOk;
  c.n_max = 10;
  c.m.run = run;
  c.m.a = static_cast<double>(x);
  c.m.b = static_cast<double>(n);
  c.m.n = n;
  c.m.n_targets = n;
  return c;
}
st::CellRun stopped_run(std::int64_t run, std::int64_t n_max) {
  st::CellRun c;
  c.status = st::RunStatus::kAbortNumeric;
  c.n_max = n_max;
  c.m.run = run;
  return c;
}
}  // namespace

TEST_CASE("TV-EVL-027 stopped pair: metric 1 imputed, other metrics undefined", "[eval_stats][TV-EVL-027][TST-EVL-020]") {
  const std::vector<st::CellRun> a{ok_run(0, 1, 10), ok_run(1, 0, 10), stopped_run(2, 10), ok_run(3, 2, 10)};
  const std::vector<st::CellRun> b{ok_run(0, 0, 10), ok_run(1, 1, 10), ok_run(2, 0, 10), ok_run(3, 1, 10)};
  const st::PairRunSet sets = st::pair_run_set(a, b);
  CHECK(sets.common == std::vector<std::int64_t>{0, 1, 3});
  CHECK(sets.stopped == std::vector<std::int64_t>{2});
  st::StatParams p;
  p.master_seed = 20261023;
  st::IndexCache cache(p.master_seed, p.n_boot);
  st::PairSpec spec;
  spec.e = 1;
  spec.metric = "FAIL_FRAC";
  spec.form = st::Form::kRatio;
  const st::PairRow row = st::pair_row(spec, a, b, p, cache);
  CHECK(row.n_common == 3);
  CHECK(row.n_abort == 1);
  CHECK(*row.diff == 0.275);  // 13/40 - 2/40
  REQUIRE(row.method == st::CiMethod::kBootPct);
  CHECK(*row.ci_lo == -0.049999999999999996);
  CHECK(*row.ci_hi == 0.775);
  REQUIRE(row.r_ab.has_value());
  CHECK(std::fabs(*row.r_ab - (-0.5680749628)) <= 1e-10 * 0.5680749628);
  CHECK(std::fabs(*row.r_ab * *row.r_ab - 81.0 / 251.0) <= 1e-12);
  // Iterations 1 - 3 of the resample (key M = 20261023, e = 1, R = 4) and their differences.
  const st::ResampleIndices& ix = cache.get(1, 4);
  const std::vector<std::vector<std::uint32_t>> first{{3, 3, 1, 3}, {3, 1, 1, 0}, {2, 1, 3, 2}};
  const double diffs[] = {0.04999999999999999, 0.0, 0.5};
  const double ax[] = {1, 0, 10, 2};
  const double bx[] = {0, 1, 0, 1};
  for (std::size_t k = 0; k < 3; ++k) {
    const auto rep = ix.replicate(static_cast<std::int64_t>(k + 1));
    CHECK(std::vector<std::uint32_t>(rep.begin(), rep.end()) == first[k]);
    double sa = 0.0;
    double sb = 0.0;
    double n = 0.0;
    for (const std::uint32_t u : rep) {
      sa = sa + ax[u];
      sb = sb + bx[u];
      n = n + 10.0;
    }
    CHECK(sa / n - sb / n == diffs[k]);
  }
  // A row of another metric of the same two cells is empty with method NONE.
  st::PairSpec other = spec;
  other.e = 64;
  other.form = st::Form::kRms;
  const st::PairRow r64 = st::pair_row(other, a, b, p, cache);
  CHECK(r64.method == st::CiMethod::kNone);
  CHECK_FALSE(r64.diff.has_value());
  CHECK_FALSE(r64.ci_lo.has_value());
  CHECK_FALSE(r64.r_ab.has_value());
  CHECK(r64.n_abort == 1);
  CHECK(r64.n_common == 3);
}

TEST_CASE("TV-EVL-027 single-target version: McNemar with the stopped run as A's failure", "[eval_stats][TV-EVL-027][TST-EVL-020]") {
  const std::vector<st::CellRun> a{ok_run(0, 1, 1), ok_run(1, 0, 1), stopped_run(2, 1), ok_run(3, 1, 1)};
  const std::vector<st::CellRun> b{ok_run(0, 0, 1), ok_run(1, 1, 1), ok_run(2, 0, 1), ok_run(3, 0, 1)};
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  st::PairSpec spec;
  spec.e = 1;
  spec.form = st::Form::kRatio;
  spec.single_target = true;
  const st::PairRow row = st::pair_row(spec, a, b, p, cache);
  CHECK(row.method == st::CiMethod::kMcNemar);
  const st::McNemar m = st::mcnemar(3, 1);
  CHECK(std::fabs(m.p2s - 0.625) <= 1e-15);
  CHECK(std::fabs(m.p1s - 0.3125) <= 1e-15);
  CHECK(*row.p == m.p2s);
  CHECK(*row.diff == 0.75 - 0.25);
  CHECK_FALSE(row.ci_lo.has_value());
}

TEST_CASE("Single-target McNemar rows: the point estimate only below two usable pairs", "[eval_stats][paired]") {
  // One usable pair gives no test name, p or interval; from two usable pairs on, p_2s,
  // which is 1 without a discordant pair (EQ-11-048).
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  st::PairSpec spec;
  spec.e = 1;
  spec.form = st::Form::kRatio;
  spec.single_target = true;
  const std::vector<st::CellRun> a1{ok_run(0, 1, 1)};
  const std::vector<st::CellRun> b1{ok_run(0, 0, 1)};
  const st::PairRow one = st::pair_row(spec, a1, b1, p, cache);
  REQUIRE(one.diff.has_value());
  CHECK(*one.diff == 1.0);   // A failed, B did not: 1/1 - 0/1
  CHECK(one.method == st::CiMethod::kNone);
  CHECK_FALSE(one.p.has_value());
  CHECK_FALSE(one.ci_lo.has_value());
  CHECK_FALSE(one.ci_level.has_value());
  // A run whose single target is excluded in both cells (N = 0) is not a usable pair: still one usable pair.
  const std::vector<st::CellRun> a2{ok_run(0, 1, 1), ok_run(1, 0, 0)};
  const std::vector<st::CellRun> b2{ok_run(0, 0, 1), ok_run(1, 0, 0)};
  const st::PairRow excluded = st::pair_row(spec, a2, b2, p, cache);
  CHECK(excluded.n_common == 2);
  CHECK(excluded.method == st::CiMethod::kNone);
  CHECK_FALSE(excluded.p.has_value());
  // Two usable pairs without a discordant one: MCNEMAR with p = 1.
  const std::vector<st::CellRun> a3{ok_run(0, 1, 1), ok_run(1, 0, 1)};
  const std::vector<st::CellRun> b3{ok_run(0, 1, 1), ok_run(1, 0, 1)};
  const st::PairRow two = st::pair_row(spec, a3, b3, p, cache);
  CHECK(two.method == st::CiMethod::kMcNemar);
  REQUIRE(two.p.has_value());
  CHECK(*two.p == 1.0);
  CHECK(*two.diff == 0.0);
}

TEST_CASE("Paired QUANT rows: each cell at its own level, one resample of run indices for both", "[eval_stats][paired]") {
  // Ten lateness samples 0 and ten 100 in each of three runs of both cells. Pooled n = 60: Q_0.5 = sorted[30 - 1] = 0
  // and Q_0.9 = sorted[54 - 1] = 100 (EQ-11-041). theta_A - theta_B = 0 - 100 in the point estimate and in every
  // replicate, whatever runs it draws.
  st::StatParams p;
  p.master_seed = 20261023;
  p.n_boot = 199;
  st::IndexCache cache(p.master_seed, p.n_boot);
  std::vector<double> samples(20, 0.0);   // storage of every run's multiset
  std::fill(samples.begin() + 10, samples.end(), 100.0);
  std::vector<st::CellRun> a;
  for (std::int64_t r = 0; r < 3; ++r) {
    st::CellRun c;
    c.m.run = r;
    c.m.samples = samples;
    a.push_back(c);
  }
  const std::vector<st::CellRun> b = a;
  st::PairSpec spec;
  spec.e = 28;
  spec.form = st::Form::kQuant;
  spec.p_a = 0.5;
  spec.p_b = 0.9;
  const st::PairRow row = st::pair_row(spec, a, b, p, cache);
  REQUIRE(row.method == st::CiMethod::kBootPct);
  CHECK(*row.diff == -100.0);
  CHECK(*row.ci_lo == -100.0);
  CHECK(*row.ci_hi == -100.0);
  spec.p_a = 0.9;
  spec.p_b = 0.5;
  CHECK(*st::pair_row(spec, a, b, p, cache).diff == 100.0);
  // A maximum has no interval, on either side, and neither has a quantile with too few values (EQ-11-058).
  for (const auto& [p_a, p_b] : {std::pair{1.0, 1.0}, std::pair{1.0, 0.5}, std::pair{0.5, 1.0}, std::pair{0.95, 0.5}}) {
    CAPTURE(p_a, p_b);
    spec.p_a = p_a;
    spec.p_b = p_b;
    const st::PairRow none = st::pair_row(spec, a, b, p, cache);
    CHECK(none.diff.has_value());
    CHECK(none.method == st::CiMethod::kNone);
    CHECK_FALSE(none.ci_lo.has_value());
    CHECK_FALSE(none.ci_level.has_value());
    CHECK(none.n_undef == 0);
  }
  // 0.95 needs 72 values in each cell: 90 are enough, the 60 of the other cell are not.
  const std::vector<double> more(30, 50.0);
  std::vector<st::CellRun> large = a;
  for (st::CellRun& c : large) c.m.samples = more;
  spec.p_a = spec.p_b = 0.95;
  CHECK(st::pair_row(spec, large, large, p, cache).method == st::CiMethod::kBootPct);
  CHECK(st::pair_row(spec, large, b, p, cache).method == st::CiMethod::kNone);
  CHECK(st::pair_row(spec, a, large, p, cache).method == st::CiMethod::kNone);
}

TEST_CASE("pair_survivors: each cell keeps a target row by its own sample set (EQ-11-023)", "[eval_stats][paired]") {
  const auto row = [](std::uint32_t id, st::TargetState state, std::int64_t n_acc) {
    st::TargetRow t;
    t.target_id = id;
    t.state = state;
    t.n_acc = n_acc;
    t.sse_pos_m2 = 1.0;
    return t;
  };
  using S = st::TargetState;
  // A: target 1 failed, 2 and 3 censored, 4 excluded. B: 1 censored, 2 failed with samples, 3 failed without samples.
  const std::vector<st::TargetRow> a{row(1, S::kFailed, 2), row(2, S::kCensored, 2), row(3, S::kCensored, 2),
                                     row(4, S::kExcluded, 0)};
  const std::vector<st::TargetRow> b{row(3, S::kFailed, 0), row(2, S::kFailed, 3), row(1, S::kCensored, 2),
                                     row(4, S::kExcluded, 0)};
  const st::SampleSets maintained{st::AccSampleSet::kMaintained, st::CostSampleSet::kMaintained};
  const st::SampleSets pre{st::AccSampleSet::kPreFailure, st::CostSampleSet::kMaintained};
  const auto ids = [](const st::CommonSurvival& k) {
    std::vector<std::uint32_t> out;
    for (const st::TargetRow& t : k.a) out.push_back(t.target_id);
    return out;
  };
  // Both MAINTAINED: no failure in either cell (K_{A,B}): none of 1, 2, 3.
  const st::CommonSurvival mm = st::pair_survivors(10, a, maintained, b, maintained);
  CHECK(mm.surv == 0);
  CHECK(mm.a.empty());
  CHECK(mm.b.empty());
  // Both PRE-FAILURE: b > 0 in both cells (K^all): 1 and 2 (3 has no sample in B).
  const st::CommonSurvival pp = st::pair_survivors(10, a, pre, b, pre);
  CHECK(ids(pp) == std::vector<std::uint32_t>{1, 2});
  CHECK(pp.surv == 2);
  // A MAINTAINED, B PRE-FAILURE: A drops 1 (failed in A), B drops 3 (no sample in B): K = {2}.
  const st::CommonSurvival mp = st::pair_survivors(10, a, maintained, b, pre);
  CHECK(ids(mp) == std::vector<std::uint32_t>{2});
  CHECK(mp.b.size() == 1);
  CHECK(mp.b[0].state == S::kFailed);
}

TEST_CASE("Run set of a pair: REJECTED dropped from both, stage-2 runs not used (REQ-EVL-020)", "[eval_stats][paired][TST-EVL-020]") {
  std::vector<st::CellRun> a;
  std::vector<st::CellRun> b;
  for (std::int64_t r = 0; r < 6; ++r) {
    a.push_back(ok_run(r, r % 2, 10));
    b.push_back(ok_run(r, 0, 10));
  }
  a[2].status = st::RunStatus::kRejected;
  b[4].status = st::RunStatus::kRejected;
  // Cell A went to stage 2: runs 6 .. 9 exist only in A and are not paired.
  for (std::int64_t r = 6; r < 10; ++r) a.push_back(ok_run(r, 1, 10));
  const st::PairRunSet s = st::pair_run_set(a, b);
  CHECK(s.common == std::vector<std::int64_t>{0, 1, 3, 5});
  CHECK(s.stopped.empty());
}

TEST_CASE("MEAN rows: paired t on run values with the two-sided p", "[eval_stats][paired]") {
  std::vector<st::CellRun> a;
  std::vector<st::CellRun> b;
  const double ya[] = {1.0, 2.0, 3.5, 2.5, 4.0};
  const double yb[] = {0.5, 2.5, 2.0, 2.0, 3.0};
  for (std::int64_t r = 0; r < 5; ++r) {
    st::CellRun ca;
    ca.m.run = r;
    ca.m.has_y = true;
    ca.m.y = ya[r];
    st::CellRun cb = ca;
    cb.m.y = yb[r];
    a.push_back(ca);
    b.push_back(cb);
  }
  st::StatParams p;
  st::IndexCache cache(1, p.n_boot);
  st::PairSpec spec;
  spec.e = 8;
  spec.form = st::Form::kMean;
  const st::PairRow row = st::pair_row(spec, a, b, p, cache);
  const std::vector<double> d{0.5, -0.5, 1.5, 0.5, 1.0};
  const st::PairedT pt = st::paired_t(d, 0.95);
  CHECK(row.method == st::CiMethod::kT);
  CHECK(*row.diff == pt.mean);
  CHECK(*row.ci_lo == *pt.lo);
  CHECK(*row.ci_hi == *pt.hi);
  REQUIRE(row.p.has_value());
  const double x = std::sqrt(5.0) * std::fabs(pt.mean) / pt.sd;
  CHECK(*row.p == 2.0 * (1.0 - sim::num::t_cdf(x, 4)));
  CHECK(row.r_ab.has_value());
  // Zero spread: no p.
  const std::vector<double> flat{0.25, 0.25, 0.25};  // exact in binary64, so s_D is exactly 0
  CHECK_FALSE(st::paired_t(flat, 0.95).p.has_value());
}

TEST_CASE("Paired t: the two-sided p stays in [0, 1] for large t", "[eval_stats][paired]") {
  // The 200 alternating differences 1 +- 1.004 give t = 14.05 with df = 199.
  // num::t_cdf caps A at 1 (EQ-11-047). The maximum with zero is a guard.
  for (int start = 0; start < 2; ++start) {
    std::vector<double> d;
    for (int i = 0; i < 200; ++i) d.push_back(((i + start) % 2 == 0) ? 1.0 + 1.004 : 1.0 - 1.004);
    const st::PairedT pt = st::paired_t(d, 0.95);
    REQUIRE(pt.p.has_value());
    CHECK(*pt.p >= 0.0);
    CHECK(*pt.p <= 1e-15);
  }
  for (double shift : {0.5, 0.7, 0.9, 1.1, 1.3}) {
    std::vector<double> d;
    for (int i = 0; i < 200; ++i) d.push_back(shift + ((i % 2 == 0) ? 1.004 : -1.004));
    const st::PairedT pt = st::paired_t(d, 0.95);
    INFO("shift = " << shift);
    REQUIRE(pt.p.has_value());
    CHECK(*pt.p >= 0.0);
    CHECK(*pt.p <= 1.0);
  }
}

namespace {
st::CellRun mean_run(std::int64_t run, std::optional<double> y) {
  st::CellRun c;
  c.m.run = run;
  c.m.has_y = y.has_value();
  c.m.y = y.value_or(0.0);
  return c;
}
}  // namespace

TEST_CASE("Zero variance is decided on the values, not on a rounded sum of squares",
          "[eval_stats][paired]") {
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  st::PairSpec spec;
  spec.e = 38;
  spec.form = st::Form::kMean;
  struct Case {
    std::int64_t r;
    double ya, yb;
  };
  // The run-order mean of 0.3 (or of 0.3 - 0.1) is 1 ulp off; it must not give r_AB = +-1 and p = 0.
  for (const Case& c : {Case{200, 0.3, 0.3}, Case{200, 0.3, 0.1}, Case{20, 0.7, 0.3}}) {
    INFO("R = " << c.r << ", y_A = " << c.ya << ", y_B = " << c.yb);
    std::vector<st::CellRun> a;
    std::vector<st::CellRun> b;
    for (std::int64_t r = 0; r < c.r; ++r) {
      a.push_back(mean_run(r, c.ya));
      b.push_back(mean_run(r, c.yb));
    }
    const st::PairRow row = st::pair_row(spec, a, b, p, cache);
    CHECK(row.method == st::CiMethod::kT);
    CHECK_FALSE(row.r_ab.has_value());
    CHECK_FALSE(row.p.has_value());  // s_D = 0
    CHECK(*row.ci_lo == *row.diff);
    CHECK(*row.ci_hi == *row.diff);
  }
  // RATIO rows: run ratios of cell A all 1/10 (R = 6, 7, 10) leave r_AB empty.
  for (std::int64_t r_count : {6, 7, 10}) {
    std::vector<st::CellRun> a;
    std::vector<st::CellRun> b;
    for (std::int64_t r = 0; r < r_count; ++r) {
      a.push_back(ok_run(r, 1, 10));
      b.push_back(ok_run(r, r % 3, 10));
    }
    st::PairSpec ratio;
    ratio.e = 2;
    ratio.form = st::Form::kRatio;
    INFO("R = " << r_count);
    CHECK_FALSE(st::pair_row(ratio, a, b, p, cache).r_ab.has_value());
  }
  const std::vector<double> tenth{0.1, 0.1, 0.1};
  const st::PairedT pt = st::paired_t(tenth, 0.95);
  CHECK(pt.sd == 0.0);
  CHECK(pt.se == 0.0);
  CHECK_FALSE(pt.p.has_value());
  const std::vector<double> x{0.1, 0.1, 0.1, 0.1};
  const std::vector<double> y{1.0, 2.0, 3.0, 4.0};
  CHECK_FALSE(st::pearson(x, y).has_value());
  CHECK_FALSE(st::pearson(y, x).has_value());
}

TEST_CASE("Pair rows against the independent recomputation", "[eval_stats][paired][reference]") {
  // Expected: tools/python/ch11/ref_stat_rows.py (exact ranks, own CH03 key stream, SciPy t), M = 20261023,
  // N_boot = 9999.
  st::StatParams p;
  p.master_seed = 20261023;
  st::IndexCache cache(p.master_seed, p.n_boot);

  SECTION("RMS paired bootstrap") {
    const double a_sse[] = {9, 25, 4, 36, 16, 1};
    const double b_sse[] = {4, 16, 9, 25, 9, 4};
    const double cnt[] = {3, 5, 2, 4, 4, 1};
    std::vector<st::CellRun> a;
    std::vector<st::CellRun> b;
    for (std::int64_t r = 0; r < 6; ++r) {
      st::CellRun ca = ok_run(r, 0, 0);
      ca.m.a = a_sse[r];
      ca.m.b = cnt[r];
      st::CellRun cb = ca;
      cb.m.a = b_sse[r];
      a.push_back(ca);
      b.push_back(cb);
    }
    st::PairSpec spec;
    spec.e = 10;
    spec.form = st::Form::kRms;
    const st::PairRow row = st::pair_row(spec, a, b, p, cache);
    REQUIRE(row.method == st::CiMethod::kBootPct);
    CHECK(*row.diff == 0.31063790646110734);
    CHECK(*row.ci_lo == -0.11613155888315907);
    CHECK(*row.ci_hi == 0.4906570189369748);
    CHECK(std::fabs(*row.r_ab - 0.4928237853201122) <= 1e-12);
    CHECK_FALSE(row.p.has_value());
    CHECK(row.n_undef == 0);
  }

  SECTION("QUANT paired bootstrap") {
    const std::vector<std::vector<double>> qa{{1, 2, 4}, {0, 3}, {2, 2, 5, 7}, {1}, {3, 6}};
    const std::vector<std::vector<double>> qb{{0, 1, 2}, {1, 3}, {2, 4, 4, 5}, {0}, {2, 3}};
    std::vector<st::CellRun> a;
    std::vector<st::CellRun> b;
    for (std::int64_t r = 0; r < 5; ++r) {
      st::CellRun ca;
      ca.m.run = r;
      ca.m.samples = qa[static_cast<std::size_t>(r)];
      st::CellRun cb = ca;
      cb.m.samples = qb[static_cast<std::size_t>(r)];
      a.push_back(ca);
      b.push_back(cb);
    }
    st::PairSpec spec;
    spec.e = 28;
    spec.form = st::Form::kQuant;
    spec.p_a = 0.5;
    spec.p_b = 0.5;
    const st::PairRow row = st::pair_row(spec, a, b, p, cache);
    REQUIRE(row.method == st::CiMethod::kBootPct);
    CHECK(*row.diff == 0.0);
    CHECK(*row.ci_lo == -2.0);
    CHECK(*row.ci_hi == 1.0);
    CHECK_FALSE(row.r_ab.has_value());  // QUANT rows carry no r_AB
    spec.p_a = 0.95;   // too few values for this quantile
    spec.p_b = 0.95;
    const st::PairRow high = st::pair_row(spec, a, b, p, cache);
    CHECK(*high.diff == 2.0);
    CHECK(high.method == st::CiMethod::kNone);
  }

  SECTION("MEAN pair with an undefined y on each side") {
    const std::optional<double> ya[] = {1.5, 2.0, 0.75, std::nullopt, 3.25, 2.5, 1.0};
    const std::optional<double> yb[] = {1.0, 2.5, 0.5, 1.75, 2.0, std::nullopt, 0.25};
    std::vector<st::CellRun> a;
    std::vector<st::CellRun> b;
    for (std::int64_t r = 0; r < 7; ++r) {
      a.push_back(mean_run(r, ya[r]));
      b.push_back(mean_run(r, yb[r]));
    }
    st::PairSpec spec;
    spec.e = 8;
    spec.form = st::Form::kMean;
    const st::PairRow row = st::pair_row(spec, a, b, p, cache);
    CHECK(row.n_common == 7);
    REQUIRE(row.method == st::CiMethod::kT);
    CHECK(*row.diff == 0.45);  // runs 0, 1, 2, 4 and 6
    CHECK(std::fabs(*row.ci_lo - (-0.35349189268299913)) <= 1e-9 * 0.35349189268299913);
    CHECK(std::fabs(*row.ci_hi - 1.2534918926829992) <= 1e-9 * 1.2534918926829992);
    CHECK(std::fabs(*row.p - 0.19492947275532) <= 1e-9 * 0.19492947275532);
    CHECK(std::fabs(*row.r_ab - 0.7819622549412895) <= 1e-12);
  }

  SECTION("W-BOOTUNDEF: replicates with a zero denominator above the limit") {
    // Run 2 has no evaluated target in either cell; 428 of 9999 replicates draw only run 2.
    const std::vector<st::CellRun> a{ok_run(0, 2, 4), ok_run(1, 1, 4), ok_run(2, 0, 0)};
    const std::vector<st::CellRun> b{ok_run(0, 0, 4), ok_run(1, 1, 4), ok_run(2, 0, 0)};
    st::PairSpec spec;
    spec.e = 2;
    spec.form = st::Form::kRatio;
    const st::PairRow row = st::pair_row(spec, a, b, p, cache);
    CHECK(*row.diff == 0.25);
    CHECK(row.warnings.boot_undef);
    CHECK(row.n_undef == 428);
    CHECK(row.method == st::CiMethod::kNone);
    CHECK_FALSE(row.ci_lo.has_value());
    CHECK_FALSE(row.r_ab.has_value());  // two usable runs
  }

  SECTION("No difference: no interval to reject and no W-BOOTUNDEF") {
    // No run of cell B has an evaluated target, so B has no ratio.
    const std::vector<st::CellRun> a{ok_run(0, 2, 4), ok_run(1, 1, 4), ok_run(2, 0, 4)};
    const std::vector<st::CellRun> b{ok_run(0, 0, 0), ok_run(1, 0, 0), ok_run(2, 0, 0)};
    st::PairSpec spec;
    spec.e = 2;
    spec.form = st::Form::kRatio;
    const st::PairRow row = st::pair_row(spec, a, b, p, cache);
    CHECK(row.n_common == 3);
    CHECK_FALSE(row.diff.has_value());
    CHECK(row.method == st::CiMethod::kNone);
    CHECK_FALSE(row.warnings.boot_undef);
    CHECK(row.n_undef == 0);
  }

  SECTION("One common run: the difference only") {
    const std::vector<st::CellRun> a{ok_run(0, 3, 10), ok_run(1, 1, 10)};
    const std::vector<st::CellRun> b{ok_run(0, 1, 10)};
    st::PairSpec spec;
    spec.e = 1;
    spec.form = st::Form::kRatio;
    const st::PairRow row = st::pair_row(spec, a, b, p, cache);
    CHECK(row.n_common == 1);
    CHECK(*row.diff == 0.19999999999999998);
    CHECK(row.method == st::CiMethod::kNone);
    CHECK_FALSE(row.warnings.boot_undef);
    spec.e = 8;
    spec.form = st::Form::kMean;
    const std::vector<st::CellRun> ma{mean_run(0, 2.0)};
    const std::vector<st::CellRun> mb{mean_run(0, 1.5)};
    const st::PairRow m = st::pair_row(spec, ma, mb, p, cache);
    CHECK(*m.diff == 0.5);
    CHECK(m.method == st::CiMethod::kNone);
    CHECK_FALSE(m.p.has_value());
  }
}
