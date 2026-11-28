// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/arc.hpp (sim_world). MDL-SCN-ARC-v1:STANDARD (CH10 10.3.4): Algorithm 10.3 EXPAND_ARC, the
// constant-slant-range arc template expanded to an AIRCRAFT-SEGMENTS initial state and a_h breakpoints
// (EQ-10-008 - EQ-10-012), with the template conditions (SCN_TEMPLATE) that need no truth.

#include <cstdint>
#include <string>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "world/target/aircraft_seg.hpp"

namespace sim::world::scenario {

struct ArcTurn {              // one element of target.arc.turns (10.3.4)
  Time t_on_us = 0;
  bool has_n_g = false;
  double n_g = 0.0;
  bool has_a_pl = false;
  double a_pl_mps2 = 0.0;
  double angle_deg = 360.0;
  bool away = false;          // side = AWAY (TOWARD otherwise)
};

struct ArcSpec {              // target.arc.* (10.3.4)
  double slant_range_m = 0.0; // R_a
  double alt_m = 0.0;         // h_a
  double speed_mps = 0.0;     // v_a
  double center_bearing_deg = 0.0;  // B_c
  bool ccw = false;           // direction = CCW (CW otherwise)
  std::vector<ArcTurn> turns;
};

struct ArcExpansion {
  bool ok = false;            // false: a template condition failed (errors lists them)
  std::vector<std::string> errors;  // SCN_TEMPLATE texts
  double psi_rad = 0.0;       // psi_a (CURVED-SPHERE)
  double s_a_m = 0.0;         // s_a (EQ-10-008)
  double a_arc_mps2 = 0.0;    // a_arc (EQ-10-009)
  double lambda_rad = 0.0;    // Lambda_a (EQ-10-011)
  double a0_rad = 0.0;        // A_0 (EQ-10-011)
  std::vector<Time> t_off_us; // t_off,j (EQ-10-010), relative
  std::vector<double> a_pl_mps2;  // a_pl,j
  double x0_m = 0.0;
  double y0_m = 0.0;
  double course_deg = 0.0;    // EQ-10-012, folded to [0, 360)
  target::Channel a_h;        // relative breakpoints, same-time duplicates dropped
};

// Algorithm 10.3. life_us is L (target.life_us, else T_end - t_spawn). alpha_f_deg = site.face_azimuth_deg.
ArcExpansion expand_arc(const ArcSpec& arc, const geo::Site& site, geo::EarthVariant earth, double alpha_f_deg,
                        const target::AircraftModelParams& prm, Time life_us);

// fold_0_360 of 10.4.1 / Algorithm 10.3: one subtraction or one addition of 360; a result that rounds to 360.0 is 0.0.
double fold_0_360(double x_deg);

}  // namespace sim::world::scenario
