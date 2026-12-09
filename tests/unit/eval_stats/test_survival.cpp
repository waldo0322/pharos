// SPDX-License-Identifier: MIT
// Cell survival estimates: TV-EVL-011 (EQ-11-017, EQ-11-018, REQ-EVL-021) and TV-EVL-023 (EQ-11-055), with the
// exact median tie, the KM / AJ row intervals against an independent run bootstrap and the empty sample set.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <utility>
#include <vector>

#include "eval/stats/metric_row.hpp"
#include "eval/stats/survival.hpp"

namespace st = sim::eval::stats;

namespace {
constexpr std::uint8_t kF1 = 1, kF2a = 2, kF2b = 3, kF3 = 4;
st::SurvivalSample ev(double s, std::uint8_t cause) { return {static_cast<std::int64_t>(s * 1e6), true, cause}; }
st::SurvivalSample cens(double s) { return {static_cast<std::int64_t>(s * 1e6), false, 0}; }
}  // namespace

TEST_CASE("TV-EVL-011 Kaplan-Meier and Aalen-Johansen", "[eval_stats][TV-EVL-011][TST-EVL-021]") {
  const std::vector<st::SurvivalSample> s{ev(12.0, kF1),  ev(30.5, kF2b), cens(30.5),    ev(45.0, kF1), ev(45.0, kF3),
                                          cens(60.0),     ev(75.25, kF2a), cens(90.0),   ev(120.0, kF1), cens(150.0)};
  const std::vector<st::KmStep> k = st::kaplan_meier(s);
  REQUIRE(k.size() == 5);
  struct Row {
    double u;
    std::int64_t n, d;
    double s, f1, f2a, f2b, f3;
  };
  const Row rows[] = {
      {12.0, 10, 1, 0.9000000000, 0.1000000000, 0, 0, 0},
      {30.5, 9, 1, 0.8000000000, 0.1000000000, 0, 0.1000000000, 0},
      {45.0, 7, 2, 0.5714285714, 0.2142857143, 0, 0.1000000000, 0.1142857143},
      {75.25, 4, 1, 0.4285714286, 0.2142857143, 0.1428571429, 0.1000000000, 0.1142857143},
      {120.0, 2, 1, 0.2142857143, 0.4285714286, 0.1428571429, 0.1000000000, 0.1142857143},
  };
  for (std::size_t i = 0; i < 5; ++i) {
    INFO("u = " << rows[i].u);
    CHECK(k[i].u_us == static_cast<std::int64_t>(rows[i].u * 1e6));
    CHECK(k[i].n_at_risk == rows[i].n);  // the censoring at 30.5 s stays in that risk set (n = 9)
    CHECK(k[i].d == rows[i].d);
    CHECK(std::fabs(k[i].s - rows[i].s) <= 1e-10);
    CHECK(std::fabs(k[i].cif[kF1] - rows[i].f1) <= 1e-10);
    CHECK(std::fabs(k[i].cif[kF2a] - rows[i].f2a) <= 1e-10);
    CHECK(std::fabs(k[i].cif[kF2b] - rows[i].f2b) <= 1e-10);
    CHECK(std::fabs(k[i].cif[kF3] - rows[i].f3) <= 1e-10);
    CHECK(k[i].cif[0] == 0.0);
    double sum = k[i].s;
    for (double c : k[i].cif) sum += c;
    CHECK(std::fabs(sum - 1.0) <= 1e-12);  // sum_q CIF_q + S = 1
  }
  CHECK(st::survival_at(k, 0) == 1.0);
  CHECK(st::survival_at(k, 44'999'999) == k[1].s);
  CHECK(st::survival_at(k, 200'000'000) == k[4].s);
  CHECK(st::cif_at(k, kF3, 50'000'000) == k[2].cif[kF3]);
  CHECK(st::cif_at(k, kF1, 0) == 0.0);
}

TEST_CASE("TV-EVL-023 Kaplan-Meier median of a delay", "[eval_stats][TV-EVL-023]") {
  const std::vector<st::SurvivalSample> s{{201000, true, 0}, {302000, true, 0}, {302000, false, 0},
                                          {450000, true, 0}, {600000, false, 0}, {900000, true, 0}};
  const std::vector<st::KmStep> k = st::kaplan_meier(s);
  REQUIRE(k.size() == 4);
  CHECK(k[0].n_at_risk == 6);
  CHECK(k[1].n_at_risk == 5);
  CHECK(k[2].n_at_risk == 3);
  CHECK(k[3].n_at_risk == 1);
  CHECK(std::fabs(k[0].s - 5.0 / 6.0) <= 1e-15);
  CHECK(std::fabs(k[1].s - 2.0 / 3.0) <= 1e-15);
  CHECK(std::fabs(k[2].s - 4.0 / 9.0) <= 1e-15);
  CHECK(k[3].s == 0.0);
  CHECK(*st::km_median(s) == 450000);
  const std::vector<st::SurvivalSample> none{{201000, true, 0}, {300000, false, 0}, {300000, false, 0},
                                             {300000, false, 0}, {300000, false, 0}, {300000, false, 0}};
  CHECK_FALSE(st::km_median(none).has_value());  // S stops at 5/6: no median
  CHECK_FALSE(st::km_median({}).has_value());
}

namespace {
std::vector<st::SurvivalSample> delays(std::initializer_list<std::pair<std::int64_t, bool>> v) {
  std::vector<st::SurvivalSample> out;
  for (const auto& [t, e] : v) out.push_back({t, e, 0});
  return out;
}
}  // namespace

TEST_CASE("EQ-11-055 median: a tie S-hat = 1/2 is decided exactly, not on the binary64 product",
          "[eval_stats][TV-EVL-023]") {
  // n distinct uncensored delays, n even: S-hat = 1/2 exactly after n/2 events, so the median is the (n/2)-th delay.
  // The binary64 product is above 0.5 there for n = 24, 28, 30, ... (median one delay too late without the exact rule).
  for (std::int64_t n = 2; n <= 400; n += 2) {
    std::vector<st::SurvivalSample> s;
    for (std::int64_t i = 1; i <= n; ++i) s.push_back({1000 * i, true, 0});
    INFO("n = " << n);
    REQUIRE(st::km_median(s).has_value());
    CHECK(*st::km_median(s) == 1000 * (n / 2));
  }
  // 12 events with ties: S-hat = 2/3, 7/12, 1/2 at 3000 us.
  const auto ties = delays({{1000, true}, {1000, true}, {1000, true}, {1000, true}, {2000, true}, {3000, true},
                            {4000, true}, {4000, true}, {4000, true}, {4000, true}, {5000, true}, {6000, true}});
  CHECK(*st::km_median(ties) == 3000);
  // TV-EVL-023 style with censoring at an event time: S-hat = 4/5, 3/5, 1/2, 1/3, 0; the product at 3000 us is
  // 0.8 * 0.75 * fl(5/6) = 0.5000000000000001.
  const auto tv = delays({{1000, true}, {1000, true}, {2000, true}, {2000, true}, {3000, false}, {3000, false},
                          {3000, true}, {5000, true}, {6000, true}, {6000, true}});
  const std::vector<st::KmStep> k = st::kaplan_meier(tv);
  REQUIRE(k.size() == 5);
  CHECK(k[2].u_us == 3000);
  CHECK(k[2].s > 0.5);
  CHECK(std::fabs(k[2].s - 0.5) <= 1e-15);
  CHECK(*st::km_median(tv) == 3000);
  // Two blocks (censorings between the event times): S-hat = (10/15)(6/8) = 1/2 at 5000 us; the product is
  // 0.5000000000000001 there.
  const auto blocks = delays({{1000, true}, {2000, false}, {2000, true}, {2000, true}, {2000, true}, {2000, true},
                              {3000, false}, {4000, true}, {5000, false}, {5000, true}, {6000, true}, {6000, true},
                              {6000, true}, {6000, true}, {7000, true}});
  const std::vector<st::KmStep> kb = st::kaplan_meier(blocks);
  REQUIRE(kb.size() == 6);
  CHECK(kb[3].u_us == 5000);
  CHECK(kb[3].s > 0.5);
  CHECK(*st::km_median(blocks) == 5000);
}

TEST_CASE("KM / AJ row intervals against an independent exact run bootstrap",
          "[eval_stats][rows]") {
  // Expected: own Python reference with exact fractions for S-hat and CIF-hat, an own CH03 key stream
  // (M = 20261023, N_boot = 9999) and exact EQ-11-043 ranks.
  constexpr std::int64_t kS = 1'000'000;
  const std::vector<std::vector<st::SurvivalSample>> samples{
      {{3 * kS, true, kF1}, {12 * kS, false, 0}, {25 * kS, true, kF2a}},
      {{8 * kS, true, kF1}, {8 * kS, false, 0}, {30 * kS, false, 0}, {15 * kS, true, kF2b}},
      {{2 * kS, true, kF2a}, {18 * kS, true, kF1}, {40 * kS, false, 0}},
      {{22 * kS, false, 0}, {5 * kS, true, kF1}},
      {{11 * kS, true, kF3}, {19 * kS, false, 0}, {9 * kS, true, kF1}, {35 * kS, true, kF2a}},
      {{14 * kS, false, 0}, {16 * kS, true, kF1}, {28 * kS, false, 0}},
  };
  std::vector<st::RunSurvival> runs;
  for (std::size_t r = 0; r < samples.size(); ++r) {
    runs.push_back({static_cast<std::int64_t>(r), samples[r], static_cast<std::int64_t>(samples[r].size())});
  }
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  st::CellInfo cell;
  cell.n_ok = 6;
  st::SurvivalSpec spec;
  spec.e = 103;
  spec.tau_us = 20 * kS;
  const st::MetricRow km = st::survival_row(cell, spec, runs, p, cache);
  REQUIRE(km.method == st::CiMethod::kBootPct);
  CHECK(std::fabs(*km.estimate - 0.47368421052631576) <= 1e-15);  // 9/19
  CHECK(std::fabs(*km.ci_lo - 0.39669421487603307) <= 1e-15);
  CHECK(std::fabs(*km.ci_hi - 0.5625) <= 1e-15);
  CHECK(km.n_runs == 6);
  CHECK(km.n_samples == 19);
  spec.e = 212;  // CIF-hat of F1 at report time j = 2
  const st::MetricRow aj = st::survival_row(cell, spec, runs, p, cache);
  REQUIRE(aj.method == st::CiMethod::kBootPct);
  CHECK(std::fabs(*aj.estimate - 0.34962406015037595) <= 1e-15);
  CHECK(std::fabs(*aj.ci_lo - 0.2871900826446281) <= 1e-15);
  CHECK(std::fabs(*aj.ci_hi - 0.43434343434343436) <= 1e-15);
}

TEST_CASE("KM / AJ rows without samples: no value, and replicates without samples are dropped",
          "[eval_stats][rows]") {
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  st::CellInfo cell;
  cell.n_ok = 3;
  st::SurvivalSpec spec;
  spec.e = 101;
  spec.metric = "KM_S_1";
  spec.tau_us = 20'000'000;
  std::vector<st::RunSurvival> empty(3);
  for (std::int64_t r = 0; r < 3; ++r) empty[static_cast<std::size_t>(r)].run = r;
  const st::MetricRow none = st::survival_row(cell, spec, empty, p, cache);
  CHECK_FALSE(none.estimate.has_value());
  CHECK(none.method == st::CiMethod::kNone);
  CHECK(none.warnings.empty_cell);
  spec.e = 211;
  CHECK_FALSE(st::survival_row(cell, spec, empty, p, cache).estimate.has_value());
  spec.e = 74;
  CHECK_FALSE(st::survival_row(cell, spec, empty, p, cache).estimate.has_value());

  // Run 0 has S-hat(20 s) = (3/4)(2/3) = 1/2 on its own and on any number of copies; run 1 has no sample. A quarter
  // of the replicates draw run 1 twice: they are undefined, not S* = 1.
  std::vector<st::RunSurvival> half(2);
  half[0].run = 0;
  half[0].n_targets = 4;
  half[0].samples = {{1'000'000, true, 1}, {2'000'000, true, 1}, {30'000'000, false, 0}, {30'000'000, false, 0}};
  half[1].run = 1;
  spec.e = 101;
  const st::MetricRow strict = st::survival_row(cell, spec, half, p, cache);
  CHECK(*strict.estimate == 0.5);
  CHECK(strict.warnings.boot_undef);  // about 25 % undefined > 1 %
  CHECK(strict.method == st::CiMethod::kNone);
  st::StatParams loose = p;
  loose.bootundef_max_frac = 0.5;
  const st::MetricRow row = st::survival_row(cell, spec, half, loose, cache);
  REQUIRE(row.method == st::CiMethod::kBootPct);
  CHECK(*row.ci_lo == 0.5);
  CHECK(*row.ci_hi == 0.5);
}

TEST_CASE("KM / AJ DESC rows over runs: point value on pooled targets, run bootstrap interval", "[eval_stats][rows]") {
  std::vector<st::RunSurvival> runs(4);
  for (std::int64_t r = 0; r < 4; ++r) {
    runs[static_cast<std::size_t>(r)].run = r;
    runs[static_cast<std::size_t>(r)].n_targets = 3;
    for (std::int64_t i = 0; i < 3; ++i) {
      const bool e = (r + i) % 2 == 0;
      runs[static_cast<std::size_t>(r)].samples.push_back({(10 + 7 * i + r) * 1'000'000, e, kF1});
    }
  }
  st::StatParams p;
  st::IndexCache cache(20261023, p.n_boot);
  st::CellInfo cell;
  cell.n_ok = 4;
  st::SurvivalSpec spec;
  spec.e = 101;
  spec.metric = "KM_S_1";
  spec.tau_us = 20'000'000;
  const st::MetricRow row = st::survival_row(cell, spec, runs, p, cache);
  std::vector<st::SurvivalSample> pooled;
  for (const auto& r : runs) pooled.insert(pooled.end(), r.samples.begin(), r.samples.end());
  CHECK(*row.estimate == st::survival_at(st::kaplan_meier(pooled), spec.tau_us));
  CHECK(row.form == st::Form::kKm);
  CHECK(row.method == st::CiMethod::kBootPct);
  CHECK(*row.ci_lo <= *row.estimate);
  CHECK(*row.ci_hi >= *row.estimate);
  CHECK(row.n_runs == 4);
  CHECK(row.n_samples == 12);
  spec.e = 211;  // CIF of F1 (q' = 1) at report time j = 1
  const st::MetricRow aj = st::survival_row(cell, spec, runs, p, cache);
  CHECK(aj.form == st::Form::kAj);
  CHECK(*aj.estimate == st::cif_at(st::kaplan_meier(pooled), 1, spec.tau_us));
}
