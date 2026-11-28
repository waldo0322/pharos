// SPDX-License-Identifier: MIT
// MDL-RAD-DETECT-v1 (CH06 6.7) and the P_fa rule of 6.9.3.
#include "world/radar/detect.hpp"

#include <cmath>

#include "core/num/status.hpp"

namespace sim::world::radar {

num::EtaResult threshold_nci(int k, double pfa) noexcept { return num::q_inverse(k, pfa); }

num::Scalar threshold_dwell(double pfa) noexcept {
  if (!(pfa > 0.0 && pfa < 1.0)) return {num::Status::OutOfDomain, 0.0};
  return {num::Status::Ok, -std::log(pfa)};  // P_fa,d = P_fa (EQ-06-061)
}

double q_closed(int k, double x) noexcept {
  // 6.7 FA_SAMPLE: p0 = exp(-eta_t) * S, S = t_0 + ... + t_{k_t-1} (ascending), t_0 = 1, t_m = t_{m-1} * (eta_t / m);
  // not the ln-form Q of CH03 3.10.4 that num::q_inverse inverts.
  double s = 0.0;
  double t = 1.0;
  for (int m = 0; m < k; ++m) {
    if (m > 0) t = t * (x / static_cast<double>(m));
    s = s + t;
  }
  return std::exp(-x) * s;
}

}  // namespace sim::world::radar
