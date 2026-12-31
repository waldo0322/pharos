// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/dwell.hpp (sim_world). MDL-RAD-DWELL-v1 (CH06 6.3): the dwells of a look in radar time. Integer
// microseconds only; every Time addition and multiplication goes through the sim_core helpers (CH03 3.7.1 rule 13). An
// overflow ends the run (E-RES). t_d is the length of the dwells of the look (EQ-06-092, core/dwell_rule.hpp).

#include <cstdint>

#include <pharos/types.hpp>

namespace sim::world::radar {

// EQ-06-012: t_end = t_s + k t_d.
[[nodiscard]] Time look_end_us(Time t_s, int k, std::int64_t t_d_us);
// The start of dwell i, t_s + i t_d: its key.start_us (6.13.1) and its truth time t^tr_i (EQ-06-013, SEQUENTIAL).
[[nodiscard]] Time dwell_start_us(Time t_s, int i, std::int64_t t_d_us);

}  // namespace sim::world::radar
