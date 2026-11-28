// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/link.hpp (sim_world). MDL-RAD-LINK-v1 and MDL-RAD-STC-v1 (CH06 6.2): link constant Omega_0
// (EQ-06-006), I/Q amplitude constant K_0 (EQ-06-008), STC gain (EQ-06-002), mean link SNR (EQ-06-007) and the
// amplitude Gamma of an RCS sample (EQ-06-009). Operation order: CH06 6.1.3 (left to right, R^4 = R*R*R*R).
// Domain: R >= 1 m (the sensor's coverage test removes r < 1 m first), sigma >= 0.

#include "world/radar/radar_params.hpp"

namespace sim::world::radar {

// Omega_0 (m^2 s^-1) of the run (6.2). PUBLISHED: the binary64 literal while the seven link input keys are at their
// registry defaults, EQ-06-006 of the declared values otherwise; EXACT: EQ-06-006 always. EQ-06-006 by the 6.2 bit
// rule: num = ((((Pt*Gt)*Gr)*lam)*lam)*Ft*Ft*Fr*Fr, den = ((((fp3*Ltot)*k0)*T0)*Fn), one division.
[[nodiscard]] double omega0(LinkVariant v, const RadarReference& ref = RadarReference{}) noexcept;
// K_0 = sqrt(2 Omega_0) (EQ-06-008), always from the run's Omega_0.
[[nodiscard]] double amplitude_const_k0(LinkVariant v, const RadarReference& ref = RadarReference{}) noexcept;
// G_stc(R) (EQ-06-002): 1 for R >= R_stc, else (R / R_stc)^e as e left-to-right products (e = radar.stc.exponent;
// e = 0 gives 1; check_radar_config limits e to 0 - 8).
[[nodiscard]] double stc_gain(double range_m, const RadarReference& ref) noexcept;
// R-bar = Omega_0 tau_e sigma-bar G_stc(R) / R^4 (EQ-06-007).
[[nodiscard]] double link_snr(double omega0_val, double tau_e_s, double sigma_m2, double range_m,
                              const RadarReference& ref) noexcept;
// Gamma = K_0 sqrt(tau_e sigma G_stc(R)) / R^2 (EQ-06-009). 0.5 Gamma^2 is the link SNR of the sample sigma.
[[nodiscard]] double amplitude_gamma(double k0, double tau_e_s, double sigma_m2, double range_m,
                                     const RadarReference& ref) noexcept;

}  // namespace sim::world::radar
