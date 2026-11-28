// SPDX-License-Identifier: MIT
// src/control/tracker/motion.cpp (sim_control). MDL-TRK-MOTION-v1, CH07 7.3.
#include "control/tracker/motion.hpp"

#include <cmath>

#include "core/linalg/linalg.hpp"

namespace sim::control {

// EQ-07-010. The branch test |x| >= 1e-2 and each value follow the order of the equation as written, left to right.
// SPEC-GAP: EQ-07-010 says "in the order of the equation" but a formula does not fix every association. Chosen:
// closed form s = sin x / w, c = (2 h h) / w with h = sin(x/2), ds = (dt cos x) / w - sin x / (w w),
// dc = (dt sin x) / w - (2 h h) / (w w); series s = dt ((1 - x2/6) + x4/120), c = (((w dt) dt) / 2) (...),
// ds = -(((w dt) dt) dt) / 3 (...), dc = ((dt dt) / 2) (...), x2 = x x, x4 = x2 x2.
CtTerms ct_terms(double omega, double dt) noexcept {
  const double x = omega * dt;
  if (std::fabs(x) >= 1e-2) {
    const double sx = std::sin(x);
    const double cx = std::cos(x);
    const double h = std::sin(x / 2.0);
    const double two_h2 = 2.0 * h * h;
    return CtTerms{sx / omega, two_h2 / omega, (dt * cx) / omega - sx / (omega * omega),
                   (dt * sx) / omega - two_h2 / (omega * omega)};
  }
  const double x2 = x * x;
  const double x4 = x2 * x2;
  const double s = dt * ((1.0 - x2 / 6.0) + x4 / 120.0);
  const double c = (omega * dt * dt / 2.0) * ((1.0 - x2 / 12.0) + x4 / 360.0);
  const double ds = (-(omega * dt * dt * dt) / 3.0) * ((1.0 - x2 / 10.0) + x4 / 280.0);
  const double dc = (dt * dt / 2.0) * ((1.0 - x2 / 4.0) + x4 / 72.0);
  return CtTerms{s, c, ds, dc};
}

ClassNoise class_noise(const ClassParams& c) noexcept {
  ClassNoise n{};
  n.a_m = std::sqrt(c.a_lat_max_mps2 * c.a_lat_max_mps2 + c.a_lon_max_mps2 * c.a_lon_max_mps2);
  const double a_ct = (c.ct_sigma_basis == CtSigmaBasis::TOTAL) ? n.a_m : c.a_lon_max_mps2;
  n.sigma_v_cv = c.cv_sigma_frac * n.a_m;
  n.sigma_v_ct = c.man_sigma_frac * a_ct;
  n.sigma_a = c.man_sigma_frac * n.a_m;
  n.omega_m = c.a_lat_max_mps2 / c.v_min_mps;
  n.sigma_omega = n.omega_m / c.omega_tau_s;
  return n;
}

// SPEC-GAP: EQ-07-007, EQ-07-008, EQ-07-012 and EQ-07-014 give no operation order. Chosen: DWNA elements as
// (sigma * sigma) * (G_i * G_j) with G = (dt*dt/2, dt[, 1]); CWNA elements as q * (polynomial in dt written left to
// right, e.g. dt*dt*dt/3); CT omega term (sigma_w * sigma_w) * (dt * dt) or q_w * dt.
Mat<6, 6> q_cv(double dt, double sigma_v, NoiseTime noise) noexcept {
  double qpp = 0.0;
  double qpv = 0.0;
  double qvv = 0.0;
  if (noise == NoiseTime::DWNA) {
    const double s2 = sigma_v * sigma_v;
    const double g0 = dt * dt / 2.0;
    const double g1 = dt;
    qpp = s2 * (g0 * g0);
    qpv = s2 * (g0 * g1);
    qvv = s2 * (g1 * g1);
  } else {
    const double q = (sigma_v * sigma_v) * kCwnaDtRefS;  // EQ-07-017
    qpp = q * (dt * dt * dt / 3.0);
    qpv = q * (dt * dt / 2.0);
    qvv = q * dt;
  }
  Mat<6, 6> out{};
  for (int i = 0; i < 3; ++i) {
    out.m[i][i] = qpp;
    out.m[i][i + 3] = qpv;
    out.m[i + 3][i] = qpv;
    out.m[i + 3][i + 3] = qvv;
  }
  return out;
}

Mat<7, 7> q_ct(double dt, double sigma_v, double sigma_omega, NoiseTime noise) noexcept {
  const Mat<6, 6> b = q_cv(dt, sigma_v, noise);
  Mat<7, 7> out{};
  for (int i = 0; i < 6; ++i)
    for (int j = 0; j < 6; ++j) out.m[i][j] = b.m[i][j];
  if (noise == NoiseTime::DWNA) {
    out.m[6][6] = (sigma_omega * sigma_omega) * (dt * dt);
  } else {
    out.m[6][6] = ((sigma_omega * sigma_omega) * kCwnaDtRefS) * dt;
  }
  return out;
}

Mat<9, 9> q_ca(double dt, double sigma_a, NoiseTime noise) noexcept {
  double blk[3][3] = {};
  if (noise == NoiseTime::DWNA) {
    const double s2 = sigma_a * sigma_a;
    const double g[3] = {dt * dt / 2.0, dt, 1.0};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) blk[i][j] = s2 * (g[i] * g[j]);
  } else {
    const double q = (sigma_a * sigma_a) / kCwnaDtRefS;  // EQ-07-017
    const double d2 = dt * dt;
    const double d3 = d2 * dt;
    const double d4 = d3 * dt;
    const double d5 = d4 * dt;
    blk[0][0] = q * (d5 / 20.0);
    blk[0][1] = q * (d4 / 8.0);
    blk[0][2] = q * (d3 / 6.0);
    blk[1][1] = q * (d3 / 3.0);
    blk[1][2] = q * (d2 / 2.0);
    blk[2][2] = q * dt;
    blk[1][0] = blk[0][1];
    blk[2][0] = blk[0][2];
    blk[2][1] = blk[1][2];
  }
  Mat<9, 9> out{};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      for (int ax = 0; ax < 3; ++ax) out.m[3 * i + ax][3 * j + ax] = blk[i][j];
  return out;
}

Mat<6, 6> f_cv(double dt) noexcept {
  Mat<6, 6> f = linalg::identity<6>();
  for (int i = 0; i < 3; ++i) f.m[i][i + 3] = dt;
  return f;
}

Mat<9, 9> f_ca(double dt) noexcept {
  Mat<9, 9> f = linalg::identity<9>();
  const double h = dt * dt / 2.0;
  for (int i = 0; i < 3; ++i) {
    f.m[i][i + 3] = dt;
    f.m[i][i + 6] = h;
    f.m[i + 3][i + 6] = dt;
  }
  return f;
}

CtStep ct_step(const Vec<7>& x, double dt) noexcept {
  const double ve = x.v[3];
  const double vn = x.v[4];
  const double vu = x.v[5];
  const double w = x.v[6];
  const CtTerms t = ct_terms(w, dt);
  const double xw = w * dt;
  const double cx = std::cos(xw);
  const double sx = std::sin(xw);
  CtStep out{};
  out.x.v[0] = (x.v[0] + t.s * ve) - t.c * vn;
  out.x.v[1] = (x.v[1] + t.c * ve) + t.s * vn;
  out.x.v[2] = x.v[2] + dt * vu;
  out.x.v[3] = cx * ve - sx * vn;
  out.x.v[4] = sx * ve + cx * vn;
  out.x.v[5] = vu;
  out.x.v[6] = w;
  out.f = linalg::identity<7>();
  out.f.m[0][3] = t.s;
  out.f.m[0][4] = -t.c;
  out.f.m[0][6] = t.ds * ve - t.dc * vn;
  out.f.m[1][3] = t.c;
  out.f.m[1][4] = t.s;
  out.f.m[1][6] = t.dc * ve + t.ds * vn;
  out.f.m[2][5] = dt;
  out.f.m[3][3] = cx;
  out.f.m[3][4] = -sx;
  out.f.m[3][6] = -dt * (sx * ve + cx * vn);
  out.f.m[4][3] = sx;
  out.f.m[4][4] = cx;
  out.f.m[4][6] = dt * (cx * ve - sx * vn);
  return out;
}

void mode_transition(ModeId mode, const linalg::VarVec& x, double dt, linalg::VarVec& x_out,
                     linalg::VarMat& f_out) noexcept {
  if (mode == ModeId::CT) {
    const CtStep st = ct_step(linalg::to_vec<7>(x), dt);
    x_out = linalg::to_var(st.x);
    f_out = linalg::to_var(st.f);
  } else if (mode == ModeId::CA) {
    f_out = linalg::to_var(f_ca(dt));
    x_out = linalg::mul(f_out, x);
  } else {
    f_out = linalg::to_var(f_cv(dt));
    x_out = linalg::mul(f_out, x);
  }
}

linalg::VarMat mode_q(ModeId mode, double dt, const ModeNoise& noise, NoiseTime time) noexcept {
  if (mode == ModeId::CT) return linalg::to_var(q_ct(dt, noise.sigma_v, noise.sigma_omega, time));
  if (mode == ModeId::CA) return linalg::to_var(q_ca(dt, noise.sigma_a, time));
  return linalg::to_var(q_cv(dt, noise.sigma_v, time));
}

}  // namespace sim::control
