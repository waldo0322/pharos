// SPDX-License-Identifier: MIT
// MDL-RAD-ENERGY-v1 (CH06 6.12, EQ-06-076).
#include "world/radar/energy.hpp"

#include "world/radar/waveform.hpp"

namespace sim::world::radar {

double dwell_energy_j(const Waveform& wf, double pt_w) noexcept { return pt_w * wf.tau_e_s; }

}  // namespace sim::world::radar
