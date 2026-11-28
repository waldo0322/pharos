// SPDX-License-Identifier: MIT
// INF-NUM-v1 N6 FMIN-PROFILE (CH03 3.10.7): TV-EXE-013, the evaluation limit, the real bisection rule
// and the profile lower bound of EQ-03-040.
#include <cmath>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "core/num/fmin.hpp"
#include "num_test_util.hpp"

namespace {

double f1(double x) { return (x - 2.0) * (x - 2.0) * ((x + 1.0) * (x + 1.0)) + x; }
double f2(double x) { return std::cos(x) + 0.1 * x; }

}  // namespace

TEST_CASE("TV-EXE-013 Brent fmin: x within abs 1e-12, evaluation count exact", "[num][N6][TV-EXE-013]") {
  const auto r1 = sim::num::fmin(f1, 0.0, 4.0, 1e-10);
  INFO("f1: x = " << r1.x << ", nf = " << r1.evaluations);
  CHECK(std::fabs(r1.x - 1.9410102613494906) <= 1e-12);
  CHECK(r1.evaluations == 13);
  CHECK(!r1.numbound);
  CHECK(r1.fx == f1(r1.x));

  const auto r2 = sim::num::fmin(f2, 2.0, 5.0, 1e-10);
  INFO("f2: x = " << r2.x << ", nf = " << r2.evaluations);
  CHECK(std::fabs(r2.x - 3.0414252248412077) <= 1e-12);
  CHECK(r2.evaluations == 9);
  // [D] the exact minimiser pi - asin(0.1) = 3.0414252324282334 is 7.6e-9 away (accuracy limit).
  CHECK(std::fabs(std::fabs(r2.x - 3.0414252324282334) - 7.6e-9) <= 0.05e-9);
  // [D] reading "q <- |q|" as part of the if gives other values; this implementation does not.
  CHECK(r1.x != 1.9410102725188914);
  CHECK(r2.x != 3.041425228611719);
}

TEST_CASE("N6: at most num.fmin.max_iter evaluations, W-NUMBOUND flag", "[num][N6]") {
  int calls = 0;
  auto counted = [&](double x) {
    ++calls;
    return f1(x);
  };
  const auto r = sim::num::fmin(counted, 0.0, 4.0, 1e-10, 5);
  CHECK(r.numbound);
  CHECK(r.evaluations == 5);
  CHECK(calls == 5);
  calls = 0;
  // tol = 0 cannot be met in floating point before many steps; the default limit of 500 applies.
  const auto r0 = sim::num::fmin(counted, 0.0, 4.0, 0.0);
  CHECK(r0.evaluations <= sim::num::kFminMaxIter);
  CHECK(calls == r0.evaluations);
}

TEST_CASE("N6 real bisection: mid = lo + 0.5 (hi - lo), returns hi", "[num][N6]") {
  // sqrt(2) as the sign change of x^2 - 2 on [1, 2]
  const auto r = sim::num::bisect_real([](double x) { return x * x - 2.0 >= 0.0; }, 1.0, 2.0, 1e-13);
  CHECK(!r.numbound);
  CHECK(r.x >= std::sqrt(2.0));
  CHECK(r.x - std::sqrt(2.0) <= 1e-13);
  CHECK(r.iterations == 44);  // 2^-44 = 5.7e-14 <= 1e-13 < 2^-43
  // tol = 0: the bracket stops shrinking at adjacent doubles, the limit of 200 is reached
  const auto r0 = sim::num::bisect_real([](double x) { return x * x - 2.0 >= 0.0; }, 1.0, 2.0, 0.0);
  CHECK(r0.numbound);
  CHECK(r0.iterations == sim::num::kBisectMaxIter);
  // CH06 EQ-06-027 orientation: f(mid) > 0 moves lo, else hi (pred = !(f > 0))
  const auto r6 = sim::num::bisect_real([](double d) { return !(0.05 - d > 0.0); }, 1e-6, 0.1, 1e-13);
  CHECK(r6.x >= 0.05);
  CHECK(r6.x - 0.05 <= 1e-13);
}

TEST_CASE("N6 profile lower bound theta_L of EQ-03-040", "[num][N6]") {
  auto ell = [](double t) { return -(t - 2.0) * (t - 2.0); };  // maximum 0 at theta = 2
  const auto pr = sim::num::fmin_profile(ell, 0.0, 5.0, 1e-10, 1.0);
  CHECK(std::fabs(pr.max.x - 2.0) <= 1e-8);
  // l(theta) >= l(theta_hat) - 1 first holds at theta = theta_hat - 1 (ell_hat = -fx, not recomputed)
  const double expect = 2.0 - std::sqrt(1.0 + pr.max.fx);
  CHECK(std::fabs(pr.lower.x - expect) <= 1e-10);
  CHECK(!pr.lower.numbound);
  CHECK(ell(pr.lower.x) - (-pr.max.fx - 1.0) >= 0.0);  // hi side: h >= 0
  // h(theta_lo) >= 0: theta_lo returned without bisection and W-NUMBOUND
  const auto lb = sim::num::profile_lower_bound(ell, 1.5, 2.0, 0.0, 1.0, 1e-10);
  CHECK(lb.x == 1.5);
  CHECK(lb.numbound);
  CHECK(lb.iterations == 0);
}
