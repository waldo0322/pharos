// SPDX-License-Identifier: MIT
// src/core/num/expm.cpp (sim_base). INF-NUM-v1 N3, two-mode closed form (CH03 EQ-03-031).
#include "core/num/expm.hpp"

#include <cmath>

namespace sim::num {

Mat<2, 2> ctmc2(double q12, double q21, double delta_s) noexcept {
  Mat<2, 2> pi{};
  const double qs = q12 + q21;
  if (qs == 0.0) {
    pi.m[0][0] = 1.0;
    pi.m[1][1] = 1.0;
    return pi;
  }
  const double g = -std::expm1(-qs * delta_s);  // avoids the cancellation of 1 - e^{-qS Delta}
  const double a = (q12 / qs) * g;              // division first, then the product
  const double b = (q21 / qs) * g;
  pi.m[0][0] = 1.0 - a;
  pi.m[0][1] = a;
  pi.m[1][0] = b;
  pi.m[1][1] = 1.0 - b;
  return pi;
}

}  // namespace sim::num
