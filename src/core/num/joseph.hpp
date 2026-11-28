// SPDX-License-Identifier: MIT
// src/core/num/joseph.hpp (sim_base, internal). INF-NUM-v1 N2 JOSEPH (CH03 3.10.2, EQ-03-030):
// Kalman gain from the Cholesky factor of S, Joseph-form covariance update and symmetrisation,
// in the operation order of the 3.10.2 pseudocode. The update is written once, on the run-time
// sized types of linalg_var.hpp (state and measurement dimensions up to the capacity 10 of CH02 2.4a, for the
// run-time mode state dimension of CH07 EQ-07-028); the fixed-size form copies its arguments in and the results out.
#pragma once

#include <pharos/types.hpp>

#include "core/linalg/linalg.hpp"
#include "core/linalg/linalg_var.hpp"
#include "core/num/status.hpp"

namespace sim::num {

using sim::linalg::VarMat;
using sim::linalg::VarVec;

namespace detail {

// The symmetrisation step of 3.10.2 on the leading n x n block: for i < j, v = 0.5 (A_ij + A_ji) on
// both sides. The diagonal is not rewritten (0.5 (A_ii + A_ii) = A_ii exactly).
template <class A>
void symmetrize(A& a, int n) noexcept {
  for (int i = 0; i < n; ++i) {
    for (int j = i + 1; j < n; ++j) {
      const double v = 0.5 * (a.m[i][j] + a.m[j][i]);
      a.m[i][j] = v;
      a.m[j][i] = v;
    }
  }
}

}  // namespace detail

template <int N>
void symmetrize(Mat<N, N>& a) noexcept {
  detail::symmetrize(a, N);
}

// a must be square.
inline void symmetrize(VarMat& a) noexcept { detail::symmetrize(a, a.rows); }

struct VarJosephResult {
  Status status = Status::Ok;
  VarVec x;  // x+ = x + K nu
  VarMat p;  // P+ after symmetrisation
  VarMat s;  // S = H U + R, not symmetrised (CH07 uses this value)
  VarMat l;  // Cholesky factor of S
  VarMat k;  // gain K = U S^-1
};

// x: prior state (n), p: prior covariance P- (n x n), h: measurement matrix (m x n), r: measurement
// covariance (m x m), nu: innovation z - H x- (m; formed by the caller, angle components wrapped
// there). 1 <= n, m <= kVarMax. On NotPositiveDefinite (Cholesky of S) only s is valid; a shape
// mismatch gives OutOfDomain and nothing else.
[[nodiscard]] inline VarJosephResult joseph_update(const VarVec& x, const VarMat& p, const VarMat& h, const VarMat& r,
                                                   const VarVec& nu) noexcept {
  using namespace sim::linalg;
  VarJosephResult out;
  const int n = x.n;
  const int m = h.rows;
  if (n < 1 || m < 1 || !var_size_ok(n) || !var_size_ok(m) || p.rows != n || p.cols != n || h.cols != n ||
      r.rows != m || r.cols != m || nu.n != m) {
    out.status = Status::OutOfDomain;
    return out;
  }
  const VarMat u = mul(p, transpose(h));  // U = P H^T            (EQ-03-026)
  out.s = add(mul(h, u), r);              // S = H U + R
  out.status = cholesky(out.s, out.l);
  if (out.status != Status::Ok) return out;
  out.k = VarMat::zeros(n, m);
  for (int a = 0; a < n; ++a) {           // K[a,:] = back(L, fwd(L, U[a,:]))
    VarVec row = VarVec::zeros(m);
    for (int j = 0; j < m; ++j) row.v[j] = u.m[a][j];
    const VarVec ka = chol_solve(out.l, row);
    for (int j = 0; j < m; ++j) out.k.m[a][j] = ka.v[j];
  }
  out.x = add(x, mul(out.k, nu));                             // x+ = x + K nu
  const VarMat a_mat = sub(VarMat::identity(n), mul(out.k, h));  // A = I - K H
  const VarMat p1 = mul(mul(a_mat, p), transpose(a_mat));     // P1 = (A P) A^T
  const VarMat p2 = mul(mul(out.k, r), transpose(out.k));     // P2 = (K R) K^T
  out.p = add(p1, p2);
  symmetrize(out.p);
  return out;
}

template <int N, int M>
struct JosephResult {
  Status status;
  Vec<N> x;     // x+ = x + K nu
  Mat<N, N> p;  // P+ after symmetrisation
  Mat<M, M> s;  // S = H U + R, not symmetrised (CH07 uses this value)
  Mat<M, M> l;  // Cholesky factor of S
  Mat<N, M> k;  // gain K = U S^-1
};

// The same update on the fixed-size types. On NotPositiveDefinite only s is valid.
template <int N, int M>
[[nodiscard]] JosephResult<N, M> joseph_update(const Vec<N>& x, const Mat<N, N>& p, const Mat<M, N>& h,
                                               const Mat<M, M>& r, const Vec<M>& nu) noexcept {
  using namespace sim::linalg;
  const VarJosephResult d = joseph_update(to_var(x), to_var(p), to_var(h), to_var(r), to_var(nu));
  JosephResult<N, M> out{};
  out.status = d.status;
  out.x = to_vec<N>(d.x);
  out.p = to_mat<N, N>(d.p);
  out.s = to_mat<M, M>(d.s);
  out.l = to_mat<M, M>(d.l);
  out.k = to_mat<N, M>(d.k);
  return out;
}

}  // namespace sim::num
