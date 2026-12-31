// SPDX-License-Identifier: MIT
// Run-level bootstrap of CH11 EQ-11-043: TV-EVL-012 (REQ-EVL-019: index columns, replicate values, percentile
// limits, paired difference, r_AB), the campaign EVAL key, the undefined-replicate rule and the index cache.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

#include "core/rng/key.hpp"
#include "eval/stats/bootstrap.hpp"
#include "eval/stats/estimators.hpp"
#include "eval/stats/metric_row.hpp"
#include "eval/stats/paired.hpp"

namespace st = sim::eval::stats;

namespace {
constexpr std::uint64_t kM = 20261023;
const std::int64_t kFailA[] = {0, 1, 0, 2, 0, 0, 3, 1};
const std::int64_t kFailB[] = {1, 1, 0, 3, 1, 0, 4, 1};

std::vector<st::RunMetric> ratio_runs(const std::int64_t* x) {
  std::vector<st::RunMetric> v(8);
  for (std::int64_t r = 0; r < 8; ++r) {
    v[static_cast<std::size_t>(r)].run = r;
    v[static_cast<std::size_t>(r)].a = static_cast<double>(x[r]);
    v[static_cast<std::size_t>(r)].b = 10.0;
    v[static_cast<std::size_t>(r)].n = 10;
    v[static_cast<std::size_t>(r)].n_targets = 10;
  }
  return v;
}
}  // namespace

TEST_CASE("Campaign EVAL stream key K(M, 2^64 - 1, 10, e, b) (TV-EVL-012 stream check, CH03 TV-EXE-002)",
          "[eval_stats][TV-EVL-012]") {
  CHECK(sim::rng::derive_key(0x0123456789ABCDEFull, sim::rng::kCampaignRun, sim::rng::Purpose::Eval, 4, 999) ==
        0xb304d7561809a7a1ull);
}

TEST_CASE("TV-EVL-012 run bootstrap: indices, replicates and percentile limits (REQ-EVL-019)",
          "[eval_stats][TV-EVL-012]") {
  const st::ResampleIndices ix(kM, 1, 8, 9999);
  const std::vector<std::vector<std::uint32_t>> first{
      {3, 3, 1, 7, 6, 6, 3, 7}, {3, 1, 5, 4, 3, 3, 0, 6}, {6, 1, 3, 2, 7, 5, 5, 4}};
  for (std::size_t b = 0; b < 3; ++b) {
    const auto rep = ix.replicate(static_cast<std::int64_t>(b + 1));
    CHECK(std::vector<std::uint32_t>(rep.begin(), rep.end()) == first[b]);
  }
  const std::vector<st::RunMetric> runs = ratio_runs(kFailA);
  CHECK(*st::estimate(st::Form::kRatio, 0.0, runs) == 0.0875);
  const auto vals = st::replicates(ix, [&](std::span<const std::uint32_t> idx) {
    return st::resample_estimate(st::Form::kRatio, 0.0, runs, idx, nullptr);
  });
  CHECK(*vals[0] == 0.1875);
  CHECK(*vals[1] == 0.125);
  CHECK(*vals[2] == 0.0875);
  const st::BootBounds b975 = st::percentile_bounds(vals, 0.025, 0.01);
  REQUIRE(b975.ok);
  CHECK(b975.n_defined == 9999);
  CHECK(b975.lo == 0.025);   // 250th
  CHECK(b975.hi == 0.1625);  // 9750th
  const st::BootBounds b95 = st::percentile_bounds(vals, 0.05, 0.01);
  REQUIRE(b95.ok);
  CHECK(b95.lo == 0.025);  // 500th
  CHECK(b95.hi == 0.15);   // 9500th
}

TEST_CASE("TV-EVL-012 paired bootstrap difference and r_AB (REQ-EVL-020)", "[eval_stats][TV-EVL-012][TST-EVL-020]") {
  // pair_row takes the candidate first and the baseline second. It returns candidate minus baseline,
  // here policy B minus policy A.
  std::vector<st::CellRun> a;
  std::vector<st::CellRun> b;
  for (const st::RunMetric& m : ratio_runs(kFailB)) a.push_back({st::RunStatus::kOk, 10, m});
  for (const st::RunMetric& m : ratio_runs(kFailA)) b.push_back({st::RunStatus::kOk, 10, m});
  st::PairSpec spec;
  spec.e = 1;
  spec.metric = "FAIL_FRAC";
  spec.form = st::Form::kRatio;
  st::StatParams p;
  p.master_seed = kM;
  st::IndexCache cache(kM, p.n_boot);
  const st::PairRow row = st::pair_row(spec, a, b, p, cache);
  CHECK(row.n_common == 8);
  CHECK(row.n_abort == 0);
  CHECK(*row.diff == 0.05000000000000002);
  REQUIRE(row.method == st::CiMethod::kBootPct);
  CHECK(std::fabs(*row.ci_lo - 0.012499999999999997) <= 1e-15);
  CHECK(std::fabs(*row.ci_hi - 0.0875) <= 1e-15);
  CHECK(*row.ci_lo == 0.012499999999999997);  // also bit-exact in this build
  CHECK(*row.ci_hi == 0.0875);
  REQUIRE(row.r_ab.has_value());
  CHECK(std::fabs(*row.r_ab - 0.9349479391) <= 1e-10 * 0.9349479391);
  CHECK(std::fabs(*row.r_ab * *row.r_ab - 6889.0 / 7881.0) <= 1e-12);
  CHECK_FALSE(row.p.has_value());  // BOOT_PCT rows carry no p
}

TEST_CASE("Undefined replicates: dropped from the ranks, W-BOOTUNDEF above the limit", "[eval_stats][bootstrap]") {
  std::vector<std::optional<double>> v;
  for (int i = 0; i < 999; ++i) v.emplace_back(static_cast<double>(i));
  v.emplace_back(std::nullopt);  // 1 of 1000 undefined: 0.1 % <= 1 %
  const st::BootBounds ok = st::percentile_bounds(v, 0.025, 0.01);
  REQUIRE(ok.ok);
  CHECK(ok.n_defined == 999);
  CHECK(ok.lo == 24.0);   // floor(1000 * 0.025) = 25th of the 999 defined
  CHECK(ok.hi == 974.0);  // ceil(1000 * 0.975) = 975th
  for (int i = 0; i < 20; ++i) v[static_cast<std::size_t>(i)] = std::nullopt;  // about 2 % undefined
  CHECK_FALSE(st::percentile_bounds(v, 0.025, 0.01).ok);
  CHECK(st::percentile_bounds(v, 0.025, 0.05).ok);
  // A rank outside [1, N']: N' = 10 at a = 0.025 gives floor(11 * 0.025) = 0.
  std::vector<std::optional<double>> few(10, 1.0);
  CHECK_FALSE(st::percentile_bounds(few, 0.025, 0.01).ok);
  // The smallest tail that a configuration allows, 0.001 / 2 (EQ-11-045), with the largest omitted share: 99 of 9999
  // replicates undefined leave N' = 9900, floor(9901 * 0.0005) = 4 and 9901 - 4 = 9897. One more is above 1 %.
  std::vector<std::optional<double>> tail(9999);
  for (std::size_t i = 99; i < tail.size(); ++i) tail[i] = static_cast<double>(i - 98);
  const st::BootBounds small = st::percentile_bounds(tail, 0.0005, 0.01);
  REQUIRE(small.ok);
  CHECK(small.n_defined == 9900);
  CHECK(small.lo == 4.0);
  CHECK(small.hi == 9897.0);
  tail[99] = std::nullopt;
  CHECK_FALSE(st::percentile_bounds(tail, 0.0005, 0.01).ok);
  // Ties are ordered by replicate number; the value is the same either way.
  std::vector<std::optional<double>> ties(9999, 0.5);
  const st::BootBounds t = st::percentile_bounds(ties, 0.025, 0.01);
  CHECK(t.ok);
  CHECK(t.lo == 0.5);
}

TEST_CASE("Percentile ranks of a = (1 - ci_level) / 2 are the exact EQ-11-043 ranks",
          "[eval_stats][bootstrap]") {
  // Replicate b has the value b, so the limits are the ranks. In binary64 (1 - 0.9) / 2 = 0.04999999999999999.
  struct Case {
    std::int64_t n_boot;
    double level;
    double lo, hi;
  };
  const Case cases[] = {{9999, 0.90, 500, 9500}, {9999, 0.80, 1000, 9000}, {9999, 0.92, 400, 9600},
                        {9999, 0.95, 250, 9750}, {999, 0.90, 50, 950},     {9999, 0.888, 560, 9440},
                        {9999, 0.937, 315, 9685}};
  for (const Case& c : cases) {
    INFO("N_boot = " << c.n_boot << ", ci_level = " << c.level);
    std::vector<std::optional<double>> v;
    for (std::int64_t b = c.n_boot; b >= 1; --b) v.emplace_back(static_cast<double>(b));
    const st::BootBounds bb = st::percentile_bounds(v, (1.0 - c.level) / 2.0, 0.01);
    REQUIRE(bb.ok);
    CHECK(bb.lo == c.lo);
    CHECK(bb.hi == c.hi);
  }
  // Decimal decision levels keep their ranks; a non-integer (N' + 1) a is floored, and the upper rank mirrors it.
  std::vector<std::optional<double>> v;
  for (int b = 1; b <= 1234; ++b) v.emplace_back(static_cast<double>(b));
  const st::BootBounds odd = st::percentile_bounds(v, 0.025, 0.01);
  CHECK(odd.lo == 30.0);    // floor(1235 * 0.025) = floor(30.875)
  CHECK(odd.hi == 1205.0);  // ceil(1235 * 0.975) = ceil(1204.125)
}

TEST_CASE("A ratio replicate with denominator 0 is undefined, not 0 (CH11 11.10 domain)", "[eval_stats][bootstrap]") {
  std::vector<st::RunMetric> runs(2);
  runs[0].run = 0;
  runs[1].run = 1;
  runs[1].a = 1.0;
  runs[1].b = 2.0;
  const std::uint32_t only0[] = {0, 0};
  const std::uint32_t mixed[] = {0, 1};
  CHECK_FALSE(st::resample_estimate(st::Form::kRatio, 0.0, runs, only0, nullptr).has_value());
  CHECK(*st::resample_estimate(st::Form::kRatio, 0.0, runs, mixed, nullptr) == 0.5);
}

TEST_CASE("IndexCache returns the same indices and respects its budget", "[eval_stats][bootstrap]") {
  st::IndexCache cache(kM, 9999, std::size_t{1} << 20);  // 1 MiB: one (e, R = 8) set takes 320 KB
  const auto r1 = cache.get(1, 8).replicate(2);
  const std::vector<std::uint32_t> keep(r1.begin(), r1.end());
  (void)cache.get(2, 8);
  (void)cache.get(3, 8);
  (void)cache.get(4, 8);  // evicts (1, 8)
  const auto again = cache.get(1, 8).replicate(2);
  CHECK(std::vector<std::uint32_t>(again.begin(), again.end()) == keep);
  CHECK(keep == std::vector<std::uint32_t>{3, 1, 5, 4, 3, 3, 0, 6});
  const st::ResampleIndices other(kM, 3, 8, 9999);  // another metric number gives another stream
  const auto o = other.replicate(2);
  CHECK(std::vector<std::uint32_t>(o.begin(), o.end()) != keep);
}

TEST_CASE("EQ-11-058: a quantile needs enough values for an interval", "[eval_stats][bootstrap]") {
  // max(p, 1 - p)^n <= a: 0.5^6 = 0.0156 and 0.95^72 = 0.0249 are the first powers below 0.025.
  CHECK_FALSE(st::quantile_has_interval(0.5, 5, 0.025));
  CHECK(st::quantile_has_interval(0.5, 6, 0.025));
  CHECK_FALSE(st::quantile_has_interval(0.95, 71, 0.025));
  CHECK(st::quantile_has_interval(0.95, 72, 0.025));
  CHECK(st::quantile_has_interval(0.05, 72, 0.025));
  CHECK_FALSE(st::quantile_has_interval(0.05, 71, 0.025));
  CHECK_FALSE(st::quantile_has_interval(1.0, 1'000'000'000'000, 0.025));  // a maximum never has one
  CHECK_FALSE(st::quantile_has_interval(0.5, 0, 0.025));
}

TEST_CASE("DESC rows: BOOT_PCT and DEC_MAX for multi-target cells, CP for single-target metrics 1-7 and 63",
          "[eval_stats][rows]") {
  st::StatParams p;
  p.master_seed = kM;
  st::IndexCache cache(kM, p.n_boot);
  st::CellInfo cell;
  cell.n_ok = 8;
  st::RowSpec spec;
  spec.e = 1;
  spec.metric = "FAIL_FRAC";
  const std::vector<st::RunMetric> runs = ratio_runs(kFailA);
  const st::MetricRow row = st::desc_row(cell, spec, runs, p, cache);
  CHECK(*row.estimate == 0.0875);
  // Eight runs with 7 failures are too few for the bootstrap alone: the limits of TV-EVL-012 at 0.025 on each side.
  CHECK(row.method == st::CiMethod::kDecMax);
  CHECK(std::fabs(*row.ci_lo - 0.0222279637) <= 1e-10);
  CHECK(std::fabs(*row.ci_hi - 0.2181353664) <= 1e-10);
  CHECK(*row.ci_level == 0.95);
  CHECK(row.n_runs == 8);
  CHECK(row.n_targets == 80);
  CHECK(row.n_samples == 80);
  CHECK_FALSE(row.decision.has_value());

  // The same counts as a metric that is no target fraction: the bootstrap limits of EQ-11-043 at any number of runs.
  st::RowSpec ratio = spec;
  ratio.e = 27;
  const st::MetricRow boot = st::desc_row(cell, ratio, runs, p, cache);
  CHECK(boot.method == st::CiMethod::kBootPct);
  CHECK(*boot.ci_lo <= 0.0875);
  CHECK(*boot.ci_hi >= 0.0875);

  // Single-target cell: 200 runs, 3 failures -> CP [L_0.025, U_0.025](3, 200).
  std::vector<st::RunMetric> single(200);
  for (std::int64_t r = 0; r < 200; ++r) {
    single[static_cast<std::size_t>(r)].run = r;
    single[static_cast<std::size_t>(r)].a = r < 3 ? 1.0 : 0.0;
    single[static_cast<std::size_t>(r)].b = 1.0;
    single[static_cast<std::size_t>(r)].n_targets = 1;
  }
  cell.single_target = true;
  const st::MetricRow cp = st::desc_row(cell, spec, single, p, cache);
  CHECK(cp.method == st::CiMethod::kCp);
  CHECK(std::fabs(*cp.ci_hi - 0.0432082819) <= 1e-10);
  CHECK(std::fabs(*cp.ci_lo - 0.0031041076) <= 1e-10);
  spec.e = 10;  // not a CP metric: bootstrap even in a single-target cell
  spec.form = st::Form::kRms;
  CHECK(st::desc_row(cell, spec, single, p, cache).method == st::CiMethod::kBootPct);
  spec.e = 31;  // maximum rows have no interval
  spec.form = st::Form::kQuant;
  spec.p = 1.0;
  spec.no_interval = true;
  CHECK(st::desc_row(cell, spec, single, p, cache).method == st::CiMethod::kNone);
  // R = 1: point estimate only.
  st::RowSpec one;
  one.e = 1;
  const std::vector<st::RunMetric> lone(runs.begin(), runs.begin() + 1);
  const st::MetricRow r1 = st::desc_row(cell, one, lone, p, cache);
  CHECK(r1.method == st::CiMethod::kNone);
  CHECK(*r1.estimate == 0.0);
}
