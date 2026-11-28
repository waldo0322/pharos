// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/waveform.hpp (sim_world). MDL-RAD-WAVEFORM-v1 (CH06 6.3, Blair tab. 2.2): the eight waveforms and
// their derived columns (EQ-06-010, EQ-06-011). The dwell energy of MDL-RAD-ENERGY-v1 (EQ-06-076) is in energy.hpp,
// included here.

#include <cstdint>

#include "world/radar/energy.hpp"

namespace sim::world::radar {

struct Waveform {
  int id;          // w = 1..8
  double tau_e_s;  // radar.waveform.tau_e_s
  int n_sub;       // radar.waveform.n_sub (N_s)
  double dr_m;     // radar.waveform.dr_m (Delta r, published value)
};

// Rows of tab. 2.2. valid_waveform(w) must hold before waveform(w) is called.
[[nodiscard]] bool valid_waveform(int w) noexcept;
[[nodiscard]] const Waveform& waveform(int w) noexcept;

// EQ-06-010, EQ-06-011 (derived columns, [D]).
[[nodiscard]] double sub_pulse_s(const Waveform& wf) noexcept;        // tau_s = tau_e / N_s
[[nodiscard]] double noise_bandwidth_hz(const Waveform& wf) noexcept; // B_rx = 1 / tau_s
[[nodiscard]] double sigma_range_uniform_m(const Waveform& wf) noexcept;  // sigma_R = Delta r / sqrt(12)

}  // namespace sim::world::radar
