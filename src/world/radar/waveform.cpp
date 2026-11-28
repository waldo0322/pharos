// SPDX-License-Identifier: MIT
// MDL-RAD-WAVEFORM-v1 (CH06 6.3).
#include "world/radar/waveform.hpp"

#include <array>
#include <cmath>
#include <cstddef>

namespace sim::world::radar {
namespace {

// Blair tab. 2.2: tau_e (s), N_s, Delta r (m). Delta r is the published value (6.3, PRM-603).
constexpr std::array<Waveform, 8> kTable{{
    {1, 1.35e-6, 9, 22.5},
    {2, 2.25e-6, 15, 22.5},
    {3, 4.05e-6, 27, 22.5},
    {4, 5.85e-6, 39, 22.5},
    {5, 11.70e-6, 78, 22.5},
    {6, 23.40e-6, 156, 22.5},
    {7, 46.8e-6, 78, 90.0},
    {8, 93.6e-6, 156, 90.0},
}};

}  // namespace

bool valid_waveform(int w) noexcept { return w >= 1 && w <= 8; }

const Waveform& waveform(int w) noexcept { return kTable[static_cast<std::size_t>(w - 1)]; }

double sub_pulse_s(const Waveform& wf) noexcept { return wf.tau_e_s / static_cast<double>(wf.n_sub); }

double noise_bandwidth_hz(const Waveform& wf) noexcept { return 1.0 / sub_pulse_s(wf); }

double sigma_range_uniform_m(const Waveform& wf) noexcept { return wf.dr_m / std::sqrt(12.0); }

}  // namespace sim::world::radar
