// SPDX-License-Identifier: MIT
// src/core/num/bw_table.hpp (sim_base, internal). Beamwidth table reader of CH06 6.4.5 (ADR-0008), the one
// function that the sensor, RadarView::beamwidth_rad and the evaluator call. CH06 places it in
// src/core/num/ because it is a stateless pure function. Building the 601-point table needs the
// antenna pattern (CH06 EQ-06-027) and belongs to the radar code.
// SPEC-GAP: CH06 gives the code but no header name or namespace; sim::num and this file are the
// tree's choice.
#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace sim::num {

inline constexpr double kBwTableStep = 0x1.c987103b761f5p-10;  // H = deg_to_rad(0.1) (CH04 EQ-04-012)
inline constexpr double kBwTableX60 = 0x1.0c152382d7365p+0;    // deg_to_rad(60.0)  (CH04 EQ-04-012)

// T: 601 table values (rad) at nodes x_i = i * H, i = 0..600 (one-way or two-way, EQ-06-027).
[[nodiscard]] inline double bw_table_read(const std::array<double, 601>& t, double x) noexcept {
  const double a = std::fabs(x);
  if (a >= kBwTableX60) return t[600];
  const double q = a / kBwTableStep;
  int i = static_cast<int>(q);  // truncation toward zero, q >= 0
  if (i > 599) i = 599;
  const double f = q - i;
  return t[static_cast<std::size_t>(i)] +
         f * (t[static_cast<std::size_t>(i) + 1] - t[static_cast<std::size_t>(i)]);
}

}  // namespace sim::num
