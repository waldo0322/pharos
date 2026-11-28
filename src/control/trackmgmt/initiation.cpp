// SPDX-License-Identifier: MIT
// src/control/trackmgmt/initiation.cpp (sim_control). MDL-TRK-INIT-v1, CH07 7.7.2 - 7.7.3.
#include "control/trackmgmt/initiation.hpp"

#include "control/trackmgmt/deletion.hpp"
#include "core/linalg/linalg.hpp"

namespace sim::control {

LsSolution ls_solve(const geo::Site& site, const std::vector<LsFix>& fixes, double v_max_mps,
                    double vel_prior_sigma_frac) {
  LsSolution out{};
  if (fixes.empty()) {
    out.status = num::Status::OutOfDomain;
    return out;
  }
  out.t_ref = fixes.back().t_us;
  Mat<6, 6> lam{};
  Vec<6> rhs{};
  // SPEC-GAP: EQ-07-037 fixes the summation order (i ascending) and the solver (Cholesky) but not the products.
  // Chosen: X_i = C_i^-1 A_i by Cholesky solves of the columns of A_i, Lambda += A_i^T X_i, b += A_i^T (C_i^-1 y_i);
  // the prior is added after the sum. P_LS = Lambda^-1 by Cholesky solves of the unit columns, then sym of EQ-07-026
  // once (7.7.3).
  for (const LsFix& f : fixes) {
    const Converted cv = convert_meas(site, f.m);
    const double tau = sim::to_seconds(f.t_us - out.t_ref);
    Mat<3, 6> a{};
    for (int i = 0; i < 3; ++i) {
      a.m[i][i] = 1.0;
      a.m[i][i + 3] = tau;
    }
    Mat<3, 3> l{};
    out.status = linalg::cholesky(cv.c, l);
    if (out.status != num::Status::Ok) return out;
    Mat<3, 6> x{};
    for (int col = 0; col < 6; ++col) {
      const Vec<3> b{{a.m[0][col], a.m[1][col], a.m[2][col]}};
      const Vec<3> s = linalg::chol_solve(l, b);
      for (int r = 0; r < 3; ++r) x.m[r][col] = s.v[r];
    }
    const Mat<6, 3> at = linalg::transpose(a);
    lam = linalg::add(lam, linalg::mul(at, x));
    rhs = linalg::add(rhs, linalg::mul(at, linalg::chol_solve(l, cv.y)));
  }
  const double sv = vel_prior_sigma_frac * v_max_mps;
  const double prior = 1.0 / (sv * sv);
  for (int i = 3; i < 6; ++i) lam.m[i][i] = lam.m[i][i] + prior;
  Mat<6, 6> l6{};
  out.status = linalg::cholesky(lam, l6);
  if (out.status != num::Status::Ok) return out;
  out.x = linalg::chol_solve(l6, rhs);
  for (int col = 0; col < 6; ++col) {
    Vec<6> e{};
    e.v[col] = 1.0;
    const Vec<6> c = linalg::chol_solve(l6, e);
    for (int r = 0; r < 6; ++r) out.p.m[r][col] = c.v[r];
  }
  for (int i = 0; i < 6; ++i)
    for (int j = i + 1; j < 6; ++j) {
      const double v = 0.5 * (out.p.m[i][j] + out.p.m[j][i]);
      out.p.m[i][j] = v;
      out.p.m[j][i] = v;
    }
  return out;
}

AcqPrediction acquire_predict(const LsSolution& ls, Time t, double a_m, NoiseTime noise) {
  AcqPrediction pr{};
  double dt = 0.0;
  if (t < ls.t_ref) {
    pr.backward = true;
  } else {
    dt = sim::to_seconds(t - ls.t_ref);
  }
  const Mat<6, 6> f = f_cv(dt);
  pr.x = linalg::mul(f, ls.x);
  // EQ-07-038: (F_CV P_LS) F_CV^T + Q_CV, not symmetrised (unlike EQ-07-026).
  pr.p = linalg::add(linalg::mul(linalg::mul(f, ls.p), linalg::transpose(f)), q_cv(dt, a_m, noise));
  return pr;
}

CueSpacing cue_spacing(const TrackerConfig& cfg, const RadarInfo& radar, double b_rad, double e_rad) {
  if (cfg.beam_spacing == BeamSpacing::DECLARED) return {cfg.cue_beam_spacing_rad, cfg.cue_beam_spacing_rad};
  return {radar.beamwidth_rad(0, false, clip_broadside(b_rad)),
          radar.beamwidth_rad(1, false, clip_broadside(e_rad - radar.face_tilt_rad()))};
}

LsFix cue_fix(const TrackerConfig& cfg, const RadarInfo& radar, const core::Cue& cue) {
  const CueSpacing sp = cue_spacing(cfg, radar, cue.bearing_rad, cue.elevation_rad);
  LsFix f{};
  f.t_us = cue.t_us;
  f.m.z = Vec<3>{{cue.range_m, cue.bearing_rad, cue.elevation_rad}};
  f.m.r = cue_cov(radar.range_bin_m(cue.search_waveform), sp.s_b_rad, sp.s_e_rad);
  return f;
}

}  // namespace sim::control
