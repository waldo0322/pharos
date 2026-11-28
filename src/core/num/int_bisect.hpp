// SPDX-License-Identifier: MIT
// src/core/num/int_bisect.hpp (sim_base, internal). INF-NUM-v1 N7 INT-BISECT (CH03 3.10.8, EQ-03-041):
// smallest integer microsecond T in [T_lo, T_hi] with g(T) true, for a monotone predicate g.
#pragma once

#include <cstdint>

#include <pharos/types.hpp>

#include "core/num/status.hpp"
#include "core/time.hpp"

namespace sim::num {

struct IntBisectResult {
  Status status;  // Ok, or a precondition failure below (t and found are then not valid)
  Time t;         // smallest true point, or T_hi when found is false
  bool found;     // false: no true point in the interval; the caller records W-NUMBOUND
};

// Precondition: 0 <= T_lo <= T_hi < 2^62 (the EQ-03-002 range and "Time values, Tlo <= Thi" of
// 3.10.8). Additions go through time_add (CH03 3.7.1 rule 13); inside the precondition
// mid = lo + floor((hi - lo) / 2) never leaves [lo, hi], so the helper cannot fail.
// SPEC-GAP: 3.10.8 does not name the failure outside the precondition. An end outside [0, 2^62) is
// TimeOverflow (the status of time_add), T_lo > T_hi is OutOfDomain; g is not called in either case.
template <class G>
[[nodiscard]] IntBisectResult int_bisect(G&& g, Time t_lo_in, Time t_hi_in) {
  if (!sim::core::time_in_range(t_lo_in) || !sim::core::time_in_range(t_hi_in))
    return {Status::TimeOverflow, t_hi_in, false};
  if (t_lo_in > t_hi_in) return {Status::OutOfDomain, t_hi_in, false};
  if (g(t_lo_in)) return {Status::Ok, t_lo_in, true};
  if (!g(t_hi_in)) return {Status::Ok, t_hi_in, false};  // no true point in the interval
  Time t_lo = t_lo_in;
  Time t_hi = t_hi_in;
  while (t_hi - t_lo > 1) {
    const Time t_mid = sim::core::time_add(t_lo, (t_hi - t_lo) / 2);  // non-negative integer division
    if (g(t_mid)) {
      t_hi = t_mid;
    } else {
      t_lo = t_mid;
    }
  }
  return {Status::Ok, t_hi, true};
}

}  // namespace sim::num
