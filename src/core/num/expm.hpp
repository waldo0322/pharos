// SPDX-License-Identifier: MIT
// src/core/num/expm.hpp (sim_base, internal). INF-NUM-v1 N3 EXPM (CH03 3.10.3): CTMC transition
// matrix exp(Q Delta). Two modes use the expm1 closed form (EQ-03-031); three or more modes use
// Pade 13 scaling and squaring (EQ-03-032) with the partial-pivot LU solve of the 3.10.3 pseudocode.
#pragma once

#include <cmath>

#include <pharos/types.hpp>

#include "core/linalg/linalg.hpp"
#include "core/num/params.hpp"
#include "core/num/status.hpp"

namespace sim::num {

// Two-mode generator Q = [[-q12, q12], [q21, -q21]] (s^-1), Delta in seconds (EQ-03-005).
// g = -expm1(-qS Delta), element = (q / qS) * g, qS = 0 gives I (EQ-03-031).
// SPEC-GAP: the domain of q12, q21 and Delta is not stated (rates are non-negative in CH07); the
// formula is applied as written for any finite input.
[[nodiscard]] Mat<2, 2> ctmc2(double q12, double q21, double delta_s) noexcept;

// Exact Pade [13/13] coefficients b_0 .. b_13 (3.10.3); all are exact in binary64.
inline constexpr double kPade13[14] = {
    64764752532480000.0, 32382376266240000.0, 7771770303897600.0, 1187353796428800.0, 129060195264000.0,
    10559470521600.0,    670442572800.0,      33522128640.0,      1323241920.0,       40840800.0,
    960960.0,            16380.0,             182.0,              1.0};

// Solves A X = B by the lu_solve pseudocode of 3.10.3. A and B are working copies (taken by value).
// Pivot: the smallest row index among the rows with the largest |A[i][k]|; a pivot exactly 0.0 gives
// ZeroPivot (E-NUM).
template <int N, int M>
[[nodiscard]] Status lu_solve(Mat<N, N> a, Mat<N, M> b, Mat<N, M>& x) noexcept {
  for (int k = 0; k < N; ++k) {
    int p = k;
    for (int i = k + 1; i < N; ++i)
      if (std::fabs(a.m[i][k]) > std::fabs(a.m[p][k])) p = i;
    if (a.m[p][k] == 0.0) return Status::ZeroPivot;
    if (p != k) {
      for (int j = 0; j < N; ++j) {
        const double t = a.m[k][j];
        a.m[k][j] = a.m[p][j];
        a.m[p][j] = t;
      }
      for (int j = 0; j < M; ++j) {
        const double t = b.m[k][j];
        b.m[k][j] = b.m[p][j];
        b.m[p][j] = t;
      }
    }
    for (int i = k + 1; i < N; ++i) {
      const double f = a.m[i][k] / a.m[k][k];
      for (int j = k + 1; j < N; ++j) a.m[i][j] = a.m[i][j] - f * a.m[k][j];
      for (int j = 0; j < M; ++j) b.m[i][j] = b.m[i][j] - f * b.m[k][j];
    }
  }
  x = Mat<N, M>{};
  for (int c = 0; c < M; ++c) {
    for (int i = N - 1; i >= 0; --i) {
      double s = b.m[i][c];
      for (int l = i + 1; l < N; ++l) s = s - a.m[i][l] * x.m[l][c];
      x.m[i][c] = s / a.m[i][i];
    }
  }
  return Status::Ok;
}

template <int N>
struct ExpmResult {
  Status status;
  int s;          // scaling exponent of EQ-03-032 (0 for the two-mode closed form)
  Mat<N, N> e;    // exp(Q Delta)
};

namespace detail {

// sum of c_t X_t over the listed terms, left to right, element-wise; the identity term adds c on
// the diagonal and c * 0.0 elsewhere, as an element-wise product with I.
template <int N>
[[nodiscard]] Mat<N, N> pade_poly(const Mat<N, N>& lead, double c6, const Mat<N, N>& a6, double c4,
                                  const Mat<N, N>& a4, double c2, const Mat<N, N>& a2, double c0) noexcept {
  Mat<N, N> r{};
  for (int i = 0; i < N; ++i) {
    for (int j = 0; j < N; ++j) {
      const double id = (i == j) ? 1.0 : 0.0;
      r.m[i][j] = (((lead.m[i][j] + c6 * a6.m[i][j]) + c4 * a4.m[i][j]) + c2 * a2.m[i][j]) + c0 * id;
    }
  }
  return r;
}

// (c6 A6 + c4 A4) + c2 A2, element-wise, left to right.
template <int N>
[[nodiscard]] Mat<N, N> pade_inner(double c6, const Mat<N, N>& a6, double c4, const Mat<N, N>& a4, double c2,
                                   const Mat<N, N>& a2) noexcept {
  Mat<N, N> r{};
  for (int i = 0; i < N; ++i)
    for (int j = 0; j < N; ++j) r.m[i][j] = (c6 * a6.m[i][j] + c4 * a4.m[i][j]) + c2 * a2.m[i][j];
  return r;
}

// A = Q Delta element-wise. Returns false when an element of A is NaN or +-Inf.
template <int N>
[[nodiscard]] bool scaled_generator(const Mat<N, N>& q, double delta_s, Mat<N, N>& a) noexcept {
  bool finite = true;
  for (int i = 0; i < N; ++i) {
    for (int j = 0; j < N; ++j) {
      a.m[i][j] = q.m[i][j] * delta_s;
      if (!std::isfinite(a.m[i][j])) finite = false;
    }
  }
  return finite;
}

}  // namespace detail

// exp(Q Delta) by Pade 13 scaling and squaring (EQ-03-032). The degree is always 13.
// s = min{s >= 0 : ||A||_1 <= THETA13 2^s} by the loop of 3.10.3 (no log2); 2^-s scaling is exact.
template <int N>
[[nodiscard]] ExpmResult<N> expm_pade13(const Mat<N, N>& q, double delta_s) noexcept {
  using namespace sim::linalg;
  ExpmResult<N> out{};
  Mat<N, N> a{};
  // A Q Delta with a NaN or infinite element is outside the method (E-NUM, 3.10.3): OutOfDomain, tested element
  // by element because a NaN would not show in the norm.
  if (!detail::scaled_generator(q, delta_s, a)) {
    out.status = Status::OutOfDomain;
    return out;
  }
  const double norm = norm1(a);
  int s = 0;
  while (norm > kTheta13 * std::ldexp(1.0, s)) ++s;
  const double scale = std::ldexp(1.0, -s);
  for (int i = 0; i < N; ++i)
    for (int j = 0; j < N; ++j) a.m[i][j] = a.m[i][j] * scale;

  const Mat<N, N> a2 = mul(a, a);
  const Mat<N, N> a4 = mul(a2, a2);
  const Mat<N, N> a6 = mul(a4, a2);
  const double* b = kPade13;
  // U = A (A6 (b13 A6 + b11 A4 + b9 A2) + b7 A6 + b5 A4 + b3 A2 + b1 I)
  const Mat<N, N> tu = mul(a6, detail::pade_inner(b[13], a6, b[11], a4, b[9], a2));
  const Mat<N, N> u = mul(a, detail::pade_poly(tu, b[7], a6, b[5], a4, b[3], a2, b[1]));
  // V = A6 (b12 A6 + b10 A4 + b8 A2) + b6 A6 + b4 A4 + b2 A2 + b0 I
  const Mat<N, N> tv = mul(a6, detail::pade_inner(b[12], a6, b[10], a4, b[8], a2));
  const Mat<N, N> v = detail::pade_poly(tv, b[6], a6, b[4], a4, b[2], a2, b[0]);
  // (V - U) R = V + U
  Mat<N, N> r{};
  out.status = lu_solve(sub(v, u), add(v, u), r);
  if (out.status != Status::Ok) return out;
  for (int t = 0; t < s; ++t) r = mul(r, r);
  out.s = s;
  out.e = r;
  return out;
}

// CTMC transition over Delta for a generator with N modes: EQ-03-031 for N = 2 (q12 = Q[0][1],
// q21 = Q[1][0]), EQ-03-032 for N >= 3. A non-finite Q Delta is OutOfDomain on both paths.
template <int N>
[[nodiscard]] ExpmResult<N> ctmc_transition(const Mat<N, N>& q, double delta_s) noexcept {
  if constexpr (N == 2) {
    ExpmResult<2> out{};
    Mat<2, 2> a{};
    if (!detail::scaled_generator(q, delta_s, a)) {
      out.status = Status::OutOfDomain;
      return out;
    }
    out.status = Status::Ok;
    out.s = 0;
    out.e = ctmc2(q.m[0][1], q.m[1][0], delta_s);
    return out;
  } else {
    static_assert(N >= 3, "a CTMC needs at least two modes");
    return expm_pade13(q, delta_s);
  }
}

}  // namespace sim::num
