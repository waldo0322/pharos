// SPDX-License-Identifier: MIT
// Unit tests of src/eval/stats/estimators: CH11 EQ-11-040 forms and the EQ-11-041 quantile rule (incl. the
// TV-EVL-015 lateness quantiles of REQ-EVL-026).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <pharos/rng.hpp>

#include "eval/stats/estimators.hpp"

namespace st = sim::eval::stats;

TEST_CASE("EQ-11-041 nearest-rank quantile uses std::ceil(p * n) in binary64", "[eval_stats][quantile]") {
  // The rule is normative as written: p = 0.07, n = 100 gives rank 8 (one above the exact ceiling 7).
  CHECK(st::quantile_rank(100, 0.07) == 8);
  CHECK(st::quantile_rank(10, 0.0) == 1);
  CHECK(st::quantile_rank(10, 1.0) == 10);
  // The default levels agree with the exact ceiling for n <= 200 000 (11.10.2); spot range checked here.
  for (std::int64_t n = 1; n <= 20000; ++n) {
    CHECK(st::quantile_rank(n, 0.5) == (n + 1) / 2);
    const std::int64_t exact95 = (95 * n + 99) / 100;
    const std::int64_t exact975 = (975 * n + 999) / 1000;
    const std::int64_t exact025 = (25 * n + 999) / 1000;
    if (st::quantile_rank(n, 0.95) != exact95 || st::quantile_rank(n, 0.975) != exact975 ||
        st::quantile_rank(n, 0.025) != exact025) {
      FAIL("default quantile level differs from the exact ceiling at n = " << n);
    }
  }
  const std::vector<double> v{1.0, 2.0, 2.0, 5.0, 9.0};
  CHECK(st::quantile_sorted(v, 0.0) == 1.0);
  CHECK(st::quantile_sorted(v, 0.5) == 2.0);
  CHECK(st::quantile_sorted(v, 0.61) == 5.0);
  CHECK(st::quantile_sorted(v, 1.0) == 9.0);
}

TEST_CASE("TV-EVL-015 lateness quantiles of the TRACK jobs (REQ-EVL-026)", "[eval_stats][TV-EVL-015]") {
  // TRACK jobs 1, 2, 3, 4, 5, 7: l_j = f_j - d_j. Split over two runs to exercise the pooled QUANT form.
  const std::vector<double> run0{-249000.0, -249000.0, 500.0};    // track 1 jobs 1, 3, 5 (ascending)
  const std::vector<double> run1{-743000.0, -497000.0, 700.0};    // jobs 4, 2, 7
  std::vector<st::RunMetric> runs(2);
  runs[0].run = 0;
  runs[0].samples = run0;
  runs[1].run = 1;
  runs[1].samples = run1;
  CHECK(*st::estimate(st::Form::kQuant, 0.5, runs) == -249000.0);
  CHECK(*st::estimate(st::Form::kQuant, 0.95, runs) == 700.0);
  CHECK(*st::estimate(st::Form::kQuant, 0.99, runs) == 700.0);
  CHECK(*st::estimate(st::Form::kQuant, 1.0, runs) == 700.0);
}

TEST_CASE("EQ-11-040 RATIO, RMS and MEAN forms", "[eval_stats][forms]") {
  std::vector<st::RunMetric> runs(3);
  for (int i = 0; i < 3; ++i) runs[static_cast<std::size_t>(i)].run = i;
  runs[0].a = 2.0;
  runs[0].b = 3.0;
  runs[1].a = 1.0;
  runs[1].b = 2.0;
  runs[2].a = 2.0;
  runs[2].b = 3.0;
  CHECK(*st::estimate(st::Form::kRatio, 0.0, runs) == 5.0 / 8.0);  // TV-EVL-019 metric 1: (2,3), (1,2), (2,3)
  CHECK(*st::estimate(st::Form::kRms, 0.0, runs) == std::sqrt(5.0 / 8.0));
  runs[0].has_y = true;
  runs[0].y = 1.0;
  runs[1].has_y = true;
  runs[1].y = 1.0;
  runs[2].has_y = true;
  runs[2].y = 2.0;
  CHECK(*st::estimate(st::Form::kMean, 0.0, runs) == 4.0 / 3.0);  // TV-EVL-019 S_omega = 4/3
  runs[1].has_y = false;                                          // MEAN uses only the runs with a defined y
  CHECK(*st::estimate(st::Form::kMean, 0.0, runs) == 1.5);

  std::vector<st::RunMetric> empty(2);
  empty[1].run = 1;
  CHECK_FALSE(st::estimate(st::Form::kRatio, 0.0, empty).has_value());  // denominator 0: no value (W-EMPTYCELL)
  CHECK_FALSE(st::estimate(st::Form::kMean, 0.0, empty).has_value());   // no run with y: no value
  CHECK_FALSE(st::estimate(st::Form::kQuant, 0.5, empty).has_value());

  std::vector<st::RunMetric> unordered(2);
  unordered[0].run = 5;
  unordered[1].run = 3;
  CHECK_THROWS_AS(st::estimate(st::Form::kRatio, 0.0, unordered), st::StatsError);
}

TEST_CASE("QuantPool order statistics equal the materialized multiset union", "[eval_stats][quantile]") {
  sim::rng::Stream rs(0x5eed);
  for (int trial = 0; trial < 40; ++trial) {
    const std::int64_t r = 1 + rs.uniform_int(0, 9);
    std::vector<std::vector<double>> store(static_cast<std::size_t>(r));
    std::vector<st::RunMetric> runs(static_cast<std::size_t>(r));
    for (std::int64_t i = 0; i < r; ++i) {
      const std::int64_t k = rs.uniform_int(0, 12);
      auto& s = store[static_cast<std::size_t>(i)];
      for (std::int64_t j = 0; j < k; ++j) s.push_back(static_cast<double>(rs.uniform_int(-20, 20)));
      std::sort(s.begin(), s.end());
      runs[static_cast<std::size_t>(i)].run = i;
      runs[static_cast<std::size_t>(i)].samples = s;
    }
    const st::QuantPool pool(runs);
    std::vector<std::int64_t> count(static_cast<std::size_t>(r));
    for (auto& c : count) c = rs.uniform_int(0, 3);
    std::vector<double> u;
    for (std::int64_t i = 0; i < r; ++i) {
      for (std::int64_t c = 0; c < count[static_cast<std::size_t>(i)]; ++c) {
        u.insert(u.end(), store[static_cast<std::size_t>(i)].begin(), store[static_cast<std::size_t>(i)].end());
      }
    }
    std::sort(u.begin(), u.end());
    for (const double p : {0.0, 0.025, 0.5, 0.95, 0.975, 1.0}) {
      const auto q = pool.quantile(count, p);
      if (u.empty()) {
        CHECK_FALSE(q.has_value());
      } else {
        REQUIRE(q.has_value());
        CHECK(*q == st::quantile_sorted(u, p));
      }
    }
  }
}

TEST_CASE("EQ-11-041 outside its domain: p > 1 is an error, not a read past the end", "[eval_stats][quantile]") {
  const std::vector<double> v{1.0, 2.0, 3.0};
  CHECK(st::quantile_sorted(v, 1.0) == 3.0);
  CHECK_THROWS_AS(st::quantile_sorted(v, 1.0000000000000002), st::StatsError);
  std::vector<st::RunMetric> runs(1);
  runs[0].samples = v;
  const st::QuantPool pool(runs);
  const std::int64_t one[] = {1};
  CHECK(*pool.quantile(one, 1.0) == 3.0);
  CHECK_THROWS_AS(pool.quantile(one, 1.5), st::StatsError);
}
