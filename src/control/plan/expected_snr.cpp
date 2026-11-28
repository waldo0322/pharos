// SPDX-License-Identifier: MIT
// src/control/plan/expected_snr.cpp (sim_control). EQ-07-048 and MDL-PLN-SNR-v1 (EQ-07-060).
#include "control/plan/expected_snr.hpp"

#include <cmath>

namespace sim::control {

double snr_scale(const RadarInfo& radar, int waveform, double r_hat_m, double b_hat_rad, double e_hat_rad) {
  // SPEC-GAP: EQ-07-048 gives no operation order. Chosen: the factors left to right as printed, with
  // (R_ref/r)^4 = q2 * q2, q2 = q * q, and c_s^2 = c_s * c_s.
  const double q = kPdestRefRangeM / r_hat_m;
  const double q2 = q * q;
  const double cs = radar.scan_loss_amp_lin(b_hat_rad, e_hat_rad);
  return (((radar.tau_e_s(waveform) / radar.tau_e_s(kPdestRefWaveform)) * (q2 * q2)) *
          (radar.stc_gain_lin(r_hat_m) / radar.stc_gain_lin(kPdestRefRangeM))) *
         std::pow(10.0, radar.scan_gain_db(b_hat_rad, e_hat_rad) / 10.0) * (cs * cs);
}

ExpectedSnr expected_snr_db(double u_hat_db, double g, int k) noexcept {
  const double s1 = u_hat_db + 10.0 * std::log10(g);
  return {s1, s1 + 10.0 * std::log10(static_cast<double>(k))};
}

}  // namespace sim::control
