// SPDX-License-Identifier: MIT
// src/core/geo/earth.cpp (sim_base). MDL-GEO-EARTH-v1: Gauss curvature sphere, sphere coordinates and
// the local basis of a point on the sphere (CH04 4.2, EQ-04-022 - EQ-04-025). R_G itself (EQ-04-021) is
// made by make_site (frames.cpp).
#include <cmath>

#include <pharos/geo.hpp>

#include "core/geo/detail.hpp"
#include "core/geo/errors.hpp"
#include "core/geo/geo_internal.hpp"

namespace sim::geo {

// EQ-04-023 in the order of 4.2.3: zc = z + (RG + hs), s2 = x x + y y, |q| = sqrt(s2 + zc zc),
// hG = |q| - RG, psi = atan2(sqrt(s2), zc), u_hat = q / |q|.
// SPEC-GAP: CH04 gives no domain for EQ-04-023. At the sphere centre (|q| = 0, about 6.4e6 m below the
// site) u_hat is NaN; no rule is raised there and the finiteness checks of CH02 2.4b.4 catch it later.
SphereCoords enu_to_sphere(const Site& site, const Vec<3>& p_enu_m) {
  const double x = p_enu_m.v[0];
  const double y = p_enu_m.v[1];
  const double zc = p_enu_m.v[2] + (site.rg_m + site.lla.h_m);
  const double s2 = x * x + y * y;
  const double norm_q = std::sqrt(s2 + zc * zc);
  SphereCoords sc{};
  sc.h_g_m = norm_q - site.rg_m;
  sc.psi_rad = std::atan2(std::sqrt(s2), zc);
  sc.u_hat = Vec<3>{{x / norm_q, y / norm_q, zc / norm_q}};
  return sc;
}

// EQ-04-022: c_G^ECEF[i] = P0[i] - RG * n_s[i], P0 = lla_to_ecef(lat, lon, 0), n_s = third row of R_EN.
Vec<3> sphere_center_ecef(const Site& site) {
  const Vec<3> p0 = lla_to_ecef(Lla{site.lla.lat_rad, site.lla.lon_rad, 0.0});
  Vec<3> c{};
  for (int i = 0; i < 3; ++i) c.v[i] = p0.v[i] - site.rg_m * site.r_en.m[2][i];
  return c;
}

// EQ-04-024 in the order of 4.2.3: psi = s / RG, rr = RG + h, rs = rr sin psi, x = rs sin az, y = rs cos az,
// z = rr cos psi - (RG + hs).
Vec<3> sphere_to_enu(const Site& site, double s_m, double az_rad, double h_m) {
  const double psi = s_m / site.rg_m;
  const double rr = site.rg_m + h_m;
  const double rs = rr * std::sin(psi);
  return Vec<3>{{rs * std::sin(az_rad), rs * std::cos(az_rad), rr * std::cos(psi) - (site.rg_m + site.lla.h_m)}};
}

// EQ-04-025: k = R_EN (0, 0, 1) = (0, cos phi_s, sin phi_s) (the third column of R_EN, same bits),
// e = (k x u) / |k x u|, n = u x e. Rows of the result: e, n, u (u as given).
Mat<3, 3> local_basis(const Site& site, const Vec<3>& u_hat) {
  const Vec<3> k{{site.r_en.m[0][2], site.r_en.m[1][2], site.r_en.m[2][2]}};
  const Vec<3> c = detail::cross(k, u_hat);
  const double cn = detail::norm(c);
  if (!(cn >= detail::kBasisPoleMin)) throw DomainError(kRuleBasisPole);
  const Vec<3> e{{c.v[0] / cn, c.v[1] / cn, c.v[2] / cn}};
  const Vec<3> n = detail::cross(u_hat, e);
  return Mat<3, 3>{{{e.v[0], e.v[1], e.v[2]}, {n.v[0], n.v[1], n.v[2]}, {u_hat.v[0], u_hat.v[1], u_hat.v[2]}}};
}

}  // namespace sim::geo
