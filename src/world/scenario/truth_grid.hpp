// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/truth_grid.hpp (sim_world). The per-target truth on the absolute check grid
// G_i = {Delta_g m : t_spawn <= Delta_g m < t_stop} of CH10 10.2.3, shared by the S3 checks after spawn: minimum
// separation (EQ-10-017), SCN_NEVER_COVERED, the cue time (CH05 EQ-05-060, W-NOCUE) and the load estimate
// (EQ-10-019). One pass over the target's truth keeps the BE coordinates (EQ-04-009) and the coverage flag
// C(p; tau_e(w_kappa), 0) (EQ-04-038) of every grid time, and the first cue time.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <pharos/types.hpp>

#include "core/constants.hpp"
#include "world/ids.hpp"
#include "world/scenario/env.hpp"

namespace sim::world::scenario {

// The domain of EQ-04-009: R_MIN_M = 1 m, the CH04 4.4.5 internal constant geo.num.r_min_m, defined once in
// core/constants.hpp. Closer to the site a position has no BE coordinates and is outside the coverage (CH04 4.5.3).
inline constexpr double kRbeMinRangeM = sim::constants::R_MIN_M;

struct TargetGrid {
  TargetId id = 0;
  std::int64_t grid_us = kCheckGridUs;  // Delta_g
  Time t_spawn_us = 0;
  Time t_stop_us = 0;            // EQ-05-059
  std::int64_t m0 = 0;           // index of the first grid time: Delta_g m0 >= t_spawn
  std::vector<double> r_m;       // slant range R (EQ-04-009); the distance itself below 1 m
  std::vector<double> b_rad;     // bearing B (0 below 1 m)
  std::vector<double> e_rad;     // elevation E (0 below 1 m)
  std::vector<std::uint8_t> cov; // C(p; tau_e(w_kappa), 0) of EQ-04-038
  bool covered = false;          // some grid time is inside the coverage
  Time t_cue_us = -1;            // EQ-05-060 for the cue range given at build time, -1 when none

  std::size_t size() const noexcept { return cov.size(); }
  std::int64_t time_at(std::size_t i) const noexcept { return grid_us * (m0 + static_cast<std::int64_t>(i)); }
};

using PositionFn = std::function<Vec<3>(Time)>;  // site ENU truth position at an absolute time

// The grid of one target from its truth. r_cue_m: the cue range R_cue when the cue time is wanted.
TargetGrid build_target_grid(const ScenarioEnv& env, TargetId id, Time t_spawn_us, Time t_stop_us, const PositionFn& pos,
                             std::optional<double> r_cue_m);

// The grid times of [t0, t1] (absolute) that belong to G_i, as index range [first, last) into the grid.
struct IndexRange {
  std::size_t first = 0;
  std::size_t last = 0;
};
IndexRange grid_indices(const TargetGrid& g, std::int64_t t0_us, std::int64_t t1_us);

}  // namespace sim::world::scenario
