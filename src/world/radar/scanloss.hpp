// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/scanloss.hpp (sim_world). MDL-RAD-SCANLOSS-v1 (CH06 6.4a, EQ-06-028): the amplitude factor c_s of
// the target term (EQ-06-029).

#include "world/radar/radar_params.hpp"

namespace sim::world::radar {

// cos(theta_0) = cos e cos b cos e_b + sin e sin e_b (EQ-06-028, written order).
[[nodiscard]] double cos_off_normal(double b_hat_rad, double e_hat_rad, double eb_rad) noexcept;
// c_s: 1 (BLAIR) or cos(theta_0) (PROJECTED).
[[nodiscard]] double scan_factor(ScanLossVariant v, double b_hat_rad, double e_hat_rad, double eb_rad) noexcept;

}  // namespace sim::world::radar
