// SPDX-License-Identifier: MIT
// src/core/num/params.hpp (sim_base, internal). The internal constants of INF-NUM-v1 (CH03 3.10, internal
// constant table, ADR-0053). They are not configuration keys; each carries the name of its table row.
#pragma once

#include <cstdint>

#include "core/constants.hpp"

namespace sim::num {

inline constexpr double kEtaRelTol = 1e-14;            // num.eta.rel_tol
inline constexpr std::int64_t kEtaMaxIter = 100;       // num.eta.max_iter
inline constexpr std::int64_t kEtaMaxBracketSteps = 1000;  // EQ-03-034 pseudocode ("at most 1000 steps")
inline constexpr double kSeriesTailTol = 1e-17;        // num.series.tail_tol
inline constexpr std::int64_t kSeriesMaxTerms = 100000;  // num.series.max_terms
inline constexpr std::int64_t kFminMaxIter = 500;      // num.fmin.max_iter (evaluations of f)
inline constexpr std::int64_t kBisectMaxIter = 200;    // num.bisect.max_iter
inline constexpr double kTheta13 = sim::constants::THETA13;  // num.expm.theta13 (experimental N3 path)

// Domain bound x <= 700 of P(m, x) and the SW0 cut of 3.10.5.
inline constexpr double kExpArgMax = 700.0;

}  // namespace sim::num
