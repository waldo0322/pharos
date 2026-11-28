// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/look_combine.hpp (sim_world). MDL-RAD-LOOKCOMB-v1 (CH06 6.9): the NCI decision statistic
// (EQ-06-058) and the combined measurement of a detected bin, BLAIR-SIGNAL (EQ-06-059, EQ-06-060) and the experimental
// GAUSS-249 (EQ-06-086). The BLAIR-OR rule (EQ-06-057) is the single-dwell decision of detect.hpp.

#include <span>

#include "world/radar/iq.hpp"
#include "world/radar/monopulse.hpp"
#include "world/radar/pattern.hpp"
#include "world/radar/radar_params.hpp"

namespace sim::world::radar {

struct NciDwell {   // observed samples of one dwell of the bin
  Cplx s;
  Cplx de;
  Cplx db;
  double r = 0.0;  // R_i = 0.5 |s_i|^2
};
struct NciNoiseFree {  // noise-free sums of one dwell of the bin (EQ-06-054 s-bar, d-bar per dwell)
  Cplx s0;
  Cplx de0;
  Cplx db0;
};

// r-bar_a of EQ-06-059, first form: sum_i Re(d_i s_i*) / sum_i |s_i|^2 (sums from 0.0, i ascending).
[[nodiscard]] double nci_mean_ratio_e(std::span<const NciDwell> d) noexcept;
[[nodiscard]] double nci_mean_ratio_b(std::span<const NciDwell> d) noexcept;

// BLAIR-SIGNAL combined measurement: eta-hat and sigma-hat of EQ-06-060 (sigma-hat = varsigma_a(Z, r-bar_a; k) of
// EQ-06-084), angle by EQ-06-049 (rho = 0 for BE-SEPARABLE; EQ-06-053 for UV-EXACT).
[[nodiscard]] MonoMeas measure_nci_signal(const AntennaPattern& pat, const AxisPoint& xp, std::span<const NciDwell> d,
                                          double z, SigmaModel model, const MonoParams& mp);

// BLAIR-CAL combined measurement (ADR-9029): r-bar_a and eta-hat_a of EQ-06-059, EQ-06-060 as
// BLAIR-SIGNAL; angle by cal_axis (monopulse.hpp); sigma-hat = varsigma_a(Z, r-bar_a; k) of EQ-06-084 with k^a_m
// replaced by the local slope kappa_a at x_m; UV-EXACT EQ-06-053.
[[nodiscard]] MonoMeas measure_nci_cal(const AntennaPattern& pat, const AxisPoint& xp, std::span<const NciDwell> d,
                                       double z, SigmaModel model, const MonoParams& mp);

// GAUSS-249 combined measurement (EQ-06-086). xt_mean: the mean truth axis factors of the provenance target over the
// dwells with truth; z_e, z_b: dwell 0 noises w_eI, w_bI.
struct NciCompareInputs {
  AxisPoint xt_mean;
  std::span<const NciNoiseFree> nf;
  double z_e;
  double z_b;
};
[[nodiscard]] MonoMeas measure_nci_compare(const AntennaPattern& pat, const AxisPoint& xp, std::span<const NciDwell> d,
                                           double z, const NciCompareInputs& in, SigmaModel model,
                                           const MonoParams& mp);

}  // namespace sim::world::radar
