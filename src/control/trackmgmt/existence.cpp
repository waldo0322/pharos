// SPDX-License-Identifier: MIT
// src/control/trackmgmt/existence.cpp (sim_control). MDL-TRK-EXIST-v1, CH07 7.8.
#include "control/trackmgmt/existence.hpp"

#include <cmath>

namespace sim::control {

double exist_clamp(double p) noexcept {
  const double lo = p > kExistPClamp ? p : kExistPClamp;
  const double hi = 1.0 - kExistPClamp;
  return lo < hi ? lo : hi;
}

double exist_propagate(double p, Time& t_p, Time t, const ExistParams& ep) noexcept {
  if (t < t_p) return p;
  const double dt = sim::to_seconds(t - t_p);
  t_p = t;
  return exist_clamp(std::pow(1.0 - ep.lambda_per_s, dt) * p);
}

double exist_miss(double p_minus, double q) noexcept {
  return exist_clamp((p_minus * (1.0 - q)) / (1.0 - q * p_minus));
}

double exist_hit_fa_off() noexcept { return exist_clamp(1.0); }

double exist_hit_fa_on(double p_minus, double dbar) noexcept {
  return exist_clamp((dbar / (1.0 - (1.0 - dbar) * p_minus)) * p_minus);
}

double dbar_gnn(double pd, double pg, double n_gauss, double n_t, double rho_fa) noexcept {
  // SPEC-GAP: EQ-07-044 gives no order; (1 - pd pg) + (pd N) / (n_t rho) is used.
  return (1.0 - pd * pg) + (pd * n_gauss) / (n_t * rho_fa);
}

}  // namespace sim::control
