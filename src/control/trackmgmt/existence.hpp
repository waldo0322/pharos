// SPDX-License-Identifier: MIT
// src/control/trackmgmt/existence.hpp (sim_control, internal). MDL-TRK-EXIST-v1 (CH07 7.8): propagation
// (EQ-07-041), miss update (EQ-07-042), detection updates (EQ-07-043, EQ-07-044) and range (EQ-07-045).
// The lambda derivation (EQ-07-046) and the run-length approximation (EQ-07-047) are for records and explanation
// only (7.8.3); their calculators are in the unit's tests (tests/unit/tracker/exist_calc.hpp).
#pragma once

#include <pharos/types.hpp>

#include "control/tracker/tracker_config.hpp"

namespace sim::control {

struct ExistParams {
  double lambda_per_s = 5.0e-4;
  double tau_del = 0.1;
};

// EQ-07-045: min(max(p, eps), 1 - eps), eps = kExistPClamp.
[[nodiscard]] double exist_clamp(double p) noexcept;

// EQ-07-041 then EQ-07-045: p- = (1 - lambda)^dt p with dt = (t - t_p)/1e6 (std::pow(1.0 - lambda, dt)).
// t < t_p: no propagation, p and t_p unchanged (ADR-0703). Returns the new p; t_p is updated in place.
[[nodiscard]] double exist_propagate(double p, Time& t_p, Time t, const ExistParams& ep) noexcept;

// EQ-07-042: p <- p- (1 - q) / (1 - q p-), q = P_D P_G with P_G = track_mgmt.exist.pg (then EQ-07-045).
[[nodiscard]] double exist_miss(double p_minus, double q) noexcept;

// EQ-07-043: p <- 1 (then EQ-07-045).
[[nodiscard]] double exist_hit_fa_off() noexcept;

// EQ-07-044: p <- (Dbar / (1 - (1 - Dbar) p-)) p- (then EQ-07-045).
[[nodiscard]] double exist_hit_fa_on(double p_minus, double dbar) noexcept;

// EQ-07-044, GNN case: Dbar = (1 - P_D P_G) + P_D N_z / (n_t rho_FA); pg = track_mgmt.exist.pg, n_gauss = N_z
// (N(nu_c; 0, S_c), or N-bar under a mode-conditioned gate form).
[[nodiscard]] double dbar_gnn(double pd, double pg, double n_gauss, double n_t, double rho_fa) noexcept;

}  // namespace sim::control
