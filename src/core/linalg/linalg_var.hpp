// SPDX-License-Identifier: MIT
// src/core/linalg/linalg_var.hpp (sim_base, internal). Run-time sized vectors and matrices with the fixed
// capacity 10 of CH02 2.4a (row-major, row and column counts), and the INF-NUM-v1 N1 LINALG operations on them
// (CH03 3.10.1, EQ-03-026 - EQ-03-029). They serve the mode state dimension that CH07 chooses at run time (the
// per-mode IMM predictions and the EQ-07-028 update, one measurement of 3 components per update); the largest
// run-time size is the union state 10 (CH07 EQ-07-018). Every operation calls the kernel of linalg.hpp that the
// fixed-size function calls, so both give the same bits on every size.
// Preconditions (not checked, as for the fixed-size types, whose sizes the compiler checks): every
// size is in [0, kVarMax] and the operand shapes agree. Functions that return a Status check the
// shapes and report a mismatch as OutOfDomain.
#pragma once

#include <pharos/types.hpp>

#include "core/linalg/linalg.hpp"
#include "core/num/status.hpp"

namespace sim::linalg {

inline constexpr int kVarMax = 10;

struct VarVec {
  int n = 0;
  double v[kVarMax] = {};

  [[nodiscard]] static VarVec zeros(int size) noexcept {
    VarVec r;
    r.n = size;
    return r;
  }
};

struct VarMat {  // row-major; elements outside rows x cols are zero
  int rows = 0;
  int cols = 0;
  double m[kVarMax][kVarMax] = {};

  [[nodiscard]] static VarMat zeros(int r, int c) noexcept {
    VarMat o;
    o.rows = r;
    o.cols = c;
    return o;
  }
  [[nodiscard]] static VarMat identity(int size) noexcept {
    VarMat o = zeros(size, size);
    for (int i = 0; i < size; ++i) o.m[i][i] = 1.0;
    return o;
  }
};

[[nodiscard]] inline bool var_size_ok(int n) noexcept { return n >= 0 && n <= kVarMax; }

// ---------------------------------------------------------------------------------------------
// Conversions to and from the CH02 2.4a fixed-size types (copies only).
// ---------------------------------------------------------------------------------------------

// The leading n <= N elements of x.
template <int N>
[[nodiscard]] VarVec to_var(const Vec<N>& x, int n = N) noexcept {
  VarVec o = VarVec::zeros(n);
  for (int i = 0; i < n; ++i) o.v[i] = x.v[i];
  return o;
}

// The leading rows x cols block (rows <= R, cols <= C) of x.
template <int R, int C>
[[nodiscard]] VarMat to_var(const Mat<R, C>& x, int rows = R, int cols = C) noexcept {
  VarMat o = VarMat::zeros(rows, cols);
  for (int i = 0; i < rows; ++i)
    for (int j = 0; j < cols; ++j) o.m[i][j] = x.m[i][j];
  return o;
}

// The leading min(x.n, N) elements of x; the rest of the result is zero.
template <int N>
[[nodiscard]] Vec<N> to_vec(const VarVec& x) noexcept {
  Vec<N> o{};
  for (int i = 0; i < x.n && i < N; ++i) o.v[i] = x.v[i];
  return o;
}

// The leading min(x.rows, R) x min(x.cols, C) block of x; the rest of the result is zero.
template <int R, int C>
[[nodiscard]] Mat<R, C> to_mat(const VarMat& x) noexcept {
  Mat<R, C> o{};
  for (int i = 0; i < x.rows && i < R; ++i)
    for (int j = 0; j < x.cols && j < C; ++j) o.m[i][j] = x.m[i][j];
  return o;
}

// ---------------------------------------------------------------------------------------------
// Element-wise operations, transpose (3.10.1)
// ---------------------------------------------------------------------------------------------

[[nodiscard]] inline VarMat add(const VarMat& a, const VarMat& b) noexcept {
  VarMat r = VarMat::zeros(a.rows, a.cols);
  detail::add_m(a, b, r, a.rows, a.cols);
  return r;
}

[[nodiscard]] inline VarMat sub(const VarMat& a, const VarMat& b) noexcept {
  VarMat r = VarMat::zeros(a.rows, a.cols);
  detail::sub_m(a, b, r, a.rows, a.cols);
  return r;
}

[[nodiscard]] inline VarMat scale(double lambda, const VarMat& a) noexcept {
  VarMat r = VarMat::zeros(a.rows, a.cols);
  detail::scale_m(lambda, a, r, a.rows, a.cols);
  return r;
}

[[nodiscard]] inline VarMat lincomb(double l1, const VarMat& x1, double l2, const VarMat& x2) noexcept {
  VarMat r = VarMat::zeros(x1.rows, x1.cols);
  detail::lincomb_m(l1, x1, l2, x2, r, x1.rows, x1.cols);
  return r;
}

[[nodiscard]] inline VarMat lincomb(double l1, const VarMat& x1, double l2, const VarMat& x2, double l3,
                                    const VarMat& x3) noexcept {
  VarMat r = VarMat::zeros(x1.rows, x1.cols);
  detail::lincomb_m(l1, x1, l2, x2, l3, x3, r, x1.rows, x1.cols);
  return r;
}

[[nodiscard]] inline VarVec add(const VarVec& a, const VarVec& b) noexcept {
  VarVec r = VarVec::zeros(a.n);
  detail::add_v(a, b, r, a.n);
  return r;
}

[[nodiscard]] inline VarVec sub(const VarVec& a, const VarVec& b) noexcept {
  VarVec r = VarVec::zeros(a.n);
  detail::sub_v(a, b, r, a.n);
  return r;
}

[[nodiscard]] inline VarVec scale(double lambda, const VarVec& a) noexcept {
  VarVec r = VarVec::zeros(a.n);
  detail::scale_v(lambda, a, r, a.n);
  return r;
}

[[nodiscard]] inline VarVec lincomb(double l1, const VarVec& x1, double l2, const VarVec& x2) noexcept {
  VarVec r = VarVec::zeros(x1.n);
  detail::lincomb_v(l1, x1, l2, x2, r, x1.n);
  return r;
}

[[nodiscard]] inline VarVec lincomb(double l1, const VarVec& x1, double l2, const VarVec& x2, double l3,
                                    const VarVec& x3) noexcept {
  VarVec r = VarVec::zeros(x1.n);
  detail::lincomb_v(l1, x1, l2, x2, l3, x3, r, x1.n);
  return r;
}

[[nodiscard]] inline VarMat transpose(const VarMat& a) noexcept {
  VarMat r = VarMat::zeros(a.cols, a.rows);
  detail::transpose_m(a, r, a.rows, a.cols);
  return r;
}

// ---------------------------------------------------------------------------------------------
// Products: EQ-03-026 (a.cols == b.rows, a.cols == x.n)
// ---------------------------------------------------------------------------------------------

[[nodiscard]] inline VarMat mul(const VarMat& a, const VarMat& b) noexcept {
  VarMat r = VarMat::zeros(a.rows, b.cols);
  detail::mul_mm(a, b, r, a.rows, a.cols, b.cols);
  return r;
}

[[nodiscard]] inline VarVec mul(const VarMat& a, const VarVec& x) noexcept {
  VarVec r = VarVec::zeros(a.rows);
  detail::mul_mv(a, x, r, a.rows, a.cols);
  return r;
}

[[nodiscard]] inline double dot(const VarVec& a, const VarVec& b) noexcept { return detail::dot(a, b, a.n); }

// ---------------------------------------------------------------------------------------------
// Cholesky and substitution: EQ-03-027, EQ-03-028
// ---------------------------------------------------------------------------------------------

// S = L L^T as the fixed-size cholesky; l_mat becomes n x n with a zero strict upper triangle.
// A non-square or oversized S gives OutOfDomain. l_mat must not alias s_mat.
[[nodiscard]] inline Status cholesky(const VarMat& s_mat, VarMat& l_mat) noexcept {
  if (s_mat.rows != s_mat.cols || !var_size_ok(s_mat.rows)) return Status::OutOfDomain;
  l_mat = VarMat::zeros(s_mat.rows, s_mat.rows);
  return detail::cholesky(s_mat, l_mat, s_mat.rows);
}

[[nodiscard]] inline VarVec forward_sub(const VarMat& l_mat, const VarVec& b) noexcept {
  VarVec y = VarVec::zeros(b.n);
  detail::forward_sub(l_mat, b, y, b.n);
  return y;
}

[[nodiscard]] inline VarVec back_sub(const VarMat& l_mat, const VarVec& y) noexcept {
  VarVec x = VarVec::zeros(y.n);
  detail::back_sub(l_mat, y, x, y.n);
  return x;
}

[[nodiscard]] inline VarVec chol_solve(const VarMat& l_mat, const VarVec& b) noexcept {
  return back_sub(l_mat, forward_sub(l_mat, b));
}

// ---------------------------------------------------------------------------------------------
// NIS, ln det S and the Gaussian log-likelihood: EQ-03-029
// ---------------------------------------------------------------------------------------------

[[nodiscard]] inline double sum_squares(const VarVec& y) noexcept { return detail::sum_squares(y, y.n); }

[[nodiscard]] inline double ln_det_chol(const VarMat& l_mat) noexcept {
  return detail::ln_det_chol(l_mat, l_mat.rows);
}

struct VarInnovationStats {
  Status status = Status::Ok;
  VarMat l;  // Cholesky factor of S
  VarVec y;  // L^-1 nu
  double nis = 0.0;
  double ln_det = 0.0;
  double log_lik = 0.0;
};

// As the fixed-size innovation_stats_from_chol; m = nu.n. A shape mismatch gives OutOfDomain.
[[nodiscard]] inline VarInnovationStats innovation_stats_from_chol(const VarMat& l_mat, const VarVec& nu) noexcept {
  VarInnovationStats r;
  if (l_mat.rows != l_mat.cols || l_mat.rows != nu.n || !var_size_ok(nu.n)) {
    r.status = Status::OutOfDomain;
    return r;
  }
  r.l = l_mat;
  r.y = forward_sub(l_mat, nu);
  r.nis = sum_squares(r.y);
  r.ln_det = ln_det_chol(l_mat);
  r.log_lik = gauss_log_likelihood(r.nis, r.ln_det, nu.n);
  return r;
}

// As the fixed-size innovation_stats. On a failure only status (and the partial l) is valid.
[[nodiscard]] inline VarInnovationStats innovation_stats(const VarMat& s_mat, const VarVec& nu) noexcept {
  VarInnovationStats r;
  if (s_mat.rows != nu.n) {
    r.status = Status::OutOfDomain;
    return r;
  }
  r.status = cholesky(s_mat, r.l);
  if (r.status != Status::Ok) return r;
  return innovation_stats_from_chol(r.l, nu);
}

}  // namespace sim::linalg
