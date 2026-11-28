// SPDX-License-Identifier: MIT
// src/control/trackmgmt/initiation.hpp (sim_control, internal). MDL-TRK-INIT-v1 (CH07 7.7.2, 7.7.3): cue beam spacing
// (EQ-07-004 rule), the least-squares fixes and normal equations (EQ-07-037) and the ACQUIRE prediction (EQ-07-038).
// The IMM initial state (EQ-07-039) is imm_initial_state in control/tracker/imm.hpp.
#pragma once

#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "control/tracker/measurement.hpp"
#include "control/tracker/motion.hpp"
#include "control/tracker/tracker_config.hpp"
#include "core/num/status.hpp"

namespace sim::control {

struct LsFix {
  Time t_us = 0;
  Meas3 m{};
};

struct LsSolution {
  num::Status status = num::Status::Ok;
  Vec<6> x{};       // [p; v] at t_ref
  Mat<6, 6> p{};    // Lambda^-1
  Time t_ref = 0;   // time of the last fix
};

// EQ-07-037 with the velocity prior (f_v v_max)^-2 I3; sums in ascending i; Cholesky solves only.
[[nodiscard]] LsSolution ls_solve(const geo::Site& site, const std::vector<LsFix>& fixes, double v_max_mps,
                                  double vel_prior_sigma_frac);

// EQ-07-038: F_CV(dt) x_LS, F_CV P_LS F_CV^T + Q_CV(dt; sigma_v = a_M), dt = (t - t_ref)/1e6. t < t_ref gives dt = 0
// (7.12.2).
struct AcqPrediction {
  Vec<6> x{};
  Mat<6, 6> p{};
  bool backward = false;
};
[[nodiscard]] AcqPrediction acquire_predict(const LsSolution& ls, Time t, double a_m, NoiseTime noise);

// Beam spacings s_B, s_E of a cue (7.2.3): BEAMWIDTH -> one-way beamwidths at the clipped broadside angles of the cue
// angle; DECLARED -> cue.beam_spacing_rad.
struct CueSpacing {
  double s_b_rad;
  double s_e_rad;
};
[[nodiscard]] CueSpacing cue_spacing(const TrackerConfig& cfg, const RadarInfo& radar, double b_rad, double e_rad);

// The first fix of a CUE-LS track: the cue measurement with R0 of EQ-07-004.
[[nodiscard]] LsFix cue_fix(const TrackerConfig& cfg, const RadarInfo& radar, const core::Cue& cue);

}  // namespace sim::control
