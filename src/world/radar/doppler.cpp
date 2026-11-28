// SPDX-License-Identifier: MIT
// MDL-RAD-DOPPLER-v1 (CH06 6.6b).
#include "world/radar/doppler.hpp"

#include <cmath>

#include "core/constants.hpp"

namespace sim::world::radar {

double sinc(double x) noexcept {
  if (x == 0.0) return 1.0;
  const double px = constants::PI * x;
  return std::sin(px) / px;
}

double doppler_factor(DopplerVariant v, double vr_mps, double vr_hat_mps, double tau_e_s,
                      double wavelength_m) noexcept {
  if (v == DopplerVariant::MATCHED) return 1.0;
  const double dfd = 2.0 * (vr_mps - vr_hat_mps) / wavelength_m;  // EQ-06-041
  return std::fabs(sinc(dfd * tau_e_s));
}

}  // namespace sim::world::radar
