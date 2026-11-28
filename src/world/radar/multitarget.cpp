// SPDX-License-Identifier: MIT
// MDL-RAD-MULTITGT-v1 (CH06 6.6a).
#include "world/radar/multitarget.hpp"

#include <pharos/geo.hpp>

#include "world/radar/waveform.hpp"

namespace sim::world::radar {

geo::Coverage sensor_target_coverage(const geo::GeoConfig& cfg, const Vec<3>& p_enu_m, int waveform_id) {
  return geo::coverage(cfg, p_enu_m, waveform(waveform_id).tau_e_s, 0.0);  // EQ-04-038, margin 0
}

BinSums bin_sums(std::span<const Contribution> c) noexcept {
  BinSums out{};
  for (const Contribution& x : c) {  // empty sum = 0
    out.s = out.s + x.ass;
    out.de = out.de + x.asde;
    out.db = out.db + x.asdb;
  }
  return out;
}

TargetId provenance_dwell(std::span<const Contribution> c) noexcept {
  TargetId best = c[0].n;
  double best_mag = c[0].mag;
  for (std::size_t i = 1; i < c.size(); ++i) {
    if (c[i].mag > best_mag || (c[i].mag == best_mag && c[i].n < best)) {
      best = c[i].n;
      best_mag = c[i].mag;
    }
  }
  return best;
}

double contrib_power(double rbar, double sigma, double cs, double cd) noexcept {
  // EQ-06-077 computation order (6.6a): p = rbar * S * S * S * S * cs * cs * cd * cd, left to right.
  return rbar * sigma * sigma * sigma * sigma * cs * cs * cd * cd;
}

}  // namespace sim::world::radar
