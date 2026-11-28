// SPDX-License-Identifier: MIT
// src/core/num/gammainv.cpp (sim_base). INF-NUM-v1 N4 ETA (CH03 3.10.4).
#include "core/num/gammainv.hpp"

#include <cmath>

#include "core/num/params.hpp"

namespace sim::num {

LnQParts ln_q_parts(std::int64_t k, double x) noexcept {
  double t = 1.0;  // t_0
  double s = 1.0;  // S starts with t_0
  for (std::int64_t i = 1; i < k; ++i) {
    t = t * x / static_cast<double>(i);
    s = s + t;
  }
  return {-x + std::log(s), t, s};
}

double p_lower_unchecked(std::int64_t m, double x) noexcept {
  double tau = std::exp(-x);
  for (std::int64_t i = 1; i <= m; ++i) tau = tau * x / static_cast<double>(i);
  double s = 1.0;
  double w = 1.0;
  std::int64_t l = 0;
  for (;;) {
    l = l + 1;
    w = w * x / static_cast<double>(m + l);
    if (w < kSeriesTailTol * s) break;  // this term is not added
    s = s + w;
  }
  return tau * s;
}

Scalar p_lower(std::int64_t m, double x) noexcept {
  if (m < 1 || !(x >= 0.0 && x <= kExpArgMax)) return {Status::OutOfDomain, 0.0};
  return {Status::Ok, p_lower_unchecked(m, x)};
}

EtaResult q_inverse(std::int64_t k, double y) noexcept {
  if (k < 1 || !(y > 0.0 && y < 1.0) || (k >= 2 && !(y <= kEtaYMaxMulti))) return {Status::OutOfDomain, 0.0, 0};
  const double ln_p = std::log(y);  // computed once
  const double kd = static_cast<double>(k);
  double lo = -ln_p;
  if (ln_q_parts(k, lo).ln_q - ln_p == 0.0) return {Status::Ok, lo, 0};  // exact for k = 1
  double hi = lo + kd;
  std::int64_t steps = 0;
  while (ln_q_parts(k, hi).ln_q - ln_p >= 0.0) {
    if (steps == kEtaMaxBracketSteps) return {Status::NoBracket, 0.0, 0};
    hi = hi + kd;
    steps = steps + 1;
  }
  double x = 0.5 * (lo + hi);
  for (std::int64_t it = 1; it <= kEtaMaxIter; ++it) {
    const LnQParts q = ln_q_parts(k, x);
    const double g = q.ln_q - ln_p;
    if (g == 0.0) return {Status::Ok, x, it};
    if (g > 0.0) {
      lo = x;
    } else {
      hi = x;
    }
    double xn = x - g / (-q.t_last / q.s_sum);
    if (std::fabs(xn - x) <= kEtaRelTol * xn) return {Status::Ok, xn, it};  // before the bracket test
    if (!(lo < xn && xn < hi)) xn = 0.5 * (lo + hi);
    x = xn;
  }
  return {Status::NoConvergence, 0.0, kEtaMaxIter};
}

}  // namespace sim::num
