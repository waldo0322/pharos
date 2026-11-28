// SPDX-License-Identifier: MIT
// src/core/linalg/linalg.hpp (sim_base, internal). Fixed-size vector and matrix operations of
// INF-NUM-v1 N1 LINALG (CH03 3.10.1, EQ-03-026 - EQ-03-029) on the CH02 2.4a types Vec<N> and
// Mat<R,C>. Every sum is accumulated once, in the stated index order, starting from 0.0
// (EQ-03-026). No external linear algebra library (CH02 2.4a, REQ-EXE-031).
// Each operation order is written once, in the kernels of namespace detail. The fixed-size
// functions here and the run-time sized ones of linalg_var.hpp both call them, so the two give the
// same bits on every size they share.
// Header-only: all functions are templates or inline.
#pragma once

#include <cmath>

#include <pharos/types.hpp>

#include "core/constants.hpp"
#include "core/num/status.hpp"

namespace sim::linalg {

using sim::Mat;
using sim::Vec;
using sim::num::Status;

// ---------------------------------------------------------------------------------------------
// Kernels. A matrix argument is any type with elements x.m[i][j], a vector argument any type with
// elements x.v[i]; the sizes are passed explicitly. Outputs must not alias inputs.
// ---------------------------------------------------------------------------------------------
namespace detail {

// Element-wise operations: one operation per element (3.10.1, first bullet).
template <class A, class B, class O>
void add_m(const A& a, const B& b, O& o, int rows, int cols) noexcept {
  for (int i = 0; i < rows; ++i)
    for (int j = 0; j < cols; ++j) o.m[i][j] = a.m[i][j] + b.m[i][j];
}

template <class A, class B, class O>
void sub_m(const A& a, const B& b, O& o, int rows, int cols) noexcept {
  for (int i = 0; i < rows; ++i)
    for (int j = 0; j < cols; ++j) o.m[i][j] = a.m[i][j] - b.m[i][j];
}

template <class A, class O>
void scale_m(double lambda, const A& a, O& o, int rows, int cols) noexcept {
  for (int i = 0; i < rows; ++i)
    for (int j = 0; j < cols; ++j) o.m[i][j] = lambda * a.m[i][j];
}

// (l1 X1) + (l2 X2)
template <class A, class B, class O>
void lincomb_m(double l1, const A& x1, double l2, const B& x2, O& o, int rows, int cols) noexcept {
  for (int i = 0; i < rows; ++i)
    for (int j = 0; j < cols; ++j) o.m[i][j] = (l1 * x1.m[i][j]) + (l2 * x2.m[i][j]);
}

// ((l1 X1) + (l2 X2)) + (l3 X3)   (3.10.1)
template <class A, class B, class C, class O>
void lincomb_m(double l1, const A& x1, double l2, const B& x2, double l3, const C& x3, O& o, int rows,
               int cols) noexcept {
  for (int i = 0; i < rows; ++i)
    for (int j = 0; j < cols; ++j) o.m[i][j] = ((l1 * x1.m[i][j]) + (l2 * x2.m[i][j])) + (l3 * x3.m[i][j]);
}

// Transpose: copy only (3.10.1). a is rows x cols.
template <class A, class O>
void transpose_m(const A& a, O& o, int rows, int cols) noexcept {
  for (int i = 0; i < rows; ++i)
    for (int j = 0; j < cols; ++j) o.m[j][i] = a.m[i][j];
}

template <class A, class B, class O>
void add_v(const A& a, const B& b, O& o, int n) noexcept {
  for (int i = 0; i < n; ++i) o.v[i] = a.v[i] + b.v[i];
}

template <class A, class B, class O>
void sub_v(const A& a, const B& b, O& o, int n) noexcept {
  for (int i = 0; i < n; ++i) o.v[i] = a.v[i] - b.v[i];
}

template <class A, class O>
void scale_v(double lambda, const A& a, O& o, int n) noexcept {
  for (int i = 0; i < n; ++i) o.v[i] = lambda * a.v[i];
}

template <class A, class B, class O>
void lincomb_v(double l1, const A& x1, double l2, const B& x2, O& o, int n) noexcept {
  for (int i = 0; i < n; ++i) o.v[i] = (l1 * x1.v[i]) + (l2 * x2.v[i]);
}

template <class A, class B, class C, class O>
void lincomb_v(double l1, const A& x1, double l2, const B& x2, double l3, const C& x3, O& o, int n) noexcept {
  for (int i = 0; i < n; ++i) o.v[i] = ((l1 * x1.v[i]) + (l2 * x2.v[i])) + (l3 * x3.v[i]);
}

// EQ-03-026, C_il = (...((0 + A_i0 B_0l) + A_i1 B_1l) + ...) + A_i,n-1 B_n-1,l. a is rows x inner.
template <class A, class B, class O>
void mul_mm(const A& a, const B& b, O& o, int rows, int inner, int cols) noexcept {
  for (int i = 0; i < rows; ++i) {
    for (int l = 0; l < cols; ++l) {
      double s = 0.0;
      for (int k = 0; k < inner; ++k) s = s + a.m[i][k] * b.m[k][l];
      o.m[i][l] = s;
    }
  }
}

// Matrix times vector, the EQ-03-026 order with the vector as a one-column matrix.
template <class A, class X, class O>
void mul_mv(const A& a, const X& x, O& o, int rows, int inner) noexcept {
  for (int i = 0; i < rows; ++i) {
    double s = 0.0;
    for (int k = 0; k < inner; ++k) s = s + a.m[i][k] * x.v[k];
    o.v[i] = s;
  }
}

// a^T b with the EQ-03-026 order.
template <class A, class B>
[[nodiscard]] double dot(const A& a, const B& b, int n) noexcept {
  double s = 0.0;
  for (int i = 0; i < n; ++i) s = s + a.v[i] * b.v[i];
  return s;
}

// EQ-03-027 on the leading n x n block. Reads only the lower triangle of s_mat and writes only the
// lower triangle of l_mat, whose strict upper triangle the caller has set to zero.
template <class S, class L>
[[nodiscard]] Status cholesky(const S& s_mat, L& l_mat, int n) noexcept {
  for (int j = 0; j < n; ++j) {  // j outer ascending, i ascending, l ascending
    double s = s_mat.m[j][j];
    for (int l = 0; l < j; ++l) s = s - l_mat.m[j][l] * l_mat.m[j][l];
    if (!(s > 0.0)) return Status::NotPositiveDefinite;
    l_mat.m[j][j] = std::sqrt(s);
    for (int i = j + 1; i < n; ++i) {
      double t = s_mat.m[i][j];
      for (int l = 0; l < j; ++l) t = t - l_mat.m[i][l] * l_mat.m[j][l];
      l_mat.m[i][j] = t / l_mat.m[j][j];
    }
  }
  return Status::Ok;
}

// L y = b: i ascending, sum over l ascending (EQ-03-028).
template <class L, class B, class Y>
void forward_sub(const L& l_mat, const B& b, Y& y, int n) noexcept {
  for (int i = 0; i < n; ++i) {
    double s = b.v[i];
    for (int l = 0; l < i; ++l) s = s - l_mat.m[i][l] * y.v[l];
    y.v[i] = s / l_mat.m[i][i];
  }
}

// L^T x = y: i descending, sum over l ascending (EQ-03-028).
template <class L, class Y, class X>
void back_sub(const L& l_mat, const Y& y, X& x, int n) noexcept {
  for (int i = n - 1; i >= 0; --i) {
    double s = y.v[i];
    for (int l = i + 1; l < n; ++l) s = s - l_mat.m[l][i] * x.v[l];
    x.v[i] = s / l_mat.m[i][i];
  }
}

// sum_i y_i^2, i ascending (NIS with y = L^-1 nu, EQ-03-029).
template <class Y>
[[nodiscard]] double sum_squares(const Y& y, int n) noexcept {
  double s = 0.0;
  for (int i = 0; i < n; ++i) s = s + y.v[i] * y.v[i];
  return s;
}

// ln det S = 2 sum_i ln L_ii, i ascending; the factor 2 is applied after the sum (EQ-03-029).
template <class L>
[[nodiscard]] double ln_det_chol(const L& l_mat, int n) noexcept {
  double s = 0.0;
  for (int i = 0; i < n; ++i) s = s + std::log(l_mat.m[i][i]);
  return 2.0 * s;
}

}  // namespace detail

// ---------------------------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------------------------

template <int R, int C>
[[nodiscard]] constexpr Mat<R, C> zeros() noexcept {
  return Mat<R, C>{};
}

template <int N>
[[nodiscard]] constexpr Vec<N> zeros_vec() noexcept {
  return Vec<N>{};
}

template <int N>
[[nodiscard]] constexpr Mat<N, N> identity() noexcept {
  Mat<N, N> r{};
  for (int i = 0; i < N; ++i) r.m[i][i] = 1.0;
  return r;
}

// ---------------------------------------------------------------------------------------------
// Element-wise operations, transpose
// ---------------------------------------------------------------------------------------------

template <int R, int C>
[[nodiscard]] Mat<R, C> add(const Mat<R, C>& a, const Mat<R, C>& b) noexcept {
  Mat<R, C> r{};
  detail::add_m(a, b, r, R, C);
  return r;
}

template <int R, int C>
[[nodiscard]] Mat<R, C> sub(const Mat<R, C>& a, const Mat<R, C>& b) noexcept {
  Mat<R, C> r{};
  detail::sub_m(a, b, r, R, C);
  return r;
}

template <int R, int C>
[[nodiscard]] Mat<R, C> scale(double lambda, const Mat<R, C>& a) noexcept {
  Mat<R, C> r{};
  detail::scale_m(lambda, a, r, R, C);
  return r;
}

// (l1 X1) + (l2 X2)
template <int R, int C>
[[nodiscard]] Mat<R, C> lincomb(double l1, const Mat<R, C>& x1, double l2, const Mat<R, C>& x2) noexcept {
  Mat<R, C> r{};
  detail::lincomb_m(l1, x1, l2, x2, r, R, C);
  return r;
}

// ((l1 X1) + (l2 X2)) + (l3 X3)   (3.10.1)
template <int R, int C>
[[nodiscard]] Mat<R, C> lincomb(double l1, const Mat<R, C>& x1, double l2, const Mat<R, C>& x2, double l3,
                                const Mat<R, C>& x3) noexcept {
  Mat<R, C> r{};
  detail::lincomb_m(l1, x1, l2, x2, l3, x3, r, R, C);
  return r;
}

template <int N>
[[nodiscard]] Vec<N> add(const Vec<N>& a, const Vec<N>& b) noexcept {
  Vec<N> r{};
  detail::add_v(a, b, r, N);
  return r;
}

template <int N>
[[nodiscard]] Vec<N> sub(const Vec<N>& a, const Vec<N>& b) noexcept {
  Vec<N> r{};
  detail::sub_v(a, b, r, N);
  return r;
}

template <int N>
[[nodiscard]] Vec<N> scale(double lambda, const Vec<N>& a) noexcept {
  Vec<N> r{};
  detail::scale_v(lambda, a, r, N);
  return r;
}

template <int N>
[[nodiscard]] Vec<N> lincomb(double l1, const Vec<N>& x1, double l2, const Vec<N>& x2) noexcept {
  Vec<N> r{};
  detail::lincomb_v(l1, x1, l2, x2, r, N);
  return r;
}

template <int N>
[[nodiscard]] Vec<N> lincomb(double l1, const Vec<N>& x1, double l2, const Vec<N>& x2, double l3,
                             const Vec<N>& x3) noexcept {
  Vec<N> r{};
  detail::lincomb_v(l1, x1, l2, x2, l3, x3, r, N);
  return r;
}

template <int R, int C>
[[nodiscard]] Mat<C, R> transpose(const Mat<R, C>& a) noexcept {
  Mat<C, R> r{};
  detail::transpose_m(a, r, R, C);
  return r;
}

// ---------------------------------------------------------------------------------------------
// Products: EQ-03-026
// ---------------------------------------------------------------------------------------------

template <int R, int K, int C>
[[nodiscard]] Mat<R, C> mul(const Mat<R, K>& a, const Mat<K, C>& b) noexcept {
  Mat<R, C> r{};
  detail::mul_mm(a, b, r, R, K, C);
  return r;
}

template <int R, int C>
[[nodiscard]] Vec<R> mul(const Mat<R, C>& a, const Vec<C>& x) noexcept {
  Vec<R> r{};
  detail::mul_mv(a, x, r, R, C);
  return r;
}

template <int N>
[[nodiscard]] double dot(const Vec<N>& a, const Vec<N>& b) noexcept {
  return detail::dot(a, b, N);
}

// ||A||_1 = max_l sum_i |A_il|, sums in ascending i (3.10.3). A NaN column sum is never larger
// than best, so the caller checks finiteness first (expm_pade13 does).
template <int R, int C>
[[nodiscard]] double norm1(const Mat<R, C>& a) noexcept {
  double best = 0.0;
  for (int l = 0; l < C; ++l) {
    double s = 0.0;
    for (int i = 0; i < R; ++i) s = s + std::fabs(a.m[i][l]);
    if (s > best) best = s;
  }
  return best;
}

// ---------------------------------------------------------------------------------------------
// Cholesky and substitution: EQ-03-027, EQ-03-028
// ---------------------------------------------------------------------------------------------

// S = L L^T. Reads only the lower triangle of S (S is not symmetrised by callers, CH07 7.4).
// The strict upper triangle of L is zero. Returns NotPositiveDefinite when a pivot s is not > 0
// (also NaN); L is then partly filled and must not be used. l_mat must not alias s_mat.
template <int N>
[[nodiscard]] Status cholesky(const Mat<N, N>& s_mat, Mat<N, N>& l_mat) noexcept {
  l_mat = Mat<N, N>{};
  return detail::cholesky(s_mat, l_mat, N);
}

template <int N>
[[nodiscard]] Vec<N> forward_sub(const Mat<N, N>& l_mat, const Vec<N>& b) noexcept {
  Vec<N> y{};
  detail::forward_sub(l_mat, b, y, N);
  return y;
}

template <int N>
[[nodiscard]] Vec<N> back_sub(const Mat<N, N>& l_mat, const Vec<N>& y) noexcept {
  Vec<N> x{};
  detail::back_sub(l_mat, y, x, N);
  return x;
}

// S^-1 b = back(L, fwd(L, b)); no inverse is formed (3.10.1).
template <int N>
[[nodiscard]] Vec<N> chol_solve(const Mat<N, N>& l_mat, const Vec<N>& b) noexcept {
  return back_sub(l_mat, forward_sub(l_mat, b));
}

// ---------------------------------------------------------------------------------------------
// NIS, ln det S and the Gaussian log-likelihood: EQ-03-029
// ---------------------------------------------------------------------------------------------

template <int N>
[[nodiscard]] double sum_squares(const Vec<N>& y) noexcept {
  return detail::sum_squares(y, N);
}

template <int N>
[[nodiscard]] double ln_det_chol(const Mat<N, N>& l_mat) noexcept {
  return detail::ln_det_chol(l_mat, N);
}

// l = (-1/2 NIS - 1/2 ln det S) - (m/2) LN_2PI, m = innovation dimension. m/2 is exact.
[[nodiscard]] inline double gauss_log_likelihood(double nis, double ln_det, int m) noexcept {
  return (-0.5 * nis - 0.5 * ln_det) - (0.5 * static_cast<double>(m)) * sim::constants::LN_2PI;
}

template <int M>
struct InnovationStats {
  Status status;
  Mat<M, M> l;  // Cholesky factor of S
  Vec<M> y;     // L^-1 nu
  double nis;
  double ln_det;
  double log_lik;
};

// y = L^-1 nu, NIS, ln det S and l in the EQ-03-029 order from a Cholesky factor L of S that the
// caller already has (for example the one of joseph_update). status is Ok.
template <int M>
[[nodiscard]] InnovationStats<M> innovation_stats_from_chol(const Mat<M, M>& l_mat, const Vec<M>& nu) noexcept {
  InnovationStats<M> r{};
  r.status = Status::Ok;
  r.l = l_mat;
  r.y = forward_sub(l_mat, nu);
  r.nis = sum_squares(r.y);
  r.ln_det = ln_det_chol(l_mat);
  r.log_lik = gauss_log_likelihood(r.nis, r.ln_det, M);
  return r;
}

// Cholesky of S, then innovation_stats_from_chol. On NotPositiveDefinite only status is valid.
template <int M>
[[nodiscard]] InnovationStats<M> innovation_stats(const Mat<M, M>& s_mat, const Vec<M>& nu) noexcept {
  Mat<M, M> l{};
  const Status st = cholesky(s_mat, l);
  if (st != Status::Ok) {
    InnovationStats<M> r{};
    r.status = st;
    r.l = l;
    return r;
  }
  return innovation_stats_from_chol(l, nu);
}

}  // namespace sim::linalg
