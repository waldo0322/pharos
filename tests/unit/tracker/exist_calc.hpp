// SPDX-License-Identifier: MIT
// Calculators of CH07 7.8.3 (EQ-07-046, EQ-07-047, the exact run length to deletion) and the cancellation-free
// 1 - p of EQ-07-044 that the 7.14.1 tables print. The spec uses them for records and explanation only, so they live
// with the tests (TV-TRK-009, -011, -021, -023, -028), not in the product library.
#pragma once

#include <cmath>
#include <cstdint>

#include <pharos/types.hpp>

#include "control/trackmgmt/existence.hpp"

namespace tt {

// 1 - p of EQ-07-044 in the form (1 - p-) / (1 - (1 - Dbar) p-).
inline double exist_one_minus_fa_on(double p_minus, double dbar) noexcept {
  return (1.0 - p_minus) / (1.0 - (1.0 - dbar) * p_minus);
}

// EQ-07-046: lambda = alpha_life (1 - tau) / (D_ref tau) and the bound lambda D tau / (1 - tau).
inline double lambda_from_life(double alpha_life, double d_ref_s, double tau_del) noexcept {
  return (alpha_life * (1.0 - tau_del)) / (d_ref_s * tau_del);
}
inline double false_deletion_bound(double lambda, double d_s, double tau_del) noexcept {
  return ((lambda * d_s) * tau_del) / (1.0 - tau_del);
}

// Exact consecutive misses to deletion from p = 1 - eps (EQ-07-041, EQ-07-042, EQ-07-045 in turn; 7.8.3). Own looks
// every dt_s from a detection; dt_s is turned into whole microseconds.
inline std::int64_t misses_to_delete(double q, double dt_s, const sim::control::ExistParams& ep) noexcept {
  const sim::Time step = static_cast<sim::Time>(std::llround(dt_s * 1e6));
  double p = sim::control::exist_hit_fa_off();
  sim::Time t_p = 0;
  for (std::int64_t k = 1; k <= 100000; ++k) {
    p = sim::control::exist_propagate(p, t_p, t_p + step, ep);
    p = sim::control::exist_miss(p, q);
    if (p < ep.tau_del) return k;
  }
  return -1;
}

// EQ-07-047.
inline std::int64_t misses_to_delete_approx(double q, double dt_s, const sim::control::ExistParams& ep) noexcept {
  const double num = std::log(1.0 + q * (1.0 - ep.tau_del) / (ep.tau_del * ep.lambda_per_s * dt_s));
  return static_cast<std::int64_t>(std::ceil(num / -std::log(1.0 - q)));
}

}  // namespace tt
