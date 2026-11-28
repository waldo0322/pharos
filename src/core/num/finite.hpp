// SPDX-License-Identifier: MIT
// src/core/num/finite.hpp (sim_base, internal). check_finite of CH02 2.4b.4: index of the first
// element that is NaN or +-Inf, or -1 when all are finite. sim_core's require_finite turns a
// non-negative index into E-NUM (rule NONFINITE).
// SPEC-GAP: CH02 2.4b.4 puts check_finite in sim_base but no file in 2.1.3 or 2.10.8 owns it. It is placed here
// next to the other E-NUM sources.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace sim::num {

[[nodiscard]] inline std::int64_t check_finite(std::span<const double> values) noexcept {
  for (std::size_t i = 0; i < values.size(); ++i)
    if (!std::isfinite(values[i])) return static_cast<std::int64_t>(i);
  return -1;
}

}  // namespace sim::num
