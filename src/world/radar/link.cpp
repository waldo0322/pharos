// SPDX-License-Identifier: MIT
// MDL-RAD-LINK-v1, MDL-RAD-STC-v1 (CH06 6.2).
#include "world/radar/link.hpp"

#include <cmath>

namespace sim::world::radar {

double omega0(LinkVariant v, const RadarReference& ref) noexcept {
  if (v == LinkVariant::PUBLISHED && ref.link_inputs_default()) return kOmega0Published;
  // EQ-06-006 (the EXACT formula), 6.2 bit rule; G_t = G_r = radar.gain_lin, F_t = F_r = radar.prop_factor_lin.
  const double num = ((((ref.pt_w * ref.gain_lin) * ref.gain_lin) * ref.wavelength_m) * ref.wavelength_m) *
                     ref.prop_factor_lin * ref.prop_factor_lin * ref.prop_factor_lin * ref.prop_factor_lin;
  const double den = ((((kFourPiCubedLin * ref.loss_tot_lin) * kBoltzmannJpk) * ref.t0_k) * ref.noise_figure_lin);
  return num / den;
}

double amplitude_const_k0(LinkVariant v, const RadarReference& ref) noexcept {
  return std::sqrt(2.0 * omega0(v, ref));
}

double stc_gain(double range_m, const RadarReference& ref) noexcept {
  if (range_m >= ref.stc_range_m || ref.stc_exponent <= 0) return 1.0;
  const double q = range_m / ref.stc_range_m;
  double g = q;
  for (std::int64_t e = 1; e < ref.stc_exponent; ++e) g = g * q;  // (R / R_stc)^3 = q*q*q
  return g;
}

double link_snr(double omega0_val, double tau_e_s, double sigma_m2, double range_m,
                const RadarReference& ref) noexcept {
  const double g = stc_gain(range_m, ref);
  return omega0_val * tau_e_s * sigma_m2 * g / (range_m * range_m * range_m * range_m);
}

double amplitude_gamma(double k0, double tau_e_s, double sigma_m2, double range_m, const RadarReference& ref) noexcept {
  const double g = stc_gain(range_m, ref);
  return k0 * std::sqrt(tau_e_s * sigma_m2 * g) / (range_m * range_m);
}

}  // namespace sim::world::radar
