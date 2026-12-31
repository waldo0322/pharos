// SPDX-License-Identifier: MIT
// MDL-RAD-SCANLOSS-v1 (CH06 6.4a).
#include "world/radar/scanloss.hpp"

#include <cmath>

namespace sim::world::radar {

double cos_off_normal(double b_hat_rad, double e_hat_rad, double eb_rad) noexcept {
  // EQ-06-028: form the cosine product first to preserve the specified rounding order.
  return std::cos(e_hat_rad) * std::cos(b_hat_rad) * std::cos(eb_rad) + std::sin(e_hat_rad) * std::sin(eb_rad);
}

double scan_factor(ScanLossVariant v, double b_hat_rad, double e_hat_rad, double eb_rad) noexcept {
  if (v == ScanLossVariant::BLAIR) return 1.0;
  return cos_off_normal(b_hat_rad, e_hat_rad, eb_rad);
}

}  // namespace sim::world::radar
