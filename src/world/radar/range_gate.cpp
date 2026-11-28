// SPDX-License-Identifier: MIT
// MDL-RAD-RANGE-v1 (CH06 6.6).
#include "world/radar/range_gate.hpp"

#include <algorithm>
#include <cmath>

namespace sim::world::radar {
namespace {

// 6.6.2 domain: |x| >= 2^31 - 1/2 is E-NUM (rule RAD_RANGE_BIN), so that rd[x] fits the int32_t bin number. The bound
// is exact in binary64.
constexpr double kIntLimit = 2147483647.5;

bool fits(double x) noexcept { return std::fabs(x) < kIntLimit; }  // false for NaN as well

}  // namespace

std::int32_t rd(double x) noexcept { return static_cast<std::int32_t>(std::llround(x)); }

GateBinsResult gate_bins(RangeVariant v, double r_hat_m, double h_g_m, double dr_m) noexcept {
  if (v == RangeVariant::ABS_GRID) {
    const double lo = std::ceil((r_hat_m - h_g_m) / dr_m);
    const double hi = std::floor((r_hat_m + h_g_m) / dr_m);
    if (!fits(lo) || !fits(hi)) return {false, {0, -1}};
    return {true, {static_cast<std::int32_t>(lo), static_cast<std::int32_t>(hi)}};
  }
  const double q = h_g_m / dr_m;
  if (!fits(q)) return {false, {0, -1}};
  const std::int32_t jj = rd(q);  // J = rd[h_g / dr]
  return {true, {-jj, jj}};
}

BinAssign assign_bin(RangeVariant v, double range_m, double r_hat_m, double h_g_m, double dr_m,
                     const GateBins& bins) noexcept {
  if (v == RangeVariant::ABS_GRID) {
    const double q = range_m / dr_m;
    if (!fits(q)) return {false, false, 0};
    const std::int32_t j = rd(q);  // EQ-06-037
    return {true, bins.contains(j), j};
  }
  const double rt = range_m - r_hat_m;  // EQ-06-034
  if (!(std::fabs(rt) <= h_g_m)) return {true, false, 0};
  const double q = rt / dr_m;
  if (!fits(q)) return {false, false, 0};
  return {true, true, rd(q)};  // EQ-06-035
}

double bin_range_m(RangeVariant v, std::int32_t j, double r_hat_m, double dr_m) noexcept {
  if (v == RangeVariant::ABS_GRID) return static_cast<double>(j) * dr_m;
  return r_hat_m + static_cast<double>(j) * dr_m;
}

double sigma_rn_m(double x, double dr_m, double k_r) noexcept {
  const double sqrt12 = std::sqrt(12.0);
  if (!(x > 0.0)) return dr_m / sqrt12;
  const double a = k_r / std::sqrt(2.0 * x);  // the two terms are computed separately and then compared (6.6.2)
  const double b = 1.0 / sqrt12;
  return dr_m * std::min(a, b);
}

double sigma_r_m(double x, double dr_m, double k_r, double f_f) noexcept {
  const double a = sigma_rn_m(x, dr_m, k_r);
  const double b = f_f * dr_m;
  return std::sqrt(a * a + b * b);
}

}  // namespace sim::world::radar
