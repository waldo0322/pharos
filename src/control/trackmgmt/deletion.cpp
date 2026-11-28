// SPDX-License-Identifier: MIT
// src/control/trackmgmt/deletion.cpp (sim_control). MDL-TRK-DELETE-v1, CH07 7.10.
#include "control/trackmgmt/deletion.hpp"

#include <cmath>

#include <pharos/geo.hpp>

#include "core/linalg/linalg.hpp"

namespace sim::control {

double clip_broadside(double x_rad) noexcept {
  const double a = std::fabs(x_rad);
  const double lim = geo::deg_to_rad(60.0);
  return a < lim ? a : lim;
}

CovGuard cov_guard(const Mat<3, 3>& s_p, double theta_b_rad, double theta_e_rad, double cg, double gate_len_m) noexcept {
  CovGuard g{};
  g.sigma_r_m = std::sqrt(s_p.m[0][0]);
  g.sigma_b_rad = std::sqrt(s_p.m[1][1]);
  g.sigma_e_rad = std::sqrt(s_p.m[2][2]);
  // D S D with D = diag(1/theta_B, 1/theta_E) on the (B, E) block.
  // SPEC-GAP: EQ-07-058 gives no order for D S D; the products (D S) D of N1 (EQ-03-026) are used.
  Mat<2, 2> d{};
  d.m[0][0] = 1.0 / theta_b_rad;
  d.m[1][1] = 1.0 / theta_e_rad;
  Mat<2, 2> s{};
  s.m[0][0] = s_p.m[1][1];
  s.m[0][1] = s_p.m[1][2];
  s.m[1][0] = s_p.m[2][1];
  s.m[1][1] = s_p.m[2][2];
  const Mat<2, 2> n = linalg::mul(linalg::mul(d, s), d);
  const double s11 = n.m[0][0];
  const double s22 = n.m[1][1];
  const double s12 = n.m[0][1];
  const double diff = s11 - s22;
  const double eig = 0.5 * (s11 + s22 + std::sqrt(diff * diff + 4.0 * s12 * s12));  // 7.10.2 closed form
  g.sigma_ang = std::sqrt(eig);
  g.del = (g.sigma_ang > cg) || (g.sigma_r_m > cg * 1.5 * gate_len_m);
  return g;
}

double score_drop_update(double drop, bool hit, double pd, double pg) noexcept {
  return hit ? 0.0 : drop - std::log(1.0 - pd * pg);
}

bool no_update_due(Time t, Time t_post, double t_nu_s) noexcept { return sim::to_seconds(t - t_post) > t_nu_s; }

}  // namespace sim::control
