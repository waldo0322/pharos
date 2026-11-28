// SPDX-License-Identifier: MIT
// The rest of src/core/num/: CH06 6.4.5 bw_table_read and its [D] facts, CH02 2.4b.4 check_finite, the
// fixed INF-NUM-v1 parameters and the rule tokens.
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <regex>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "core/constants.hpp"
#include "core/num/bw_table.hpp"
#include "core/num/finite.hpp"
#include "core/num/params.hpp"
#include "core/num/status.hpp"
#include "num_test_util.hpp"

using numtest::bits;
using sim::num::Status;

TEST_CASE("CH06 6.4.5 bw_table_read: constants and end rules", "[num][bw_table]") {
  const double k_d2r = sim::constants::PI / 180.0;  // CH04 EQ-04-012
  CHECK(bits(sim::num::kBwTableStep) == bits(0.1 * k_d2r));
  CHECK(bits(sim::num::kBwTableX60) == bits(60.0 * k_d2r));
  CHECK(sim::num::kBwTableStep == 0.0017453292519943296);
  CHECK(sim::num::kBwTableX60 == 1.0471975511965976);
  // [D] node 600 * H is one ulp above X60
  CHECK(numtest::ulp_diff(600.0 * sim::num::kBwTableStep, sim::num::kBwTableX60) == 1);
  CHECK(600.0 * sim::num::kBwTableStep > sim::num::kBwTableX60);
  // the largest a below X60 maps below cell 600
  const double below = std::nextafter(sim::num::kBwTableX60, 0.0);
  CHECK(below / sim::num::kBwTableStep < 600.0);

  std::array<double, 601> t{};
  for (std::size_t i = 0; i < t.size(); ++i) t[i] = 0.03 + 1e-5 * static_cast<double>(i);
  CHECK(sim::num::bw_table_read(t, sim::num::kBwTableX60) == t[600]);
  CHECK(sim::num::bw_table_read(t, -sim::num::kBwTableX60 - 1e-9) == t[600]);  // |x| beyond 60 deg
  CHECK(sim::num::bw_table_read(t, 0.0) == t[0]);
  // symmetric in x, linear between nodes
  const double x = 12.34 * k_d2r;
  CHECK(bits(sim::num::bw_table_read(t, x)) == bits(sim::num::bw_table_read(t, -x)));
  const double q = x / sim::num::kBwTableStep;
  CHECK(std::fabs(sim::num::bw_table_read(t, x) - (0.03 + 1e-5 * q)) <= 1e-15);
  const double v = sim::num::bw_table_read(t, below);
  CHECK(v >= t[599]);
  CHECK(v <= t[600]);
}

TEST_CASE("CH02 2.4b.4 check_finite: index of the first NaN or Inf, else -1", "[num][finite]") {
  const double ok[3] = {1.0, -0.0, 1e308};
  CHECK(sim::num::check_finite(ok) == -1);
  const double bad[4] = {1.0, 2.0, std::numeric_limits<double>::infinity(), std::nan("")};
  CHECK(sim::num::check_finite(bad) == 2);
  CHECK(sim::num::check_finite(std::span<const double>{}) == -1);
}

TEST_CASE("INF-NUM-v1 internal constants and rule tokens", "[num]") {
  CHECK(sim::num::kEtaRelTol == 1e-14);
  CHECK(sim::num::kEtaMaxIter == 100);
  CHECK(sim::num::kSeriesTailTol == 1e-17);
  CHECK(sim::num::kSeriesMaxTerms == 100000);
  CHECK(sim::num::kFminMaxIter == 500);
  CHECK(sim::num::kBisectMaxIter == 200);
  CHECK(sim::num::kTheta13 == 5.371920351148152);
  // GOLDEN_C = fl(0.5 (3 - fl(sqrt 5))) used by fmin
  CHECK(bits(sim::constants::GOLDEN_C) == bits(0.5 * (3.0 - std::sqrt(5.0))));
  const std::regex token("^[A-Z][A-Z0-9]*(_[A-Z0-9]+)*$");  // CH00 0.6.1a record token
  for (const Status s : {Status::Ok, Status::NotPositiveDefinite, Status::ZeroPivot, Status::NoBracket,
                         Status::NoConvergence, Status::TooManyTerms, Status::OutOfDomain, Status::TimeOverflow}) {
    CHECK(std::regex_match(std::string(sim::num::rule_token(s)), token));
  }
}
