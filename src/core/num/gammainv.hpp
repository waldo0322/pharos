// SPDX-License-Identifier: MIT
// src/core/num/gammainv.hpp (sim_base, internal). INF-NUM-v1 N4 ETA (CH03 3.10.4, EQ-03-033,
// EQ-03-034): regularized incomplete gamma functions for integer order and the detection threshold
// eta_k = Q^-1(k, Pfa). The file name is the one CH06 MDL-RAD-DETECT-v1 gives ("src/core/num/gammainv.cpp").
#pragma once

#include <cstdint>

#include "core/num/status.hpp"

namespace sim::num {

// Q(k, x) = e^-x sum_{i<k} x^i / i!  as ln Q = -x + ln S, S = sum_{i<k} t_i, t_0 = 1,
// t_i = t_{i-1} x / i (i ascending). t_last is t_{k-1}, used by the Newton step of EQ-03-034.
struct LnQParts {
  double ln_q;
  double t_last;
  double s_sum;
};
// Integer k >= 1 (not checked here; q_inverse checks it).
[[nodiscard]] LnQParts ln_q_parts(std::int64_t k, double x) noexcept;

// P(m, x) = 1 - Q(m, x) by the series pseudocode of 3.10.4 (no subtraction).
// Domain: integer m >= 1, 0 <= x <= 700; outside it the status is OutOfDomain.
[[nodiscard]] Scalar p_lower(std::int64_t m, double x) noexcept;

// The same series without the domain check, for the N5 loops that check the domain once.
[[nodiscard]] double p_lower_unchecked(std::int64_t m, double x) noexcept;

struct EtaResult {
  Status status;
  double eta;
  std::int64_t iterations;  // Newton/bisection iterations (0 when g(-ln y) = 0, exact for k = 1)
};

// Q^-1(k, y) by the eta(k, y) pseudocode of EQ-03-034 (bracketed Newton on ln Q; the convergence
// test comes before the bracket test). y = Pfa gives eta_k. Domain (CH03 3.10.4): integer k >= 1,
// 0 < y < 1 for k = 1 and 0 < y <= 1e-2 for k >= 2 (OutOfDomain otherwise). NoBracket after 1000
// bracket steps, NoConvergence after num.eta.max_iter.
// Why k >= 2 stops at 1e-2: for y close to 1 the root is small, -x + log(S) loses its digits by
// cancellation and the relative convergence test is never met (first failures near y = 0.99996 for
// k = 2, 0.9977 for k = 6). Every y <= 1e-2 converges within 10 iterations for k = 1 to 6. k = 1 is
// exact for every y.
inline constexpr double kEtaYMaxMulti = 1e-2;  // upper end of the y domain for k >= 2 (CH03 3.10.4)
[[nodiscard]] EtaResult q_inverse(std::int64_t k, double y) noexcept;

}  // namespace sim::num
