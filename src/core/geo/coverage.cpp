// SPDX-License-Identifier: MIT
// src/core/geo/coverage.cpp (sim_base). MDL-GEO-FOV-v1: angular field of view, range window, coverage and
// the second-echo condition (CH04 4.5, EQ-04-036 - EQ-04-039, pseudocode 4.5.3), and the run-start
// GeoConfig (4.4.6). This file is the only definition of the coverage decision (REQ-GEO-016).
#include <cmath>
#include <utility>

#include <pharos/geo.hpp>

#include "core/constants.hpp"
#include "core/geo/detail.hpp"
#include "core/geo/geo_internal.hpp"

namespace sim::geo {

// 4.4.6: k_eff = 1 / (1 + rg_m dndh) for EFFECTIVE-EARTH, else 1; both FOV limits deg_to_rad(60);
// eps = 1e-9 rad. Key ranges and variant pairs are checked by the configuration validation first.
GeoConfig make_geo_config(const Site& site, EarthVariant earth, LosVariant los, double dndh_perm, double td_s) {
  GeoConfig c{};
  c.site = site;
  c.earth = earth;
  c.los = los;
  c.k_eff = (los == LosVariant::EffectiveEarth) ? 1.0 / (1.0 + site.rg_m * dndh_perm) : 1.0;
  c.b_max_rad = deg_to_rad(detail::kFovMaxDeg);
  c.eb_max_rad = deg_to_rad(detail::kFovMaxDeg);
  c.eps_rad = detail::kFovEpsRad;
  c.td_s = td_s;
  return c;
}

// EQ-04-036: |B| <= (bmax + eps) and |E - eb| <= (ebmax + eps).
bool fov_angle_inside(const GeoConfig& cfg, double b_rad, double e_rad) {
  return std::fabs(b_rad) <= (cfg.b_max_rad + cfg.eps_rad) &&
         std::fabs(e_rad - cfg.site.tilt_rad) <= (cfg.eb_max_rad + cfg.eps_rad);
}

// EQ-04-037: rmin = (c tau) 0.5, rmax = (c (td - tau)) 0.5.
std::pair<double, double> range_window_m(const GeoConfig& cfg, double tau_e_s) {
  return {(constants::c_mps * tau_e_s) * 0.5, (constants::c_mps * (cfg.td_s - tau_e_s)) * 0.5};
}

namespace {

// The r of EQ-04-009 (s2 + z z), so that the r < 1 m test and enu_to_rbe see the same bits (4.5.3).
double slant_range(const Vec<3>& p) noexcept {
  return std::sqrt((p.v[0] * p.v[0] + p.v[1] * p.v[1]) + p.v[2] * p.v[2]);
}

}  // namespace

// 4.5.3. The boolean does not depend on the check order; the reason is the first failure in the order
// angle -> range -> earth, except that r < 1 m gives (false, RangeWindow) before EQ-04-009.
Coverage coverage(const GeoConfig& cfg, const Vec<3>& p_enu_m, double tau_e_s, double margin_m) {
  if (slant_range(p_enu_m) < detail::kRMinM) return Coverage{false, CoverageReason::RangeWindow};
  const Rbe rbe = enu_to_rbe(cfg.site, p_enu_m);  // EQ-04-009
  if (!fov_angle_inside(cfg, rbe.b_rad, rbe.e_rad)) return Coverage{false, CoverageReason::FovAngle};
  const auto [rmin, rmax] = range_window_m(cfg, tau_e_s);
  if (rbe.range_m < rmin + margin_m || rbe.range_m > rmax - margin_m)
    return Coverage{false, CoverageReason::RangeWindow};
  if (!los_visible(cfg, p_enu_m)) return Coverage{false, CoverageReason::EarthBlock};
  return Coverage{true, CoverageReason::None};
}

const char* coverage_reason_token(CoverageReason r) noexcept {
  switch (r) {
    case CoverageReason::None: return "NONE";
    case CoverageReason::FovAngle: return "FOV_ANGLE";
    case CoverageReason::RangeWindow: return "RANGE_WINDOW";
    case CoverageReason::EarthBlock: return "EARTH_BLOCK";
  }
  return "";
}

}  // namespace sim::geo
