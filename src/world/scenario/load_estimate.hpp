// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/load_estimate.hpp (sim_world). The scenario load estimate of CH10 10.5.4: band choice by true
// range (EQ-10-018, CH09 EQ-09-004), the nominal utilisation series U_scn(t) on {Delta_g m < T_end} (EQ-10-019) with
// the summation order of 10.5.4, and the seven summary values of manifest scenario.load (max, mean, t_max, q10, q50,
// q90, n_cov). The same series feeds the GUI preview u_scn (CH13 Algorithm 13.7).

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include <pharos/types.hpp>

#include "core/dwell_rule.hpp"
#include "world/scenario/env.hpp"
#include "world/scenario/truth_grid.hpp"

namespace sim::world::scenario {

// rho_s of CH08 EQ-08-025 with the 10.5.4 operation order: (n_s * C_s) / T_f (SCHEDULED, C_s = t_min + t_sw),
// B_s / P_s (RESERVED), 0.0 (NONE).
double search_occupancy(const ScenarioEnv& env);

struct LoadTarget {
  const TargetGrid* grid = nullptr;         // truth on G_i (TargetId = grid->id)
  const EdfClassTable* table = nullptr;     // alg.edf.<class of the target>
};

struct LoadSummary {
  double max = 0.0;                         // max_t U_scn(t)
  double mean = 0.0;                        // grid-ordered sum / point count
  std::int64_t t_max_us = 0;                // first grid time of the maximum
  double q10 = 0.0, q50 = 0.0, q90 = 0.0;   // CH11 EQ-11-041 nearest rank
  std::array<std::optional<std::int64_t>, 3> n_cov;  // |V(t)| at 60 s, 120 s, min(180 s, t_last); null for t >= T_end
};

struct LoadSeries {
  std::vector<double> u;                    // U_scn at Delta_g m, m = 0, 1, ..., Delta_g m < T_end
  std::vector<std::int64_t> n_visible;      // |V(t)|
};

// EQ-10-019 series: a look costs k t_d(R) + t_sw with the dwell length of the true range (EQ-06-092). targets need not
// be sorted; they are summed in ascending TargetId.
LoadSeries load_series(double rho_s, const core::DwellRule& dwell, Time t_sw_us, std::int64_t grid_us, Time t_end_us,
                       std::vector<LoadTarget> targets);

LoadSummary load_summary(const LoadSeries& s, std::int64_t grid_us, Time t_end_us);

// The condition of W-HIGHLOAD (10.5.2 SCN_HIGHLOAD, REQ-SCN-018): max_t U_scn(t) >= 1.
bool high_load(double u_max) noexcept;

// EQ-09-004: j(R) = max{j : e_j <= R} (band 0 when R is below every edge).
std::size_t band_of(const EdfClassTable& t, double range_m);

}  // namespace sim::world::scenario
