// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/timing.hpp (sim_world). MDL-RAD-DWELLTIMING-v1 (CH06 6.3, variant SEQUENTIAL): the truth time of
// dwell i is its start t^tr_i = t_s + i t_d (EQ-06-013, dwell_start_us of dwell.hpp); a BLAIR-OR detection of dwell i
// carries that time (EQ-06-014), an NCI detection the mean below.

#include <cstdint>

#include <pharos/types.hpp>

#include "world/radar/dwell.hpp"
#include "world/radar/radar_params.hpp"

namespace sim::world::radar {

// EQ-06-014 for an NCI detection of a k-dwell look: (1/k) sum_i t^tr_i.
[[nodiscard]] Time meas_time_nci_us(Time t_s, int k, std::int64_t t_d_us);

}  // namespace sim::world::radar
