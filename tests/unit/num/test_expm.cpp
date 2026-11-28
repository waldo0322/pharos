// SPDX-License-Identifier: MIT
// INF-NUM-v1 N3 EXPM (CH03 3.10.3): TV-EXE-011, the Pade 13 coefficients, the scaling exponent s and
// the lu_solve pivot rule.
#include <pharos/types.hpp>

#include <cmath>
#include <cstdint>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "core/num/expm.hpp"
#include "num_test_util.hpp"

using numtest::bits;
using sim::Mat;
using sim::num::Status;

namespace {

Mat<3, 3> q3a() { return Mat<3, 3>{{{-0.3, 0.2, 0.1}, {0.4, -0.6, 0.2}, {0.05, 0.15, -0.2}}}; }
Mat<3, 3> q3b() { return Mat<3, 3>{{{-3.0, 2.0, 1.0}, {4.0, -6.0, 2.0}, {0.5, 1.5, -2.0}}}; }

}  // namespace

TEST_CASE("TV-EXE-011 matrix exponential, first rows within abs 1e-15", "[num][N3][TV-EXE-011]") {
  struct Row2 {
    double q12, q21, dt, e0, e1;
  };
  const Row2 rows2[] = {
      {0.2, 0.5, 0.5, 0.915625168491061, 0.08437483150893903},
      {0.2, 0.5, 3.0, 0.7492732652151377, 0.25072673478486235},
      {1e-6, 2e-6, 0.1, 0.999999900000015, 9.99999850000015e-08},
  };
  for (const Row2& r : rows2) {
    INFO("q12 = " << r.q12 << ", q21 = " << r.q21 << ", dt = " << r.dt);
    const Mat<2, 2> e = sim::num::ctmc2(r.q12, r.q21, r.dt);
    CHECK(std::fabs(e.m[0][0] - r.e0) <= 1e-15);
    CHECK(std::fabs(e.m[0][1] - r.e1) <= 1e-15);
    // rows of a transition matrix sum to one
    CHECK(std::fabs((e.m[1][0] + e.m[1][1]) - 1.0) <= 2e-16);
    const Mat<2, 2> q{{{-r.q12, r.q12}, {r.q21, -r.q21}}};
    const auto via = sim::num::ctmc_transition(q, r.dt);
    CHECK(bits(via.e.m[0][1]) == bits(e.m[0][1]));
  }

  const auto a = sim::num::expm_pade13(q3a(), 1.0);
  REQUIRE(a.status == Status::Ok);
  CHECK(a.s == 0);
  CHECK(std::fabs(a.e.m[0][0] - 0.7708363699176813) <= 1e-15);
  CHECK(std::fabs(a.e.m[0][1] - 0.13580757870565327) <= 1e-15);
  CHECK(std::fabs(a.e.m[0][2] - 0.09335605137666537) <= 1e-15);

  const auto b = sim::num::expm_pade13(q3b(), 2.0);
  REQUIRE(b.status == Status::Ok);
  CHECK(b.s == 2);
  CHECK(std::fabs(b.e.m[0][0] - 0.3681883634695343) <= 1e-15);
  CHECK(std::fabs(b.e.m[0][1] - 0.22458541676210525) <= 1e-15);
  CHECK(std::fabs(b.e.m[0][2] - 0.40722621976836043) <= 1e-15);
  CHECK(sim::num::ctmc_transition(q3b(), 2.0).s == 2);
}

TEST_CASE("N3 procedure bits equal the reference procedure (tv_num.py op order)", "[num][N3]") {
  // The Pade path uses exact operations only (+, -, *, /), so the same operation order must give the
  // same bits as the Python procedure of tv_num.py / vf_num.py (values produced by running it).
  const double ea[3][3] = {{0x1.8aab108eba441p-1, 0x1.162248a8b7c2bp-3, 0x1.7e62ea38be5b1p-4},
                           {0x1.0ef1b04682573p-2, 0x1.2ae7ea4414cadp-1, 0x1.367cf662a826fp-3},
                           {0x1.f16c705c15150p-5, 0x1.b4f9100b268c0p-4, 0x1.aa4a16f8d9dd4p-1}};
  const double eb[3][3] = {{0x1.79065ecf7a46cp-2, 0x1.cbf3706136d40p-3, 0x1.a0ffe8ffea4edp-2},
                           {0x1.78a32632f9f92p-2, 0x1.cbdcf568c35edp-3, 0x1.a16e5f18a456bp-2},
                           {0x1.772088dc6edd3p-2, 0x1.cb84fa487ccbep-3, 0x1.a31cf9ff52bc0p-2}};
  const auto a = sim::num::expm_pade13(q3a(), 1.0);
  const auto b = sim::num::expm_pade13(q3b(), 2.0);
  for (int i = 0; i < 3; ++i) {
    for (int j = 0; j < 3; ++j) {
      CHECK(bits(a.e.m[i][j]) == bits(ea[i][j]));
      CHECK(bits(b.e.m[i][j]) == bits(eb[i][j]));
    }
  }
  // Two-mode closed form: expm1 is an approximate function, so only report bit equality.
  const Mat<2, 2> c = sim::num::ctmc2(0.2, 0.5, 0.5);
  CHECK_NOFAIL(bits(c.m[0][1]) == bits(0x1.59996c5efb823p-4));
  CHECK_NOFAIL(bits(c.m[1][0]) == bits(0x1.afffc776ba62bp-3));
}

TEST_CASE("N3: qS = 0 gives the identity, rows of the Pade result sum to one", "[num][N3]") {
  const Mat<2, 2> id = sim::num::ctmc2(0.0, 0.0, 5.0);
  CHECK(id.m[0][0] == 1.0);
  CHECK(id.m[0][1] == 0.0);
  CHECK(id.m[1][0] == 0.0);
  CHECK(id.m[1][1] == 1.0);
  const auto b = sim::num::expm_pade13(q3b(), 2.0);
  for (int i = 0; i < 3; ++i) CHECK(std::fabs(((b.e.m[i][0] + b.e.m[i][1]) + b.e.m[i][2]) - 1.0) <= 1e-15);
  // s from the loop: ||Q Delta||_1 = 9.5 * 2 = 19 > THETA13 * 2 = 10.74, <= THETA13 * 4 = 21.49 -> s = 2
  const auto big = sim::num::expm_pade13(q3b(), 200.0);
  CHECK(big.s == 9);  // 1900 / 5.3719 = 353.7 -> 2^9 = 512
}

TEST_CASE("N3: a NaN or infinite element of Q Delta is OutOfDomain on both paths", "[num][N3]") {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  Mat<3, 3> q_nan = q3a();
  q_nan.m[1][2] = nan;  // the column sum is NaN and would not show in ||A||_1
  Mat<3, 3> q_inf = q3a();
  q_inf.m[2][0] = inf;
  CHECK(sim::num::expm_pade13(q_nan, 1.0).status == Status::OutOfDomain);
  CHECK(sim::num::expm_pade13(q_inf, 1.0).status == Status::OutOfDomain);
  CHECK(sim::num::expm_pade13(q3a(), nan).status == Status::OutOfDomain);
  CHECK(sim::num::expm_pade13(q3a(), inf).status == Status::OutOfDomain);
  CHECK(sim::num::ctmc_transition(q_nan, 1.0).status == Status::OutOfDomain);
  // two modes: the same rule before the closed form
  const Mat<2, 2> q2{{{-0.2, 0.2}, {0.5, -0.5}}};
  const Mat<2, 2> q2_nan{{{-0.2, 0.2}, {nan, -0.5}}};
  CHECK(sim::num::ctmc_transition(q2, nan).status == Status::OutOfDomain);
  CHECK(sim::num::ctmc_transition(q2, inf).status == Status::OutOfDomain);
  CHECK(sim::num::ctmc_transition(q2_nan, 1.0).status == Status::OutOfDomain);
  CHECK(sim::num::ctmc_transition(q2, 1.0).status == Status::Ok);
  // a finite input still gives the TV-EXE-011 result
  CHECK(sim::num::expm_pade13(q3a(), 1.0).status == Status::Ok);
}

TEST_CASE("N3: Pade [13/13] coefficients are the exact integers (26-j)! / (j! (13-j)!)", "[num][N3]") {
  std::uint64_t b = 1;
  for (std::uint64_t i = 14; i <= 26; ++i) b *= i;  // b_0 = 26! / 13!
  for (int j = 0; j <= 13; ++j) {
    INFO("j = " << j);
    if (j > 0) {
      const auto ju = static_cast<std::uint64_t>(j);
      const std::uint64_t num = b * (14 - ju);
      const std::uint64_t den = ju * (27 - ju);
      CHECK(num % den == 0);
      b = num / den;  // b_j = b_{j-1} (14 - j) / (j (27 - j))
    }
    CHECK(static_cast<std::uint64_t>(sim::num::kPade13[j]) == b);
    CHECK(static_cast<double>(b) == sim::num::kPade13[j]);  // exact in binary64
  }
}

TEST_CASE("N3 lu_solve: smallest row index on pivot ties, zero pivot is E-NUM", "[num][N3]") {
  // |3| = |-3|: the pivot stays in row 0. A row swap would give x0 = -0x1.8a6dfc3518a6dp-5.
  const Mat<2, 2> a{{{3.0, 1.1}, {-3.0, 0.7}}};
  const Mat<2, 1> b{{{0.1}, {0.3}}};
  Mat<2, 1> x{};
  REQUIRE(sim::num::lu_solve(a, b, x) == Status::Ok);
  CHECK(bits(x.m[0][0]) == bits(-0x1.8a6dfc3518a70p-5));
  CHECK(bits(x.m[1][0]) == bits(0x1.c71c71c71c71dp-3));
  // singular: after the swap the second pivot is exactly 0
  const Mat<2, 2> s{{{1.0, 2.0}, {2.0, 4.0}}};
  CHECK(sim::num::lu_solve(s, b, x) == Status::ZeroPivot);
  const Mat<3, 3> z{};
  Mat<3, 1> x3{};
  CHECK(sim::num::lu_solve(z, Mat<3, 1>{}, x3) == Status::ZeroPivot);
}
