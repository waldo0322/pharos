// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/dwell_rule.hpp (sim_base, internal). MDL-RAD-DWELL-v1, CH06 EQ-06-092: the length t_d,J of the dwells of
// one look. One pure function with its parameters, used by the scenario checks, the load estimate, the resource
// manager and the plug-in interface.
#pragma once

#include <cmath>

#include <pharos/types.hpp>

#include "core/constants.hpp"

namespace sim::core {

// BLAIR has one length for all dwells: longest_us = shortest_us. The defaults describe one dwell of 1 ms.
struct DwellRule {
  Time shortest_us = 1000;    // radar.dwell_time_us
  Time longest_us = 1000;     // radar.dwell_max_us (BY-RANGE), radar.dwell_time_us (BLAIR)
  Time step_us = 500;         // radar.dwell_step_us, >= 1
  double margin_m = 5000.0;   // radar.dwell_margin_m
  double tau_e_s = 93.6e-6;   // tau_e of radar.waveform.id

  // One possible length: no range is needed.
  [[nodiscard]] constexpr bool one_length() const noexcept { return longest_us <= shortest_us; }
};

// EQ-06-092: the shortest length shortest_us + n step_us (n = 0, 1, ...), at most longest_us, whose receive window
// holds the whole echo from range_m + margin_m. A range that is not finite, or one beyond the longest window, gives
// the longest length. The comparisons come before the conversion of n, so that n fits a Time.
[[nodiscard]] inline Time dwell_length_us(const DwellRule& rule, double range_m) noexcept {
  if (rule.one_length()) return rule.shortest_us;
  const double need_s = (2.0 * (range_m + rule.margin_m)) / constants::c_mps + rule.tau_e_s;
  const double need_us = need_s * 1.0e6;
  if (!std::isfinite(need_us) || need_us >= static_cast<double>(rule.longest_us)) return rule.longest_us;
  if (need_us <= static_cast<double>(rule.shortest_us)) return rule.shortest_us;
  const double n =
      std::ceil((need_us - static_cast<double>(rule.shortest_us)) / static_cast<double>(rule.step_us));
  const Time t = rule.shortest_us + static_cast<Time>(n) * rule.step_us;
  return t < rule.longest_us ? t : rule.longest_us;
}

}  // namespace sim::core
