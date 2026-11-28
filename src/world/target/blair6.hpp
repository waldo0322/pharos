// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/blair6.hpp (sim_world). MDL-TGT-BLAIR6-v1 (CH05 5.3): the Blair T1-T6 reconstruction as
// AIRCRAFT-SEGMENTS targets. RECON-FIG is the 5.3.5 table; RECON-TEXT (experimental) applies the rules of 5.3.6 to it.
// The model data are the 5.3.5 tables compiled into blair6.cpp (5.3.9, CH10 10.3.2): times in us, plateau
// LOADFACTOR or VALUE; there is no separate data file.

#include <cstdint>
#include <span>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "world/target/aircraft_seg.hpp"
#include "world/target/findings.hpp"

namespace sim::world::target {

enum class BlairVariant : std::uint8_t { RECON_FIG = 0, RECON_TEXT = 1 };

struct BlairTurn {        // one row of the 5.3.5 turn table (relative times)
  Time t_on_us;
  Time t_off_us;
  int dir;                // +1 RIGHT, -1 LEFT
  double n_g;
  double plateau_mps2;    // 0: LOADFACTOR plateau g0 sqrt(n^2 - 1) with peak n g0; > 0: VALUE plateau, no peak
};

struct BlairPitch {       // PITCH-TRI (t0, tp, t1) or PITCH-TRAP (t0, t1, t2, t3)
  bool trap;
  Time t_us[4];
  bool level;
  double dgamma_deg;      // when level is false
};

struct BlairPreset {      // one target of the 5.3.5 tables
  const char* name;       // "T1" .. "T6"
  double x0_m, y0_m, alt_m, speed_mps, course_deg, rcs_mean_m2;
  Time life_us;
  std::span<const BlairTurn> turns;
  std::span<const Breakpoint> a_t;
  std::span<const BlairPitch> pitch;
};

// Preset T<n>, n = 1..6. Outside that range the scenario check is E-CFG (5.3.9); this function aborts (internal).
const BlairPreset& blair_preset(int n);

// Transition parameters of the reconstruction: the TIME defaults of 5.2.9 (5.3.4).
// SPEC-GAP: 5.3.4 says the reconstruction uses "the TIME default values" (1.9 s, 1.5 s, 3.5 s). Whether a run that
// changes target_model.aircraft.rise_us / overshoot_us / fall_us also changes the Blair turns is not
// stated. The turn times of 5.3.5 were fitted with these values, so they are used whatever the run declares.
AircraftModelParams blair_transition_params(const AircraftModelParams& run_params);

struct BlairTarget {
  AircraftMotion motion;  // resolved channels (relative times), FLAT site ENU declaration
  std::vector<Macro> macros;  // the macro list before expansion (for records and tests)
  double rcs_mean_m2;
  Time life_us;
};

// RECON-FIG or RECON-TEXT target n (1..6). RECON-TEXT needs the RECON-FIG truth; it is computed with the run's site
// and earth variant (the resolver computes it the same way, 5.3.6 rule 1). The AIRSEG variant of run_params sets the
// RECON-TEXT plateaus (EQ-05-016).
BlairTarget make_blair_target(int n, BlairVariant variant, const AircraftModelParams& run_params, const geo::Site& site,
                              geo::EarthVariant earth, Findings& findings, TargetId tid = kNoTarget);

// RECON-FIG speed integral of 5.3.6 rule 1: integral of v over [t_s, t_e] with v(0) = v_0 and dv/dt = a_t
// (EQ-05-015), exact for the piecewise-linear channel (pieces are quadratics). Times relative, result in m.
double speed_integral(double v0_mps, const Channel& a_t, Time t_s_us, Time t_e_us);

}  // namespace sim::world::target
