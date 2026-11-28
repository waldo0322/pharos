// SPDX-License-Identifier: MIT
// src/control/plan/expected_snr.hpp (sim_control, internal). The SNR scaling factor of EQ-07-048 (shared by the
// P_D estimator) and MDL-PLN-SNR-v1 (CH07 7.13.3, EQ-07-060).
// SPEC-GAP: CH02 2.10.8 lists src/control/ as tracker/ trackmgmt/ rrm/ plugin_host/ only, while CH07 names
// src/control/plan/expected_snr.cpp and plan_pd.cpp. The CH07 paths are used.
#pragma once

#include "control/tracker/tracker_config.hpp"

namespace sim::control {

// EQ-07-048: g = tau_e(w)/tau_e(w_ref) * (R_ref/r)^4 * G_stc(r)/G_stc(R_ref) * 10^(G_sc(b,e)/10) * c_s(b,e)^2, at the
// reference conditions R_ref = kPdestRefRangeM, w_ref = kPdestRefWaveform (7.9.7).
[[nodiscard]] double snr_scale(const RadarInfo& radar, int waveform, double r_hat_m, double b_hat_rad, double e_hat_rad);

// The clamp of R-bar to [kPdestSnrClampLo, kPdestSnrClampHi] (EQ-07-048, EQ-07-061 domain).
[[nodiscard]] constexpr double clamp_snr(double x) noexcept {
  return x < kPdestSnrClampLo ? kPdestSnrClampLo : (x > kPdestSnrClampHi ? kPdestSnrClampHi : x);
}

// EQ-07-060: SNR_1 = u_hat + 10 log10 g, SNR_k = SNR_1 + 10 log10 k (dB).
struct ExpectedSnr {
  double snr1_db;
  double snrk_db;
};
[[nodiscard]] ExpectedSnr expected_snr_db(double u_hat_db, double g, int k) noexcept;

}  // namespace sim::control
