// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/energy.hpp (sim_world). MDL-RAD-ENERGY-v1 (CH06 6.12, EQ-06-076): the transmit energy of a dwell.
// The radar time of a dwell is t_d of MDL-RAD-DWELL-v1 (dwell.hpp). waveform.hpp includes this header.

#include "world/radar/radar_params.hpp"

namespace sim::world::radar {

struct Waveform;

// EQ-06-076: dwell energy E_d = P_t tau_e(w) (J), P_t = radar.pt_w.
[[nodiscard]] double dwell_energy_j(const Waveform& wf, double pt_w = kPtW) noexcept;

}  // namespace sim::world::radar
