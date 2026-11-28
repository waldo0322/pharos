// SPDX-License-Identifier: MIT
// src/control/tracker/motion.hpp (sim_control, internal). MDL-TRK-MOTION-v1 (CH07 7.3): CV, CT and CA transitions,
// Jacobians and process noise (EQ-07-006 - EQ-07-014, DWNA and CWNA), the noise-size rule (EQ-07-016, EQ-07-017)
// and the block-matrix exponential that cross-checks the CWNA closed forms (7.3.2).
// Mode states use the compact mode layout of 7.3.1: CV (pE pN pU vE vN vU), CT (..., omega), CA (p, v, a).
#pragma once

#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "control/tracker/tracker_config.hpp"
#include "core/linalg/linalg.hpp"
#include "core/linalg/linalg_var.hpp"
#include "core/num/expm.hpp"

namespace sim::control {

// 7.3.1 / EQ-07-018: mode dimension and the union-state index (0..9) of compact component i.
[[nodiscard]] constexpr int mode_dim(ModeId m) noexcept {
  return m == ModeId::CV ? 6 : (m == ModeId::CT ? 7 : (m == ModeId::CA ? 9 : 0));
}
[[nodiscard]] constexpr int union_index(ModeId m, int i) noexcept { return (m == ModeId::CT && i == 6) ? 9 : i; }

// EQ-07-010: s, c and their omega derivatives; series branch for |omega * dt| < 1e-2.
struct CtTerms {
  double s, c, ds, dc;
};
[[nodiscard]] CtTerms ct_terms(double omega, double dt) noexcept;

// EQ-07-016 / EQ-07-017: per-class process noise sizes.
struct ClassNoise {
  double a_m;          // a_M
  double sigma_v_cv;   // sigma_v,CV
  double sigma_v_ct;   // sigma_v,CT
  double sigma_a;      // CA acceleration increment
  double omega_m;      // omega_M
  double sigma_omega;  // sigma_omega
};
[[nodiscard]] ClassNoise class_noise(const ClassParams& c) noexcept;

// Noise of one mode: sigma_v (CV, CT position-velocity), sigma_omega (CT), sigma_a (CA).
struct ModeNoise {
  double sigma_v = 0.0;
  double sigma_omega = 0.0;
  double sigma_a = 0.0;
};

// EQ-07-007 (DWNA) / EQ-07-008 (CWNA, q = sigma_v^2 Delta_ref, Delta_ref = kCwnaDtRefS) for CV; the same block is
// CT's position-velocity block.
[[nodiscard]] Mat<6, 6> q_cv(double dt, double sigma_v, NoiseTime noise) noexcept;
// EQ-07-012 (DWNA: sigma_omega^2 dt^2; CWNA: q_omega dt).
[[nodiscard]] Mat<7, 7> q_ct(double dt, double sigma_v, double sigma_omega, NoiseTime noise) noexcept;
// EQ-07-014 (DWNA: sigma_a^2 G3 G3^T kron I3; CWNA: q_a [...] kron I3, q_a = sigma_a^2 / Delta_ref).
[[nodiscard]] Mat<9, 9> q_ca(double dt, double sigma_a, NoiseTime noise) noexcept;

// EQ-07-006 / EQ-07-013 transition matrices.
[[nodiscard]] Mat<6, 6> f_cv(double dt) noexcept;
[[nodiscard]] Mat<9, 9> f_ca(double dt) noexcept;
// EQ-07-009 and EQ-07-011: CT transition of x (7 components) and its Jacobian at x.
struct CtStep {
  Vec<7> x;
  Mat<7, 7> f;
};
[[nodiscard]] CtStep ct_step(const Vec<7>& x, double dt) noexcept;

// One mode prediction step without noise: x- = f_j(x, dt) and F_j at x (compact layout, run-time size).
void mode_transition(ModeId mode, const linalg::VarVec& x, double dt, linalg::VarVec& x_out,
                     linalg::VarMat& f_out) noexcept;
[[nodiscard]] linalg::VarMat mode_q(ModeId mode, double dt, const ModeNoise& noise, NoiseTime time) noexcept;

// The block-matrix exponential of 7.3.2 (below EQ-07-008) for one axis of dimension N:
// exp([[-A, Bq], [0, A^T]] dt) = [[., M12], [0, M22]], F = M22^T, Q = F M12. It gives the CWNA closed forms of
// EQ-07-008 and EQ-07-014 again and is used only to cross-check them (TV-TRK-022).
template <int N>
struct VanLoan {
  num::Status status;
  Mat<N, N> f;
  Mat<N, N> q;
};
template <int N>
[[nodiscard]] VanLoan<N> van_loan(const Mat<N, N>& a, const Mat<N, N>& bq, double dt) noexcept {
  Mat<2 * N, 2 * N> m{};
  for (int i = 0; i < N; ++i) {
    for (int j = 0; j < N; ++j) {
      m.m[i][j] = -a.m[i][j];
      m.m[i][N + j] = bq.m[i][j];
      m.m[N + i][N + j] = a.m[j][i];
    }
  }
  const num::ExpmResult<2 * N> e = num::expm_pade13(m, dt);
  VanLoan<N> out{};
  out.status = e.status;
  if (e.status != num::Status::Ok) return out;
  Mat<N, N> m12{};
  for (int i = 0; i < N; ++i)
    for (int j = 0; j < N; ++j) {
      m12.m[i][j] = e.e.m[i][N + j];
      out.f.m[i][j] = e.e.m[N + j][N + i];  // F = M22^T
    }
  out.q = linalg::mul(out.f, m12);
  return out;
}

}  // namespace sim::control
