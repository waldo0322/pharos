// SPDX-License-Identifier: MIT
// INF-NUM-v1 N2 JOSEPH (CH03 3.10.2, EQ-03-030). CH03 has no test vector of its own for N2 (3.10.6 lists
// N3, N1, N2 together but only TV-EXE-012 checks N1); these tests check the [D] properties of 3.10.2
// and agreement with the textbook update.
#include <pharos/types.hpp>

#include <cmath>

#include <catch2/catch_test_macros.hpp>

#include "core/linalg/linalg.hpp"
#include "core/num/joseph.hpp"
#include "num_test_util.hpp"

using numtest::bits;
using sim::Mat;
using sim::Vec;
using sim::num::Status;
namespace la = sim::linalg;

TEST_CASE("N2: two-state example agrees with the exact posterior", "[num][N2]") {
  const Vec<2> x{{1.0, 2.0}};
  const Mat<2, 2> p{{{4.0, 1.0}, {1.0, 2.0}}};
  const Mat<1, 2> h{{{1.0, 0.0}}};
  const Mat<1, 1> r{{{0.5}}};
  const Vec<1> nu{{0.3}};
  const auto out = sim::num::joseph_update(x, p, h, r, nu);
  REQUIRE(out.status == Status::Ok);
  CHECK(out.s.m[0][0] == 4.5);
  CHECK(std::fabs(out.k.m[0][0] - 4.0 / 4.5) <= 1e-15);
  CHECK(std::fabs(out.k.m[1][0] - 1.0 / 4.5) <= 1e-15);
  CHECK(std::fabs(out.x.v[0] - (1.0 + 1.2 / 4.5)) <= 1e-15);
  CHECK(std::fabs(out.x.v[1] - (2.0 + 0.3 / 4.5)) <= 1e-15);
  CHECK(std::fabs(out.p.m[0][0] - (4.0 - 16.0 / 4.5)) <= 1e-14);
  CHECK(std::fabs(out.p.m[0][1] - (1.0 - 4.0 / 4.5)) <= 1e-14);
  CHECK(std::fabs(out.p.m[1][1] - (2.0 - 1.0 / 4.5)) <= 1e-14);
  CHECK(bits(out.p.m[0][1]) == bits(out.p.m[1][0]));
}

TEST_CASE("N2: Joseph form vs P - K S K^T, symmetry, S and K in the stated order", "[num][N2]") {
  const Vec<4> x{{100.0, -20.0, 3.0, 0.5}};
  const Mat<4, 4> p{{{900.0, 30.0, 5.0, 1.0},
                     {30.0, 400.0, -2.0, 0.5},
                     {5.0, -2.0, 25.0, 0.25},
                     {1.0, 0.5, 0.25, 4.0}}};
  const Mat<2, 4> h{{{1.0, 0.0, 0.5, 0.0}, {0.0, 1.0, 0.0, 0.25}}};
  const Mat<2, 2> r{{{100.0, 3.0}, {3.0, 50.0}}};
  const Vec<2> nu{{12.5, -7.25}};
  const auto out = sim::num::joseph_update(x, p, h, r, nu);
  REQUIRE(out.status == Status::Ok);

  // S = H (P H^T) + R exactly as computed here, not symmetrised.
  const Mat<2, 2> s_ref = la::add(la::mul(h, la::mul(p, la::transpose(h))), r);
  for (int i = 0; i < 2; ++i)
    for (int j = 0; j < 2; ++j) CHECK(bits(out.s.m[i][j]) == bits(s_ref.m[i][j]));
  // K S = P H^T within rounding
  const Mat<4, 2> ks = la::mul(out.k, out.s);
  const Mat<4, 2> pht = la::mul(p, la::transpose(h));
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 2; ++j) CHECK(std::fabs(ks.m[i][j] - pht.m[i][j]) <= 1e-12 * 1000.0);
  // P+ symmetric bit for bit; diagonal positive
  for (int i = 0; i < 4; ++i) {
    CHECK(out.p.m[i][i] > 0.0);
    for (int j = 0; j < 4; ++j) CHECK(bits(out.p.m[i][j]) == bits(out.p.m[j][i]));
  }
  // agreement with the textbook form P - K S K^T (relative to the largest element)
  const Mat<4, 4> kskt = la::mul(la::mul(out.k, out.s), la::transpose(out.k));
  const Mat<4, 4> p_std = la::sub(p, kskt);
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) CHECK(std::fabs(out.p.m[i][j] - p_std.m[i][j]) <= 1e-12 * 900.0);
  // x+ = x + K nu
  const Vec<4> kn = la::mul(out.k, nu);
  for (int i = 0; i < 4; ++i) CHECK(bits(out.x.v[i]) == bits(x.v[i] + kn.v[i]));
}

TEST_CASE("N2: the Joseph diagonal is not rewritten and P+ is the sum of two PSD terms", "[num][N2]") {
  // [D] 3.10.2: 0.5 (P_ii + P_ii) = P_ii exactly; the update is the sum P1 + P2 before symmetrisation.
  const Vec<3> x{{0.0, 0.0, 0.0}};
  const Mat<3, 3> p{{{2.0, 0.3, 0.1}, {0.3, 1.5, -0.2}, {0.1, -0.2, 0.7}}};
  const Mat<1, 3> h{{{0.3, 1.1, -0.7}}};
  const Mat<1, 1> r{{{0.01}}};
  const auto out = sim::num::joseph_update(x, p, h, r, Vec<1>{{0.0}});
  REQUIRE(out.status == Status::Ok);
  const Mat<3, 3> a = la::sub(la::identity<3>(), la::mul(out.k, h));
  const Mat<3, 3> sum = la::add(la::mul(la::mul(a, p), la::transpose(a)),
                                la::mul(la::mul(out.k, r), la::transpose(out.k)));
  for (int i = 0; i < 3; ++i) {
    CHECK(bits(out.p.m[i][i]) == bits(sum.m[i][i]));
    for (int j = i + 1; j < 3; ++j) CHECK(bits(out.p.m[i][j]) == bits(0.5 * (sum.m[i][j] + sum.m[j][i])));
  }
}

TEST_CASE("N2: non-positive-definite S gives NotPositiveDefinite", "[num][N2]") {
  const Mat<2, 2> p{{{1.0, 0.0}, {0.0, 1.0}}};
  const Mat<1, 2> h{{{1.0, 0.0}}};
  const Mat<1, 1> r{{{-1.0}}};  // S = 0
  const auto out = sim::num::joseph_update(Vec<2>{{0.0, 0.0}}, p, h, r, Vec<1>{{1.0}});
  CHECK(out.status == Status::NotPositiveDefinite);
  CHECK(out.s.m[0][0] == 0.0);
}
