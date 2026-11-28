// SPDX-License-Identifier: MIT
// src/control/tracker/measurement.cpp (sim_control). MDL-TRK-MEAS-v1, CH07 7.2.
#include "control/tracker/measurement.hpp"

#include <pharos/geo.hpp>

#include "core/linalg/linalg.hpp"

namespace sim::control {

Mat<3, 3> meas_cov(double sigma_r_m, double sigma_b_rad, double sigma_e_rad, double rho_be) noexcept {
  Mat<3, 3> r{};
  r.m[0][0] = sigma_r_m * sigma_r_m;
  r.m[1][1] = sigma_b_rad * sigma_b_rad;
  r.m[2][2] = sigma_e_rad * sigma_e_rad;
  const double c = (rho_be * sigma_b_rad) * sigma_e_rad;
  r.m[1][2] = c;
  r.m[2][1] = c;
  return r;
}

Meas3 detection_meas(const core::Detection& det) noexcept {
  Meas3 m{};
  m.z = Vec<3>{{det.range_m, det.b_rad, det.e_rad}};
  m.r = meas_cov(det.sigma_r_m, det.sigma_b_rad, det.sigma_e_rad, det.rho_be);
  return m;
}

Mat<3, 3> cue_cov(double dr_s_m, double s_b_rad, double s_e_rad) noexcept {
  // SPEC-GAP: EQ-07-004 gives no operation order; (x * x) / 12 is used for each diagonal element.
  Mat<3, 3> r{};
  r.m[0][0] = (dr_s_m * dr_s_m) / 12.0;
  r.m[1][1] = (s_b_rad * s_b_rad) / 12.0;
  r.m[2][2] = (s_e_rad * s_e_rad) / 12.0;
  return r;
}

Vec<3> h_rbe(const geo::Site& site, const Vec<3>& p_enu_m) {
  const geo::Rbe z = geo::enu_to_rbe(site, p_enu_m);
  return Vec<3>{{z.range_m, z.b_rad, z.e_rad}};
}

Mat<3, 3> h_jac(const Vec<3>& p_enu_m) { return geo::jac_rbe_wrt_enu(p_enu_m); }

Vec<3> innovation3(const Vec<3>& z, const Vec<3>& zhat) noexcept {
  return Vec<3>{{z.v[0] - zhat.v[0], geo::wrap_pi(z.v[1] - zhat.v[1]), z.v[2] - zhat.v[2]}};
}

UpdateTerms update_terms(const MeasEntry& entry, const Vec<3>& zhat, const Mat<3, 3>& hp, int n_state) noexcept {
  const int d = meas_dim(entry.comps);
  int idx[3] = {0, 1, 2};
  if (entry.comps == MeasComps::BE) {
    idx[0] = 1;
    idx[1] = 2;
  }
  UpdateTerms u{linalg::VarVec::zeros(d), linalg::VarMat::zeros(d, n_state), linalg::VarMat::zeros(d, d)};
  const Vec<3> nu = innovation3(entry.m.z, zhat);
  for (int a = 0; a < d; ++a) {
    const int ca = idx[a];
    u.nu.v[a] = nu.v[ca];
    for (int j = 0; j < 3; ++j) u.h.m[a][j] = hp.m[ca][j];
    for (int b = 0; b < d; ++b) u.r.m[a][b] = entry.m.r.m[ca][idx[b]];
  }
  return u;
}

Converted convert_meas(const geo::Site& site, const Meas3& m) noexcept {
  const geo::Rbe rbe{m.z.v[0], m.z.v[1], m.z.v[2]};
  Converted c{};
  c.y = geo::rbe_to_enu(site, rbe);
  const Mat<3, 3> j = geo::jac_enu_wrt_rbe(site, rbe);
  // SPEC-GAP: EQ-07-005 does not fix the order of J R J^T; (J R) J^T is used, as the Joseph form's (A P) A^T.
  c.c = linalg::mul(linalg::mul(j, m.r), linalg::transpose(j));
  return c;
}

}  // namespace sim::control
