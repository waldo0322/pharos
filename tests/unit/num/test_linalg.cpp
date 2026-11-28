// SPDX-License-Identifier: MIT
// INF-NUM-v1 N1 LINALG (CH03 3.10.1): TV-EXE-012, the summation order of EQ-03-026, Cholesky failure
// (REQ-EXE-034, the unit part of TST-EXE-027) and DynMat.
#include <pharos/types.hpp>  // first: the public header must be self-contained

#include <cmath>
#include <limits>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "core/constants.hpp"
#include "core/linalg/dynmat.hpp"
#include "core/linalg/linalg.hpp"
#include "num_test_util.hpp"

using numtest::bits;
using sim::Mat;
using sim::Vec;
using sim::num::Status;
namespace la = sim::linalg;

namespace {

Mat<3, 3> tv012_s() { return Mat<3, 3>{{{4.0, 1.2, -0.4}, {1.2, 2.5, 0.3}, {-0.4, 0.3, 1.1}}}; }
Vec<3> tv012_nu() { return Vec<3>{{0.7, -1.3, 0.25}}; }

}  // namespace

TEST_CASE("TV-EXE-012 Cholesky factor, S^-1 nu, NIS (bit exact), ln det S (rel 1e-15)", "[num][N1][TV-EXE-012]") {
  const Mat<3, 3> s = tv012_s();
  const Vec<3> nu = tv012_nu();
  Mat<3, 3> l{};
  REQUIRE(la::cholesky(s, l) == Status::Ok);
  CHECK(bits(l.m[0][0]) == bits(0x1.0000000000000p+1));
  CHECK(bits(l.m[1][0]) == bits(0x1.3333333333333p-1));
  CHECK(bits(l.m[2][0]) == bits(-0x1.999999999999ap-3));
  CHECK(bits(l.m[1][1]) == bits(0x1.767ee7213bfa8p+0));
  CHECK(bits(l.m[2][1]) == bits(0x1.25ff2380f80ecp-2));
  CHECK(bits(l.m[2][2]) == bits(0x1.fa39b27412460p-1));
  CHECK(l.m[0][1] == 0.0);  // strict upper triangle is zero
  CHECK(l.m[0][2] == 0.0);
  CHECK(l.m[1][2] == 0.0);

  const Vec<3> x = la::chol_solve(l, nu);
  CHECK(bits(x.v[0]) == bits(0x1.f28a08cf8a860p-2));
  CHECK(bits(x.v[1]) == bits(-0x1.a8a08cf8a861cp-1));
  CHECK(bits(x.v[2]) == bits(0x1.42d08523bb78dp-1));
  CHECK(x.v[0] == 0.4868546845124282);
  CHECK(x.v[1] == -0.8293499043977053);
  CHECK(x.v[2] == 0.6304971319311662);

  const Vec<3> y = la::forward_sub(l, nu);
  const double nis = la::sum_squares(y);
  CHECK(bits(nis) == bits(0x1.939a943736b96p+0));
  CHECK(nis == 1.5765774378585085);

  const double ld = la::ln_det_chol(l);
  CHECK(numtest::rel_diff(ld, 2.1244149073225675) <= 1e-15);
  INFO("ln det S = " << ld);
  CHECK_NOFAIL(ld == 2.1244149073225675);  // record: bit equality with the generation CRT

  const auto st = la::innovation_stats(s, nu);
  REQUIRE(st.status == Status::Ok);
  CHECK(bits(st.nis) == bits(nis));
  CHECK(bits(st.ln_det) == bits(ld));
  // EQ-03-029 order: l = (-1/2 NIS - 1/2 ln det S) - (m/2) LN_2PI, m = 3 written as 1.5 (CH07 7.6)
  CHECK(bits(st.log_lik) == bits((-0.5 * nis - 0.5 * ld) - 1.5 * sim::constants::LN_2PI));
}

TEST_CASE("EQ-03-026: sums start at 0 and run in ascending index order", "[num][N1]") {
  // Row (1e16, 1, -1e16) times a column of ones: ((0 + 1e16) + 1) + (-1e16) = 0 in binary64,
  // while the reversed or pairwise orders would give 1.
  const Mat<1, 3> a{{{1e16, 1.0, -1e16}}};
  const Mat<3, 1> b{{{1.0}, {1.0}, {1.0}}};
  CHECK(la::mul(a, b).m[0][0] == 0.0);
  const Vec<3> v{{1.0, 1.0, 1.0}};
  CHECK(la::mul(a, v).v[0] == 0.0);
  // A lone -0.0 product becomes +0.0 because the sum starts at +0.0.
  const Mat<1, 1> nz{{{-0.0}}};
  const Mat<1, 1> one{{{1.0}}};
  CHECK(!std::signbit(la::mul(nz, one).m[0][0]));
  // Linear combination ((l1 X1) + (l2 X2)) + (l3 X3).
  const Mat<1, 1> x1{{{1e16}}};
  const Mat<1, 1> x2{{{1.0}}};
  const Mat<1, 1> x3{{{-1e16}}};
  CHECK(la::lincomb(1.0, x1, 1.0, x2, 1.0, x3).m[0][0] == 0.0);
  CHECK(la::lincomb(1.0, x3, 1.0, x1, 1.0, x2).m[0][0] == 1.0);
}

TEST_CASE("N1 element-wise operations, transpose, product shapes, norm1", "[num][N1]") {
  const Mat<2, 3> a{{{1.0, 2.0, 3.0}, {4.0, 5.0, 6.0}}};
  const Mat<3, 2> at = la::transpose(a);
  for (int i = 0; i < 2; ++i)
    for (int j = 0; j < 3; ++j) CHECK(at.m[j][i] == a.m[i][j]);
  const Mat<2, 2> p = la::mul(a, at);
  CHECK(p.m[0][0] == 14.0);
  CHECK(p.m[0][1] == 32.0);
  CHECK(p.m[1][0] == 32.0);
  CHECK(p.m[1][1] == 77.0);
  const Mat<2, 3> d = la::sub(la::add(a, a), la::scale(2.0, a));
  for (int i = 0; i < 2; ++i)
    for (int j = 0; j < 3; ++j) CHECK(d.m[i][j] == 0.0);
  const Mat<3, 3> q{{{-0.3, 0.2, 0.1}, {0.4, -0.6, 0.2}, {0.05, 0.15, -0.2}}};
  // column sums of |q|: 0.75, 0.95, 0.5 (each summed in ascending i)
  CHECK(la::norm1(q) == (0.0 + 0.2 + 0.6 + 0.15));
  const Mat<3, 3> id = la::identity<3>();
  CHECK(bits(la::mul(id, q).m[1][2]) == bits(q.m[1][2]));
  CHECK(la::dot(Vec<2>{{3.0, 4.0}}, Vec<2>{{3.0, 4.0}}) == 25.0);
}

TEST_CASE("REQ-EXE-034: Cholesky pivot <= 0 or NaN gives NotPositiveDefinite (E-NUM)", "[num][N1][TST-EXE-027]") {
  Mat<3, 3> l{};
  // eigenvalue 0: rank-one [1 1 0; 1 1 0; 0 0 1]
  const Mat<3, 3> singular{{{1.0, 1.0, 0.0}, {1.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
  CHECK(la::cholesky(singular, l) == Status::NotPositiveDefinite);
  // one negative eigenvalue
  const Mat<2, 2> indefinite{{{1.0, 2.0}, {2.0, 1.0}}};
  Mat<2, 2> l2{};
  CHECK(la::cholesky(indefinite, l2) == Status::NotPositiveDefinite);
  // NaN on the diagonal
  Mat<2, 2> nan_s{{{1.0, 0.0}, {0.0, std::numeric_limits<double>::quiet_NaN()}}};
  CHECK(la::cholesky(nan_s, l2) == Status::NotPositiveDefinite);
  // zero first pivot
  const Mat<2, 2> zero_s{{{0.0, 0.0}, {0.0, 1.0}}};
  CHECK(la::cholesky(zero_s, l2) == Status::NotPositiveDefinite);
  CHECK(la::innovation_stats(indefinite, Vec<2>{{1.0, 1.0}}).status == Status::NotPositiveDefinite);
  CHECK(std::string_view(sim::num::rule_token(Status::NotPositiveDefinite)) == "NUM_CHOL_PIVOT");
}

TEST_CASE("Cholesky reads only the lower triangle of S", "[num][N1]") {
  Mat<3, 3> s = tv012_s();
  Mat<3, 3> l_ref{};
  REQUIRE(la::cholesky(s, l_ref) == Status::Ok);
  s.m[0][1] = 99.0;  // upper triangle changed: an unsymmetrised S (CH07 7.4) gives the same factor
  s.m[1][2] = -7.0;
  Mat<3, 3> l{};
  REQUIRE(la::cholesky(s, l) == Status::Ok);
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) CHECK(bits(l.m[i][j]) == bits(l_ref.m[i][j]));
}

TEST_CASE("DynMat: row-major storage, capacity reuse, EQ-03-026 product", "[num][N1][DynMat]") {
  la::DynMat a(2, 3);
  a(0, 0) = 1e16;
  a(0, 1) = 1.0;
  a(0, 2) = -1e16;
  a(1, 0) = 1.0;
  a(1, 1) = 2.0;
  a(1, 2) = 3.0;
  CHECK(a.data()[2] == -1e16);  // row-major
  la::DynMat b(3, 1, 1.0);
  la::DynMat c;
  REQUIRE(la::mul(a, b, c));
  CHECK(c.rows() == 2);
  CHECK(c.cols() == 1);
  CHECK(c(0, 0) == 0.0);
  CHECK(c(1, 0) == 6.0);
  la::DynMat bad(2, 2);
  CHECK(!la::mul(a, bad, c));
  la::DynMat big(10, 10);
  const auto cap = big.capacity();
  big.resize(3, 3, 7.0);
  CHECK(big.capacity() == cap);
  CHECK(big(2, 2) == 7.0);
  CHECK(big.square());
}
