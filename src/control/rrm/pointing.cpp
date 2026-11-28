// SPDX-License-Identifier: MIT
// src/control/rrm/pointing.cpp (sim_control). EQ-08-008, 8.3a.1 near-site rule, EQ-08-011.
#include "control/rrm/pointing.hpp"

#include <cmath>

#include <pharos/geo.hpp>

namespace sim::control::rrm {

FovClamp fov_clamp(const geo::GeoConfig& geo, double b_rad, double e_rad) {
  // Each axis is decided by the one field-of-view test of CH04 (EQ-04-036) with the other axis neutral, which is
  // exactly the per-axis comparison of EQ-08-011; the cut values are those of EQ-08-011.
  FovClamp out{b_rad, e_rad, false};
  const double eb = geo.site.tilt_rad;
  if (!geo::fov_angle_inside(geo, b_rad, eb)) {
    out.b_rad = std::copysign(geo.b_max_rad, b_rad);
    out.clamped = true;
  }
  if (!geo::fov_angle_inside(geo, 0.0, e_rad)) {
    out.e_rad = eb + std::copysign(geo.eb_max_rad, e_rad - eb);
    out.clamped = true;
  }
  return out;
}

PointingResult point_at(const geo::GeoConfig& geo, const Vec<6>& x_pred) {
  PointingResult out;
  const Vec<3> p{{x_pred.v[0], x_pred.v[1], x_pred.v[2]}};
  const Vec<3> v{{x_pred.v[3], x_pred.v[4], x_pred.v[5]}};
  // Same expression as the first line of CH04 coverage (8.3a.1).
  const double r = std::sqrt((p.v[0] * p.v[0] + p.v[1] * p.v[1]) + p.v[2] * p.v[2]);
  if (r < kPointingRMinM) {  // near-site fallback: face normal (0, e_b), r_hat = r_min, rdot_hat = 0
    out.near_site = true;
    out.aim = Aim{kPointingRMinM, 0.0, geo.site.tilt_rad, 0.0};
    out.b_pred_rad = 0.0;
    out.e_pred_rad = geo.site.tilt_rad;
    return out;
  }
  // SPEC-GAP: a NaN prediction gives r = NaN, which is not "< r_min"; enu_to_rbe then raises GEO_R_MIN (E-NUM).
  // 8.3a says the pointing accepts every prediction; a NaN prediction is a tracker defect and is left to E-NUM.
  const geo::Rbe rbe = geo::enu_to_rbe(geo.site, p);   // EQ-04-009
  const double rdot = geo::range_rate(p, v);           // EQ-04-033 range component
  out.b_pred_rad = rbe.b_rad;
  out.e_pred_rad = rbe.e_rad;
  const FovClamp c = fov_clamp(geo, rbe.b_rad, rbe.e_rad);
  out.clamped = c.clamped;
  out.aim = Aim{rbe.range_m, c.b_rad, c.e_rad, rdot};  // the gate centre is not clamped (8.3a.2)
  return out;
}

}  // namespace sim::control::rrm
