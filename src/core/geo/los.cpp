// SPDX-License-Identifier: MIT
// src/core/geo/los.cpp (sim_base). MDL-GEO-LOS-v1: horizon angle and line of sight (CH04 4.3,
// EQ-04-029, EQ-04-030, pseudocode 4.3.3). k_e (EQ-04-028) is made once by make_geo_config.
#include <cmath>

#include <pharos/geo.hpp>

#include "core/geo/errors.hpp"

namespace sim::geo {

// EQ-04-029: psi_h(h; rho) = atan2(sqrt(h (2 rho + h)), rho), h >= 0.
double horizon_angle_rad(double h_m, double radius_m) {
  if (!(h_m >= 0.0)) throw DomainError(kRuleHorizonH);
  return std::atan2(std::sqrt(h_m * (2.0 * radius_m + h_m)), radius_m);
}

// 4.3.3. The earth variant is not read: the allowed (earth, LOS) pairs are checked by the configuration
// validation (REQ-GEO-010) before make_geo_config.
bool los_visible(const GeoConfig& cfg, const Vec<3>& p_enu_m) {
  if (cfg.los == LosVariant::None) return true;
  const SphereCoords sc = enu_to_sphere(cfg.site, p_enu_m);  // EQ-04-023
  if (sc.h_g_m < 0.0) return false;
  const double kappa = (cfg.los == LosVariant::Spherical) ? 1.0 : cfg.k_eff;
  const double radius = kappa * cfg.site.rg_m;
  const double lim = horizon_angle_rad(cfg.site.lla.h_m, radius) + horizon_angle_rad(sc.h_g_m, radius);
  return (sc.psi_rad / kappa) <= lim;
}

}  // namespace sim::geo
