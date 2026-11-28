// SPDX-License-Identifier: MIT
// src/core/num/stat_bounds.hpp (sim_base, internal). INF-NUM-v1 N13 BINOM-BOUND and N14 T-QUANT, which
// CH03 3.10 takes unchanged from CH11: Clopper-Pearson one-sided limits by binomial-tail bisection
// (EQ-11-042) and Student t quantiles by the closed-form CDF and bisection (EQ-11-047).
#pragma once

#include <cstdint>

#include "core/num/status.hpp"

namespace sim::num {

// Internal constants of MDL-EVL-STAT-v1 (CH11 11.10 table; not configuration keys).
inline constexpr std::int64_t kCpBisectIter = 64;   // evaluation.stat.cp_bisect_iter
inline constexpr std::int64_t kTBisectIter = 200;   // evaluation.stat.t_bisect_iter

// Pr[Bin(n, p) <= x] in the log domain of EQ-11-042: l_0 = n ln(1 - p),
// l_{j+1} = l_j + ln(n - j) - ln(j + 1) + ln p - ln(1 - p), result min(1, e^{l*} sum_j e^{l_j - l*}).
// Domain: 0 <= x <= n, 0 < p < 1.
[[nodiscard]] double binom_cdf(std::int64_t x, std::int64_t n, double p) noexcept;

// U_a(x, n): one-sided upper limit at level 1 - a (1 for x = n). Domain 0 <= x <= n, n >= 0, 0 < a < 1.
// The empty cell n = 0 is in the domain: U_a(0, 0) = 1 and L_a(0, 0) = 0 (CH11 EQ-11-042, W-EMPTYCELL).
[[nodiscard]] Scalar cp_upper(std::int64_t x, std::int64_t n, double a) noexcept;
// L_a(x, n): one-sided lower limit at level 1 - a (0 for x = 0). Same domain.
[[nodiscard]] Scalar cp_lower(std::int64_t x, std::int64_t n, double a) noexcept;

// Student t CDF F_t(x; df) for integer df >= 1 by the closed form of EQ-11-047; A above 1 is set to 1.
[[nodiscard]] double t_cdf(double x, std::int64_t df) noexcept;
// t_{q, df}: smallest x in [0, 1e6] with F_t(x; df) >= q, 200 bisection steps. Domain 0.5 < q < 1.
[[nodiscard]] Scalar t_quantile(double q, std::int64_t df) noexcept;

}  // namespace sim::num
