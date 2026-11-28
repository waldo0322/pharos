// SPDX-License-Identifier: MIT
// INF-NUM-v1 N7 INT-BISECT (CH03 3.10.8, EQ-03-041) and N9 RK4 (CH03 3.10.10, EQ-03-043). CH03 defines
// no test vector for either; N9 is checked in CH05 (TV-TGT-005) through the truth grid. These tests
// check the stated semantics and operation order.
#include <pharos/types.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/num/int_bisect.hpp"
#include "core/num/rk4.hpp"
#include "num_test_util.hpp"

using numtest::bits;
using sim::Time;
using sim::Vec;
using sim::num::Status;

TEST_CASE("N7 int_bisect: smallest true point, found flag, end cases", "[num][N7]") {
  const auto r = sim::num::int_bisect([](Time t) { return t >= 12345; }, 0, 100000);
  CHECK(r.found);
  CHECK(r.t == 12345);
  const auto lo_true = sim::num::int_bisect([](Time) { return true; }, 7, 100);
  CHECK(lo_true.found);
  CHECK(lo_true.t == 7);
  const auto none = sim::num::int_bisect([](Time) { return false; }, 7, 100);
  CHECK(!none.found);  // no true point: (T_hi, false)
  CHECK(none.t == 100);
  const auto at_hi = sim::num::int_bisect([](Time t) { return t >= 100; }, 7, 100);
  CHECK(at_hi.found);  // smallest true point is T_hi: distinguishable from "none"
  CHECK(at_hi.t == 100);
  const auto single = sim::num::int_bisect([](Time t) { return t >= 5; }, 5, 5);
  CHECK(single.found);
  CHECK(single.t == 5);
  for (const auto& res : {r, lo_true, none, at_hi, single}) CHECK(res.status == Status::Ok);
}

TEST_CASE("N7 int_bisect: ends outside [0, 2^62) and T_lo > T_hi end at once without calling g", "[num][N7]") {
  // A negative T_lo must not leave the loop at t_lo = time_add(-1, d) = -1 for ever.
  int calls = 0;
  auto g = [&](Time t) {
    ++calls;
    return t >= 50;
  };
  const auto neg = sim::num::int_bisect(g, -5, 100);
  CHECK(neg.status == Status::TimeOverflow);
  CHECK(!neg.found);
  CHECK(sim::num::int_bisect(g, 0, sim::kTimeEnd).status == Status::TimeOverflow);
  CHECK(sim::num::int_bisect(g, -1, -1).status == Status::TimeOverflow);
  const auto rev = sim::num::int_bisect(g, 100, 7);
  CHECK(rev.status == Status::OutOfDomain);
  CHECK(!rev.found);
  CHECK(calls == 0);
  // the widest valid interval still works
  const auto wide = sim::num::int_bisect(g, 0, sim::kTimeEnd - 1);
  CHECK(wide.status == Status::Ok);
  CHECK(wide.found);
  CHECK(wide.t == 50);
}

TEST_CASE("N7: at most ceil(log2(T_hi - T_lo)) <= 62 midpoint evaluations", "[num][N7]") {
  const Time t_hi = sim::kTimeEnd - 1;
  int calls = 0;
  const Time target = 3141592653589793;
  const auto r = sim::num::int_bisect(
      [&](Time t) {
        ++calls;
        return t >= target;
      },
      0, t_hi);
  CHECK(r.found);
  CHECK(r.t == target);
  CHECK(calls - 2 <= 62);
  // a 50 000 us bracket: at most ceil(log2(50 000)) = 16 midpoints (EQ-03-041)
  calls = 0;
  const auto g = sim::num::int_bisect(
      [&](Time t) {
        ++calls;
        return t >= 1234;
      },
      1000, 51000);
  CHECK(g.t == 1234);
  CHECK(calls - 2 <= 16);
  // a non-monotone predicate still terminates with a deterministic answer
  auto odd = [](Time t) { return (t % 3) == 0; };
  const auto a = sim::num::int_bisect(odd, 1, 1000);
  const auto b = sim::num::int_bisect(odd, 1, 1000);
  CHECK(a.t == b.t);
  CHECK(a.found == b.found);
}

TEST_CASE("N9 rk4_step: time arguments, tau_{n+1} from the integer time", "[num][N9]") {
  std::vector<double> taus;
  auto f = [&](double tau, const Vec<1>& y) {
    taus.push_back(tau);
    return Vec<1>{{y.v[0]}};
  };
  Vec<1> y{{1.0}};
  REQUIRE(sim::num::rk4_step(f, 100000, 50000, y) == Status::Ok);
  REQUIRE(taus.size() == 4);
  const double tau_n = sim::to_seconds(100000);
  const double h_s = sim::to_seconds(50000);
  CHECK(bits(taus[0]) == bits(tau_n));
  CHECK(bits(taus[1]) == bits(tau_n + 0.5 * h_s));  // one binary64 addition
  CHECK(bits(taus[2]) == bits(tau_n + 0.5 * h_s));
  CHECK(bits(taus[3]) == bits(sim::to_seconds(150000)));  // made afresh, EQ-03-005
  CHECK(bits(taus[3]) != bits(tau_n + h_s));              // 0.1 + 0.05 != 0.15 in binary64
}

TEST_CASE("N9 rk4_step: bracket order of the final sum and the RK4 amplification factor", "[num][N9]") {
  // k1 = 1e16, k2 = 0.5, k3 = 0, k4 = -1e16: ((k1 + 2 k2) + 2 k3) + k4 = 0 in binary64 (another order
  // would give 1), so y is unchanged.
  int call = 0;
  auto f = [&](double, const Vec<1>&) {
    const double k[4] = {1e16, 0.5, 0.0, -1e16};
    return Vec<1>{{k[call++]}};
  };
  Vec<1> y{{0.25}};
  REQUIRE(sim::num::rk4_step(f, 0, 6, y) == Status::Ok);
  CHECK(y.v[0] == 0.25);

  // y' = y: one step multiplies by 1 + h + h^2/2 + h^3/6 + h^4/24.
  auto lin = [](double, const Vec<2>& v) { return Vec<2>{{v.v[0], -2.0 * v.v[1]}}; };
  Vec<2> z{{1.0, 1.0}};
  REQUIRE(sim::num::rk4_step(lin, 0, 50000, z) == Status::Ok);
  const double h = 0.05;
  const double amp = 1.0 + h + h * h / 2.0 + h * h * h / 6.0 + h * h * h * h / 24.0;
  const double hm = -0.1;
  const double amp2 = 1.0 + hm + hm * hm / 2.0 + hm * hm * hm / 6.0 + hm * hm * hm * hm / 24.0;
  CHECK(std::fabs(z.v[0] - amp) <= 1e-15);
  CHECK(std::fabs(z.v[1] - amp2) <= 1e-15);

  // A pure quadrature y' = 3 tau^2 is integrated exactly (Simpson): tau from 0.1 s to 0.15 s.
  auto quad = [](double tau, const Vec<1>&) { return Vec<1>{{3.0 * tau * tau}}; };
  Vec<1> q{{0.0}};
  REQUIRE(sim::num::rk4_step(quad, 100000, 50000, q) == Status::Ok);
  CHECK(std::fabs(q.v[0] - (0.15 * 0.15 * 0.15 - 0.1 * 0.1 * 0.1)) <= 1e-17);
}

TEST_CASE("N9 rk4_step: time overflow is reported and y is unchanged", "[num][N9]") {
  auto f = [](double, const Vec<1>& v) { return v; };
  Vec<1> y{{2.0}};
  CHECK(sim::num::rk4_step(f, sim::kTimeEnd - 10, 50000, y) == Status::TimeOverflow);
  CHECK(y.v[0] == 2.0);
  CHECK(sim::num::rk4_step(f, -1, 50000, y) == Status::TimeOverflow);
}
