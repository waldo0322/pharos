// SPDX-License-Identifier: MIT
// INF-NUM-v1 N1 LINALG and N2 JOSEPH on the run-time sized VarVec and VarMat (capacity 10, CH02 2.4a: the run-time
// mode state dimension of CH07): TV-EXE-012 through the run-time path, bit equality with the fixed-size Vec/Mat
// functions on every size, the 3.10.2 operation sequence, and the N1 properties at the capacity.
#include <pharos/types.hpp>

#include <cmath>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "core/constants.hpp"
#include "core/linalg/linalg.hpp"
#include "core/linalg/linalg_var.hpp"
#include "core/num/joseph.hpp"
#include "num_test_util.hpp"

using numtest::bits;
using sim::Mat;
using sim::Vec;
using sim::linalg::VarMat;
using sim::linalg::VarVec;
using sim::num::Status;
namespace la = sim::linalg;

namespace {

double uni(numtest::SplitMix& g, double lo, double hi) { return lo + (hi - lo) * g.uniform01(); }

template <int R, int C>
Mat<R, C> rand_mat(numtest::SplitMix& g, double lo, double hi) {
  Mat<R, C> a{};
  for (int i = 0; i < R; ++i)
    for (int j = 0; j < C; ++j) a.m[i][j] = uni(g, lo, hi);
  return a;
}

template <int N>
Vec<N> rand_vec(numtest::SplitMix& g, double lo, double hi) {
  Vec<N> x{};
  for (int i = 0; i < N; ++i) x.v[i] = uni(g, lo, hi);
  return x;
}

// A A^T + I, scaled: symmetric positive definite.
template <int N>
Mat<N, N> rand_spd(numtest::SplitMix& g, double scale) {
  const Mat<N, N> a = rand_mat<N, N>(g, -1.0, 1.0);
  Mat<N, N> s = la::mul(a, la::transpose(a));
  for (int i = 0; i < N; ++i) s.m[i][i] = s.m[i][i] + 1.0;
  return la::scale(scale, s);
}

VarMat rand_var_mat(numtest::SplitMix& g, int r, int c, double lo, double hi) {
  VarMat a = VarMat::zeros(r, c);
  for (int i = 0; i < r; ++i)
    for (int j = 0; j < c; ++j) a.m[i][j] = uni(g, lo, hi);
  return a;
}

VarMat rand_var_spd(numtest::SplitMix& g, int n, double scale) {
  const VarMat a = rand_var_mat(g, n, n, -1.0, 1.0);
  VarMat s = la::mul(a, la::transpose(a));
  for (int i = 0; i < n; ++i) s.m[i][i] = s.m[i][i] + 1.0;
  return la::scale(scale, s);
}

bool zero_outside(const VarMat& d) {
  for (int i = 0; i < la::kVarMax; ++i)
    for (int j = 0; j < la::kVarMax; ++j)
      if ((i >= d.rows || j >= d.cols) && bits(d.m[i][j]) != 0) return false;
  return true;
}

bool zero_outside(const VarVec& d) {
  for (int i = d.n; i < la::kVarMax; ++i)
    if (bits(d.v[i]) != 0) return false;
  return true;
}

template <int R, int C>
bool same(const Mat<R, C>& f, const VarMat& d) {
  if (d.rows != R || d.cols != C || !zero_outside(d)) return false;
  for (int i = 0; i < R; ++i)
    for (int j = 0; j < C; ++j)
      if (bits(f.m[i][j]) != bits(d.m[i][j])) return false;
  return true;
}

template <int N>
bool same(const Vec<N>& f, const VarVec& d) {
  if (d.n != N || !zero_outside(d)) return false;
  for (int i = 0; i < N; ++i)
    if (bits(f.v[i]) != bits(d.v[i])) return false;
  return true;
}

bool same(const VarMat& a, const VarMat& b) {
  if (a.rows != b.rows || a.cols != b.cols || !zero_outside(a) || !zero_outside(b)) return false;
  for (int i = 0; i < a.rows; ++i)
    for (int j = 0; j < a.cols; ++j)
      if (bits(a.m[i][j]) != bits(b.m[i][j])) return false;
  return true;
}

bool same(const VarVec& a, const VarVec& b) {
  if (a.n != b.n || !zero_outside(a) || !zero_outside(b)) return false;
  for (int i = 0; i < a.n; ++i)
    if (bits(a.v[i]) != bits(b.v[i])) return false;
  return true;
}

// Every N1 operation on R x K and K x C operands, fixed size against run-time size, bit for bit.
template <int R, int K, int C>
void check_n1(numtest::SplitMix& g) {
  INFO("R = " << R << ", K = " << K << ", C = " << C);
  for (int rep = 0; rep < 20; ++rep) {
    const Mat<R, K> a = rand_mat<R, K>(g, -1e3, 1e3);
    const Mat<R, K> a2 = rand_mat<R, K>(g, -1.0, 1.0);
    const Mat<R, K> a3 = rand_mat<R, K>(g, -1e-3, 1e-3);
    const Mat<K, C> b = rand_mat<K, C>(g, -10.0, 10.0);
    const Vec<K> x = rand_vec<K>(g, -1e4, 1e4);
    const Vec<K> y = rand_vec<K>(g, -1.0, 1.0);
    const Vec<K> z = rand_vec<K>(g, -1e-2, 1e-2);
    const double l1 = uni(g, -3.0, 3.0);
    const double l2 = uni(g, -3.0, 3.0);
    const double l3 = uni(g, -3.0, 3.0);
    const VarMat va = la::to_var(a);
    const VarMat va2 = la::to_var(a2);
    const VarMat va3 = la::to_var(a3);
    const VarVec vx = la::to_var(x);
    const VarVec vy = la::to_var(y);
    const VarVec vz = la::to_var(z);

    CHECK(same(la::mul(a, b), la::mul(va, la::to_var(b))));
    CHECK(same(la::mul(a, x), la::mul(va, vx)));
    CHECK(same(la::add(a, a2), la::add(va, va2)));
    CHECK(same(la::sub(a, a2), la::sub(va, va2)));
    CHECK(same(la::scale(l1, a), la::scale(l1, va)));
    CHECK(same(la::lincomb(l1, a, l2, a2), la::lincomb(l1, va, l2, va2)));
    CHECK(same(la::lincomb(l1, a, l2, a2, l3, a3), la::lincomb(l1, va, l2, va2, l3, va3)));
    CHECK(same(la::transpose(a), la::transpose(va)));
    CHECK(same(la::add(x, y), la::add(vx, vy)));
    CHECK(same(la::sub(x, y), la::sub(vx, vy)));
    CHECK(same(la::scale(l2, x), la::scale(l2, vx)));
    CHECK(same(la::lincomb(l1, x, l2, y), la::lincomb(l1, vx, l2, vy)));
    CHECK(same(la::lincomb(l1, x, l2, y, l3, z), la::lincomb(l1, vx, l2, vy, l3, vz)));
    CHECK(bits(la::dot(x, y)) == bits(la::dot(vx, vy)));

    const Mat<K, K> s = rand_spd<K>(g, 50.0);
    const VarMat vs = la::to_var(s);
    Mat<K, K> l{};
    VarMat vl;
    REQUIRE(la::cholesky(s, l) == Status::Ok);
    REQUIRE(la::cholesky(vs, vl) == Status::Ok);
    CHECK(same(l, vl));
    CHECK(same(la::forward_sub(l, x), la::forward_sub(vl, vx)));
    CHECK(same(la::back_sub(l, x), la::back_sub(vl, vx)));
    CHECK(same(la::chol_solve(l, x), la::chol_solve(vl, vx)));
    CHECK(bits(la::sum_squares(x)) == bits(la::sum_squares(vx)));
    CHECK(bits(la::ln_det_chol(l)) == bits(la::ln_det_chol(vl)));
    const la::InnovationStats<K> fs = la::innovation_stats(s, y);
    const la::VarInnovationStats ds = la::innovation_stats(vs, vy);
    REQUIRE(ds.status == Status::Ok);
    CHECK(same(fs.l, ds.l));
    CHECK(same(fs.y, ds.y));
    CHECK(bits(fs.nis) == bits(ds.nis));
    CHECK(bits(fs.ln_det) == bits(ds.ln_det));
    CHECK(bits(fs.log_lik) == bits(ds.log_lik));
    const la::VarInnovationStats dc = la::innovation_stats_from_chol(vl, vy);
    CHECK(bits(dc.nis) == bits(ds.nis));
    CHECK(bits(dc.log_lik) == bits(ds.log_lik));
    CHECK(bits(la::innovation_stats_from_chol(l, y).log_lik) == bits(fs.log_lik));
  }
}

// The 3.10.2 pseudocode, statement by statement, with the fixed-size N1 operations.
template <int N, int M>
sim::num::JosephResult<N, M> joseph_reference(const Vec<N>& x, const Mat<N, N>& p, const Mat<M, N>& h,
                                              const Mat<M, M>& r, const Vec<M>& nu) {
  sim::num::JosephResult<N, M> out{};
  const Mat<N, M> u = la::mul(p, la::transpose(h));
  out.s = la::add(la::mul(h, u), r);
  out.status = la::cholesky(out.s, out.l);
  if (out.status != Status::Ok) return out;
  for (int a = 0; a < N; ++a) {
    Vec<M> row{};
    for (int j = 0; j < M; ++j) row.v[j] = u.m[a][j];
    const Vec<M> ka = la::back_sub(out.l, la::forward_sub(out.l, row));
    for (int j = 0; j < M; ++j) out.k.m[a][j] = ka.v[j];
  }
  out.x = la::add(x, la::mul(out.k, nu));
  const Mat<N, N> a_mat = la::sub(la::identity<N>(), la::mul(out.k, h));
  out.p = la::add(la::mul(la::mul(a_mat, p), la::transpose(a_mat)), la::mul(la::mul(out.k, r), la::transpose(out.k)));
  for (int i = 0; i < N; ++i)
    for (int j = i + 1; j < N; ++j) {
      const double v = 0.5 * (out.p.m[i][j] + out.p.m[j][i]);
      out.p.m[i][j] = v;
      out.p.m[j][i] = v;
    }
  return out;
}

template <int N, int M>
void check_n2(numtest::SplitMix& g) {
  INFO("N = " << N << ", M = " << M);
  for (int rep = 0; rep < 20; ++rep) {
    const Vec<N> x = rand_vec<N>(g, -1e4, 1e4);
    const Mat<N, N> p = rand_spd<N>(g, 100.0);
    const Mat<M, N> h = rand_mat<M, N>(g, -1.0, 1.0);
    const Mat<M, M> r = rand_spd<M>(g, 5.0);
    const Vec<M> nu = rand_vec<M>(g, -5.0, 5.0);
    const auto f = sim::num::joseph_update(x, p, h, r, nu);
    const auto d = sim::num::joseph_update(la::to_var(x), la::to_var(p), la::to_var(h), la::to_var(r), la::to_var(nu));
    const auto ref = joseph_reference(x, p, h, r, nu);
    REQUIRE(f.status == Status::Ok);
    REQUIRE(d.status == Status::Ok);
    REQUIRE(ref.status == Status::Ok);
    CHECK((same(f.x, d.x) && same(f.p, d.p) && same(f.s, d.s) && same(f.l, d.l) && same(f.k, d.k)));
    CHECK((same(ref.x, d.x) && same(ref.p, d.p) && same(ref.s, d.s) && same(ref.l, d.l) && same(ref.k, d.k)));
  }
}

}  // namespace

TEST_CASE("TV-EXE-012 through the run-time sized path: the same bits", "[num][N1][TV-EXE-012][var]") {
  const VarMat s = la::to_var(Mat<3, 3>{{{4.0, 1.2, -0.4}, {1.2, 2.5, 0.3}, {-0.4, 0.3, 1.1}}});
  const VarVec nu = la::to_var(Vec<3>{{0.7, -1.3, 0.25}});
  VarMat l;
  REQUIRE(la::cholesky(s, l) == Status::Ok);
  CHECK(bits(l.m[0][0]) == bits(0x1.0000000000000p+1));
  CHECK(bits(l.m[1][0]) == bits(0x1.3333333333333p-1));
  CHECK(bits(l.m[2][0]) == bits(-0x1.999999999999ap-3));
  CHECK(bits(l.m[1][1]) == bits(0x1.767ee7213bfa8p+0));
  CHECK(bits(l.m[2][1]) == bits(0x1.25ff2380f80ecp-2));
  CHECK(bits(l.m[2][2]) == bits(0x1.fa39b27412460p-1));
  CHECK(zero_outside(l));
  CHECK(l.m[0][1] == 0.0);
  const VarVec x = la::chol_solve(l, nu);
  CHECK(bits(x.v[0]) == bits(0x1.f28a08cf8a860p-2));
  CHECK(bits(x.v[1]) == bits(-0x1.a8a08cf8a861cp-1));
  CHECK(bits(x.v[2]) == bits(0x1.42d08523bb78dp-1));
  const auto st = la::innovation_stats(s, nu);
  REQUIRE(st.status == Status::Ok);
  CHECK(bits(st.nis) == bits(0x1.939a943736b96p+0));
  CHECK(numtest::rel_diff(st.ln_det, 2.1244149073225675) <= 1e-15);
  CHECK(bits(st.log_lik) == bits((-0.5 * st.nis - 0.5 * st.ln_det) - 1.5 * sim::constants::LN_2PI));
}

TEST_CASE("N1: run-time sized operations give the fixed-size bits on every shared size", "[num][N1][var]") {
  numtest::SplitMix g{0x5eed0001ULL};
  check_n1<1, 1, 1>(g);
  check_n1<3, 3, 3>(g);
  check_n1<2, 5, 4>(g);
  check_n1<6, 3, 7>(g);
  check_n1<9, 7, 2>(g);
  check_n1<7, 9, 1>(g);
  check_n1<10, 10, 10>(g);
}

TEST_CASE("N2: run-time sized joseph_update gives the fixed-size bits and the 3.10.2 sequence", "[num][N2][var]") {
  numtest::SplitMix g{0x5eed0002ULL};
  // the state and measurement sizes of CH07 (6, 7, 9; 1, 2, 3, 5, 7) and the size limits
  check_n2<6, 3>(g);
  check_n2<7, 3>(g);
  check_n2<9, 3>(g);
  check_n2<6, 2>(g);
  check_n2<9, 1>(g);
  check_n2<7, 5>(g);
  check_n2<6, 7>(g);
  check_n2<1, 1>(g);
  check_n2<10, 10>(g);
  check_n2<3, 10>(g);
}

TEST_CASE("N1 at the capacity 10: EQ-03-026 order, lower triangle only, pivot failures", "[num][N1][var]") {
  // ((... + 1e16) + 1) + (-1e16) at the end of a 10-term sum is 0 in binary64
  VarMat a = VarMat::zeros(1, 10);
  a.m[0][7] = 1e16;
  a.m[0][8] = 1.0;
  a.m[0][9] = -1e16;
  VarMat ones = VarMat::zeros(10, 1);
  VarVec one_v = VarVec::zeros(10);
  for (int i = 0; i < 10; ++i) {
    ones.m[i][0] = 1.0;
    one_v.v[i] = 1.0;
  }
  CHECK(la::mul(a, ones).m[0][0] == 0.0);
  CHECK(la::mul(a, one_v).v[0] == 0.0);
  // a lone -0.0 product becomes +0.0 because the sum starts at +0.0
  VarMat nz = VarMat::zeros(1, 1);
  nz.m[0][0] = -0.0;
  CHECK(!std::signbit(la::mul(nz, la::to_var(Mat<1, 1>{{{1.0}}})).m[0][0]));

  numtest::SplitMix g{0x5eed0004ULL};
  VarMat s = rand_var_spd(g, 10, 3.0);
  VarMat l_ref;
  REQUIRE(la::cholesky(s, l_ref) == Status::Ok);
  // L L^T reproduces S
  const VarMat llt = la::mul(l_ref, la::transpose(l_ref));
  double worst = 0.0;
  for (int i = 0; i < 10; ++i)
    for (int j = 0; j < 10; ++j) worst = std::fmax(worst, std::fabs(llt.m[i][j] - s.m[i][j]));
  CHECK(worst <= 1e-12);
  // the strict upper triangle of S is not read
  s.m[0][9] = 99.0;
  s.m[5][9] = -7.0;
  VarMat l;
  REQUIRE(la::cholesky(s, l) == Status::Ok);
  CHECK(same(l, l_ref));
  // a zero or NaN pivot in the last position
  VarMat z = VarMat::identity(10);
  z.m[9][9] = 0.0;
  CHECK(la::cholesky(z, l) == Status::NotPositiveDefinite);
  z.m[9][9] = std::numeric_limits<double>::quiet_NaN();
  CHECK(la::cholesky(z, l) == Status::NotPositiveDefinite);
  CHECK(la::innovation_stats(z, one_v).status == Status::NotPositiveDefinite);
  VarMat r_bad = VarMat::identity(10);
  r_bad.m[9][9] = -1.0;  // S = H P H^T + R with H = 0 has a negative pivot
  const auto j = sim::num::joseph_update(VarVec::zeros(2), VarMat::identity(2), VarMat::zeros(10, 2), r_bad, one_v);
  CHECK(j.status == Status::NotPositiveDefinite);
  CHECK(j.s.m[9][9] == -1.0);
}

TEST_CASE("N1/N2 run-time shapes: mismatches are OutOfDomain, conversions copy the leading block", "[num][var]") {
  VarMat l;
  CHECK(la::cholesky(VarMat::zeros(3, 4), l) == Status::OutOfDomain);
  CHECK(la::cholesky(VarMat::zeros(11, 11), l) == Status::OutOfDomain);
  CHECK(la::innovation_stats(VarMat::identity(3), VarVec::zeros(4)).status == Status::OutOfDomain);
  CHECK(la::innovation_stats_from_chol(VarMat::identity(3), VarVec::zeros(2)).status == Status::OutOfDomain);
  const VarVec x = VarVec::zeros(4);
  const VarMat p = VarMat::identity(4);
  const VarMat h = VarMat::zeros(2, 4);
  const VarMat r = VarMat::identity(2);
  const VarVec nu = VarVec::zeros(2);
  CHECK(sim::num::joseph_update(x, p, h, r, nu).status == Status::Ok);
  CHECK(sim::num::joseph_update(x, VarMat::identity(3), h, r, nu).status == Status::OutOfDomain);
  CHECK(sim::num::joseph_update(x, p, VarMat::zeros(2, 3), r, nu).status == Status::OutOfDomain);
  CHECK(sim::num::joseph_update(x, p, h, VarMat::identity(3), nu).status == Status::OutOfDomain);
  CHECK(sim::num::joseph_update(x, p, h, r, VarVec::zeros(3)).status == Status::OutOfDomain);
  CHECK(sim::num::joseph_update(VarVec::zeros(0), VarMat::zeros(0, 0), VarMat::zeros(2, 0), r, nu).status ==
        Status::OutOfDomain);

  // to_var takes the leading block; to_vec / to_mat copy what fits and zero the rest
  const Mat<3, 3> m3{{{1.0, 2.0, 3.0}, {4.0, 5.0, 6.0}, {7.0, 8.0, 9.0}}};
  const VarMat v2 = la::to_var(m3, 2, 2);
  CHECK(v2.rows == 2);
  CHECK(v2.cols == 2);
  CHECK(v2.m[1][1] == 5.0);
  CHECK(v2.m[2][2] == 0.0);
  CHECK(zero_outside(v2));
  const Mat<4, 4> m4 = la::to_mat<4, 4>(la::to_var(m3));
  CHECK(m4.m[2][2] == 9.0);
  CHECK(m4.m[3][3] == 0.0);
  const Vec<2> v = la::to_vec<2>(la::to_var(Vec<3>{{1.0, 2.0, 3.0}}));
  CHECK(v.v[1] == 2.0);
  const VarVec lead = la::to_var(Vec<10>{{1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0}}, 6);
  CHECK(lead.n == 6);
  CHECK(lead.v[5] == 6.0);
  CHECK(zero_outside(lead));

  // the N2 symmetrisation step leaves the diagonal and gives a bitwise symmetric matrix
  VarMat a = VarMat::zeros(3, 3);
  a.m[0][1] = 1.0;
  a.m[1][0] = 0.1 + 0.2;
  a.m[2][2] = 3.0;
  sim::num::symmetrize(a);
  CHECK(bits(a.m[0][1]) == bits(a.m[1][0]));
  CHECK(bits(a.m[0][1]) == bits(0.5 * (1.0 + (0.1 + 0.2))));
  CHECK(a.m[2][2] == 3.0);
  Mat<3, 3> f{};
  f.m[0][1] = 1.0;
  f.m[1][0] = 0.1 + 0.2;
  sim::num::symmetrize(f);
  CHECK(bits(f.m[1][0]) == bits(a.m[1][0]));
}
