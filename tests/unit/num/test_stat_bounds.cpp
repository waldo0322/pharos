// SPDX-License-Identifier: MIT
// INF-NUM-v1 N13 BINOM-BOUND and N14 T-QUANT (CH03 3.10 via CH11 EQ-11-042, EQ-11-047). Their test
// vectors are in CH11: TV-EVL-007 (Clopper-Pearson), the t-quantile part of TV-EVL-010, and the CP
// values quoted in TV-EVL-009 and TV-EVL-025.
#include <cmath>
#include <cstdint>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "core/num/stat_bounds.hpp"
#include "num_test_util.hpp"

using sim::num::Status;

TEST_CASE("TV-EVL-007 Clopper-Pearson limits, abs 1e-10", "[num][N13][TV-EVL-007][TST-EVL-017]") {
  struct Row {
    std::int64_t x, n;
    double a, u, l;
  };
  const Row rows[] = {
      {0, 50, 0.05, 0.0581550791, 0.0},          {0, 74, 0.05, 0.0396743839, 0.0},
      {0, 91, 0.025, 0.0397264977, 0.0},         {3, 200, 0.05, 0.0383097085, 0.0041006133},
      {3, 200, 0.025, 0.0432082819, 0.0031041076}, {2, 200, 0.025, 0.0356546684, 0.0012133490},
      {29, 1000, 0.05, 0.0393318759, 0.0208219917}, {26, 1000, 0.025, 0.0378651225, 0.0170527863},
      {27, 1000, 0.025, 0.0390417468, 0.0178669059}, {8, 200, 0.025, 0.0772919682, 0.0174248090},
      {40, 1000, 0.025, 0.0540726968, 0.0287276253}, {15, 200, 0.025, 0.1206842254, 0.0425828037},
      {16, 200, 0.025, 0.1266648560, 0.0464176084}, {56, 1000, 0.025, 0.0721077463, 0.0425755497},
      {57, 1000, 0.025, 0.0732227295, 0.0434535819},
  };
  for (const Row& r : rows) {
    INFO("x = " << r.x << ", n = " << r.n << ", a = " << r.a);
    const auto u = sim::num::cp_upper(r.x, r.n, r.a);
    const auto l = sim::num::cp_lower(r.x, r.n, r.a);
    REQUIRE(u.status == Status::Ok);
    REQUIRE(l.status == Status::Ok);
    CHECK(std::fabs(u.value - r.u) <= 1e-10);
    CHECK(std::fabs(l.value - r.l) <= 1e-10);
  }
}

TEST_CASE("TV-EVL-007 decision thresholds and other quoted CP values", "[num][N13][TST-EVL-017]") {
  // largest x with U <= 0.04 and smallest x with L > 0.04 (the decision thresholds of TV-EVL-007)
  struct Th {
    std::int64_t n;
    double a;
    std::int64_t pass_max;  // -1: no x passes
    std::int64_t fail_min;
  };
  const Th th[] = {{200, 0.05, 3, 14}, {1000, 0.05, 29, 51}, {200, 0.025, 2, 15}, {1000, 0.025, 27, 54},
                   {50, 0.05, -1, 5}};
  for (const Th& t : th) {
    INFO("n = " << t.n << ", a = " << t.a);
    std::int64_t pass_max = -1;
    std::int64_t fail_min = -1;
    for (std::int64_t x = 0; x <= t.n; ++x) {
      if (sim::num::cp_upper(x, t.n, t.a).value <= 0.04) pass_max = x;
      if (fail_min < 0 && sim::num::cp_lower(x, t.n, t.a).value > 0.04) fail_min = x;
    }
    CHECK(pass_max == t.pass_max);
    CHECK(fail_min == t.fail_min);
  }
  // TV-EVL-025 and TV-EVL-009 quoted values (10 decimals)
  CHECK(std::fabs(sim::num::cp_upper(27, 990, 0.025).value - 0.0394336345) <= 1e-10);
  CHECK(std::fabs(sim::num::cp_upper(37, 1000, 0.025).value - 0.0506411231) <= 1e-10);
  CHECK(std::fabs(sim::num::cp_upper(228, 6250, 0.025).value - 0.0414294624) <= 1e-10);
  // end values and domain
  CHECK(sim::num::cp_upper(5, 5, 0.05).value == 1.0);
  CHECK(sim::num::cp_lower(0, 5, 0.05).value == 0.0);
  CHECK(sim::num::cp_upper(6, 5, 0.05).status == Status::OutOfDomain);
  CHECK(sim::num::cp_lower(1, 0, 0.05).status == Status::OutOfDomain);
  CHECK(sim::num::cp_upper(0, -1, 0.05).status == Status::OutOfDomain);
  CHECK(sim::num::cp_lower(-1, 3, 0.05).status == Status::OutOfDomain);
  CHECK(sim::num::cp_upper(1, 3, 1.0).status == Status::OutOfDomain);
  CHECK(sim::num::cp_lower(1, 3, 0.0).status == Status::OutOfDomain);
  // binomial CDF of the log-domain sum: Pr[Bin(4, 0.5) <= 1] = 5/16
  CHECK(std::fabs(sim::num::binom_cdf(1, 4, 0.5) - 0.3125) <= 1e-16);
  // x = n: the full sum is 1 up to rounding; min(1, .) only caps from above (cp_upper handles x = n)
  CHECK(std::fabs(sim::num::binom_cdf(4, 4, 0.3) - 1.0) <= 1e-15);
  CHECK(sim::num::binom_cdf(4, 4, 0.3) <= 1.0);
}

TEST_CASE("N13: an empty decision cell has U_a(0,0) = 1 and L_a(0,0) = 0", "[num][N13]") {
  // CH11 EQ-11-042 and the W-EMPTYCELL rule: a cell with N = 0 is UNDECIDED, not an E-NUM.
  for (const double a : {0.05, 0.025}) {
    INFO("a = " << a);
    const auto u = sim::num::cp_upper(0, 0, a);
    const auto l = sim::num::cp_lower(0, 0, a);
    REQUIRE(u.status == Status::Ok);
    REQUIRE(l.status == Status::Ok);
    CHECK(u.value == 1.0);
    CHECK(l.value == 0.0);
  }
}

TEST_CASE("TV-EVL-010 t quantiles, rel 1e-9", "[num][N14][TV-EVL-010][TST-EVL-020]") {
  struct Row {
    std::int64_t df;
    double q, t;
  };
  const Row rows[] = {
      {4, 0.95, 2.1318467863},   {4, 0.975, 2.7764451052},   {4, 0.995, 4.6040948713},
      {49, 0.95, 1.6765508926},  {49, 0.975, 2.0095752371},  {49, 0.995, 2.6799519736},
      {199, 0.95, 1.6525467462}, {199, 0.975, 1.9719565443}, {199, 0.995, 2.6007602161},
      {999, 0.95, 1.6463803454}, {999, 0.975, 1.9623414611}, {999, 0.995, 2.5807596373},
      {11, 0.95, 1.7958848187},  // TOST row of TV-EVL-010
  };
  for (const Row& r : rows) {
    INFO("df = " << r.df << ", q = " << r.q);
    const auto t = sim::num::t_quantile(r.q, r.df);
    REQUIRE(t.status == Status::Ok);
    CHECK(numtest::rel_diff(t.value, r.t) <= 1e-9);
  }
  // CDF closed form: df = 1 is Cauchy, df = 2 has F = 1/2 + x / (2 sqrt(2 + x^2))
  CHECK(std::fabs(sim::num::t_cdf(1.0, 1) - 0.75) <= 1e-15);
  CHECK(std::fabs(sim::num::t_cdf(1.5, 2) - (0.5 + 1.5 / (2.0 * std::sqrt(2.0 + 2.25)))) <= 1e-15);
  CHECK(sim::num::t_cdf(0.0, 7) == 0.5);
  CHECK(std::fabs(sim::num::t_cdf(-2.0, 5) + sim::num::t_cdf(2.0, 5) - 1.0) <= 1e-15);
  // A above 1 is set to 1 (EQ-11-047): the uncapped closed form gives 1 + 2^-52 at these points
  for (const auto& [x, df] : {std::pair{100.0, std::int64_t{16}}, std::pair{50.0, std::int64_t{20}},
                              std::pair{20.0, std::int64_t{29}}, std::pair{1000.0, std::int64_t{30}}}) {
    INFO("x = " << x << ", df = " << df);
    CHECK(sim::num::t_cdf(x, df) == 1.0);
    CHECK(sim::num::t_cdf(-x, df) == 0.0);
  }
  CHECK(sim::num::t_quantile(0.5, 4).status == Status::OutOfDomain);
}
