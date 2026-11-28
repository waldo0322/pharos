// SPDX-License-Identifier: MIT
// src/control/rrm/pointing.hpp (sim_control, internal). MDL-RRM-POINTING-v1 (CH08 8.3a): beam pointing and gate
// centre from a combined prediction (EQ-08-008), the near-site fallback (8.3a.1) and the field-of-view clamp
// (EQ-08-011). Pure functions; the prediction times of the two variants (EQ-08-008, EQ-08-010) are chosen by the
// resource manager.
#pragma once

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "control/rrm/rrm_types.hpp"
#include "core/constants.hpp"

namespace sim::control::rrm {

// r_min of CH08 8.3a.1: the CH04 internal constant geo.num.r_min_m = 1 m (EQ-04-009), defined once in
// core/constants.hpp (the geo unit's own header is private to src/core/geo).
inline constexpr double kPointingRMinM = sim::constants::R_MIN_M;

struct FovClamp {
  double b_rad;
  double e_rad;
  bool clamped;  // W-POINTFOV
};

// EQ-08-011: per axis, keep a value inside the limit plus eps_a, else copysign the limit. B_max = geo.b_max_rad,
// E-bar_max = geo.eb_max_rad, e_b = geo.site.tilt_rad, eps_a = geo.eps_rad (1e-9 rad, CH04 EQ-04-036).
[[nodiscard]] FovClamp fov_clamp(const geo::GeoConfig& geo, double b_rad, double e_rad);

struct PointingResult {
  Aim aim;                     // commanded pointing (after the clamp)
  double b_pred_rad = 0.0;     // EQ-08-008 bearing before the clamp
  double e_pred_rad = 0.0;
  bool near_site = false;      // W-POINTRMIN: the fallback (0, e_b), r = r_min, rdot = 0 was used
  bool clamped = false;        // W-POINTFOV
};

// EQ-08-008 for the combined prediction x = [p; v] (ENU, m and m/s) with 8.3a.1 and EQ-08-011.
[[nodiscard]] PointingResult point_at(const geo::GeoConfig& geo, const Vec<6>& x_pred);

}  // namespace sim::control::rrm
