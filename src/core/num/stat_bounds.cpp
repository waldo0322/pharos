// SPDX-License-Identifier: MIT
// src/core/num/stat_bounds.cpp (sim_base). INF-NUM-v1 N13 (CH11 EQ-11-042) and N14 (CH11 EQ-11-047).
#include "core/num/stat_bounds.hpp"

#include <cmath>

#include "core/constants.hpp"

namespace sim::num {

double binom_cdf(std::int64_t x, std::int64_t n, double p) noexcept {
  const double ln_p = std::log(p);
  const double ln_q = std::log1p(-p);  // ln(1 - p)
  const double nd = static_cast<double>(n);
  // Pass 1: l* = max_j l_j. Pass 2 recomputes the same l_j and sums e^{l_j - l*} in ascending j.
  double l = nd * ln_q;
  double l_max = l;
  for (std::int64_t j = 0; j < x; ++j) {
    l = l + std::log(static_cast<double>(n - j)) - std::log(static_cast<double>(j + 1)) + ln_p - ln_q;
    if (l > l_max) l_max = l;
  }
  l = nd * ln_q;
  double s = std::exp(l - l_max);
  for (std::int64_t j = 0; j < x; ++j) {
    l = l + std::log(static_cast<double>(n - j)) - std::log(static_cast<double>(j + 1)) + ln_p - ln_q;
    s = s + std::exp(l - l_max);
  }
  const double v = std::exp(l_max) * s;
  return v < 1.0 ? v : 1.0;
}

Scalar cp_upper(std::int64_t x, std::int64_t n, double a) noexcept {
  if (n < 0 || x < 0 || x > n || !(a > 0.0 && a < 1.0)) return {Status::OutOfDomain, 0.0};
  if (x == n) return {Status::Ok, 1.0};
  double lo = 0.0;
  double hi = 1.0;
  for (std::int64_t it = 0; it < kCpBisectIter; ++it) {
    const double m = (lo + hi) * 0.5;
    if (binom_cdf(x, n, m) > a) {
      lo = m;
    } else {
      hi = m;
    }
  }
  return {Status::Ok, hi};
}

Scalar cp_lower(std::int64_t x, std::int64_t n, double a) noexcept {
  if (n < 0 || x < 0 || x > n || !(a > 0.0 && a < 1.0)) return {Status::OutOfDomain, 0.0};
  if (x == 0) return {Status::Ok, 0.0};
  double lo = 0.0;
  double hi = 1.0;
  for (std::int64_t it = 0; it < kCpBisectIter; ++it) {
    const double m = (lo + hi) * 0.5;
    if (1.0 - binom_cdf(x - 1, n, m) > a) {
      hi = m;
    } else {
      lo = m;
    }
  }
  return {Status::Ok, lo};
}

double t_cdf(double x, std::int64_t df) noexcept {
  const double ax = std::fabs(x);
  const double th = std::atan(ax / std::sqrt(static_cast<double>(df)));
  const double c = std::cos(th);
  const double c2 = c * c;
  const double sn = std::sin(th);
  // Powers by pw = pw * (c * c); the odd form multiplies as (2 / pi) * [...] (EQ-11-047).
  double a = 0.0;
  if (df % 2 == 1) {
    double s = 0.0;
    double beta = 1.0;
    double pw = c;  // cos^{2k+1}, k = 0
    for (std::int64_t k = 0; 2 * k <= df - 3; ++k) {
      s = s + beta * pw;
      const double kk = static_cast<double>(k + 1);
      beta = beta * (2.0 * kk) / (2.0 * kk + 1.0);
      pw = pw * c2;
    }
    a = (2.0 / sim::constants::PI) * (th + sn * s);
  } else {
    double s = 0.0;
    double beta = 1.0;
    double pw = 1.0;  // cos^{2k}, k = 0
    for (std::int64_t k = 0; 2 * k <= df - 2; ++k) {
      s = s + beta * pw;
      const double kk = static_cast<double>(k + 1);
      beta = beta * (2.0 * kk - 1.0) / (2.0 * kk);
      pw = pw * c2;
    }
    a = sn * s;
  }
  if (a > 1.0) a = 1.0;  // F_t in [0, 1] (EQ-11-047)
  const double sgn = (x > 0.0) ? 1.0 : ((x < 0.0) ? -1.0 : 0.0);
  return 0.5 + 0.5 * sgn * a;
}

Scalar t_quantile(double q, std::int64_t df) noexcept {
  if (df < 1 || !(q > 0.5 && q < 1.0)) return {Status::OutOfDomain, 0.0};
  // Midpoint (lo + hi) * 0.5; F_t(m) >= q moves hi, else lo; hi is returned (EQ-11-047).
  double lo = 0.0;
  double hi = 1e6;
  for (std::int64_t it = 0; it < kTBisectIter; ++it) {
    const double m = (lo + hi) * 0.5;
    if (t_cdf(m, df) >= q) {
      hi = m;
    } else {
      lo = m;
    }
  }
  return {Status::Ok, hi};
}

}  // namespace sim::num
