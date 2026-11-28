// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/doppler.hpp (sim_world). MDL-RAD-DOPPLER-v1 (CH06 6.6b, EQ-06-041): the Doppler matching factor c_d
// of the target term (EQ-06-029).

#include "world/radar/radar_params.hpp"

namespace sim::world::radar {

// sinc(x) = sin(pi x) / (pi x), sinc(0) = 1.
[[nodiscard]] double sinc(double x) noexcept;
// c_d (EQ-06-041): 1 (MATCHED) or |sinc(2 (v_r - v_hat) / lambda * tau_e)| (RESIDUAL), lambda = radar.wavelength_m.
[[nodiscard]] double doppler_factor(DopplerVariant v, double vr_mps, double vr_hat_mps, double tau_e_s,
                                    double wavelength_m) noexcept;

}  // namespace sim::world::radar
