// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/minsep.hpp (sim_world). MDL-SCN-MINSEP-v1 (CH10 10.5): the minimum-separation predicate
// EQ-10-017 on the absolute grid G_ij, the first and last violation of a target pair, and the generator's query
// "first conflicting accepted target" (smallest TargetId, Algorithm 10.2) by a range-sorted sweep per grid time
// (10.4.3 [INFO]).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "world/radar/pattern.hpp"
#include "world/scenario/truth_grid.hpp"

namespace sim::world::scenario {

struct MinsepParams {
  const radar::BeamwidthTable* table = nullptr;  // theta_1w (ONE-WAY) or theta_2w (TWO-WAY) of the run's pattern
  double tilt_rad = 0.0;                         // e_b
  double range_sep_m = 180.0;                    // n_r Delta r
};

MinsepParams minsep_params(const ScenarioEnv& env);

// The violation condition of EQ-10-017 at one grid time, both targets in coverage there (the caller checks C_i, C_j):
// |wrap(B_i - B_j)| < theta_b, |E_i - E_j| < theta_e and |R_i - R_j| < n_r Delta r.
bool too_close(const MinsepParams& p, double r_i, double b_i, double e_i, double r_j, double b_j, double e_j);

struct PairViolation {
  std::int64_t first_us = -1;  // first grid time of G_ij with a violation, -1 when MS(i, j) holds
  std::int64_t last_us = -1;
};

// EQ-10-017 over G_ij = {Delta_g m : max(t_spawn) <= Delta_g m < min(t_stop)} (both grids use the same Delta_g).
PairViolation pair_violation(const MinsepParams& p, const TargetGrid& a, const TargetGrid& b);

struct Conflict {
  TargetId id = 0;        // the accepted target with the smallest TargetId that violates EQ-10-017 with the candidate
  std::int64_t t_us = 0;  // its first violation time
};

// The accepted targets of Algorithm 10.2, indexed per absolute grid time by slant range.
class MinsepIndex {
 public:
  MinsepIndex(MinsepParams p, std::int64_t grid_us, Time t_end_us);
  // Adds an accepted target. The grid must outlive the index.
  void add(const TargetGrid& g);
  // "first k in A with not MINSEP_OK(x, k)" (A in ascending TargetId): the smallest conflicting TargetId and its
  // first violation time, or nothing when the candidate keeps the minimum separation to every accepted target.
  std::optional<Conflict> first_conflict(const TargetGrid& x) const;

 private:
  struct Entry {
    double r;
    std::uint32_t target;  // index into grids_
  };
  MinsepParams p_;
  std::int64_t grid_us_;
  std::vector<std::vector<Entry>> slots_;  // per grid index m, entries sorted by r (then insertion order)
  std::vector<const TargetGrid*> grids_;
};

}  // namespace sim::world::scenario
