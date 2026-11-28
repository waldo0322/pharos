// SPDX-License-Identifier: MIT
// src/core/time.hpp (sim_base, internal; CH02 2.1.3). INF-TIME-v1 engine helpers (CH03 3.1).
// Every engine addition and multiplication of Time values goes through time_add and time_mul
// (CH03 3.7.1 rule 13, CH14 14.2.4 rule S1).
#pragma once

#include <cstdint>
#include <limits>

#include <pharos/types.hpp>

namespace sim::core {

// CH03 3.1.1: time_add and time_mul (sim_base) report an overflow by the result kTimeOverflow (-1, outside
// [0, 2^62)); sim_core's time_add_or_abort and time_mul_or_abort (core/errors.hpp) turn it into RunAbort E-RES,
// rule TIME_OVERFLOW, at the engine time.
inline constexpr Time kTimeOverflow = -1;

// a, b in [0, 2^62); returns a + b, or kTimeOverflow when a + b >= 2^62.
// SPEC-GAP: the spec does not say what happens to arguments outside [0, 2^62) (for example
// kNoTime); they also give kTimeOverflow.
[[nodiscard]] constexpr Time time_add(Time a, Time b) noexcept {
  if (a < 0 || b < 0 || a >= kTimeEnd || b >= kTimeEnd) return kTimeOverflow;
  const Time sum = a + b;  // < 2^63, no signed overflow
  return sum < kTimeEnd ? sum : kTimeOverflow;
}

// n, len in [0, 2^31); returns n * len (< 2^62), or kTimeOverflow otherwise.
[[nodiscard]] constexpr Time time_mul(Time n, Time len) noexcept {
  constexpr Time kFactorEnd = Time{1} << 31;
  if (n < 0 || len < 0 || n >= kFactorEnd || len >= kFactorEnd) return kTimeOverflow;
  return n * len;
}

// True when x can be stored as an event time or a Time field (EQ-03-002).
// SPEC-GAP: the name is not in the spec; CH03 3.1.4 only requires the check.
[[nodiscard]] constexpr bool time_in_range(std::int64_t x) noexcept { return x >= 0 && x < kTimeEnd; }

// Integer grid of EQ-03-006. The arguments and the result are plain int64 and may be negative
// (CH03 3.1.4), so they are not declared Time and do not fall under rule S1.
// Domain (CH03 3.1.4): -2^62 < t, t0 < 2^62 and 1 <= h < 2^62, inside which every intermediate value and the
// result stay inside int64. Outside it grid_ceil and grid_floor return kGridInvalid (INT64_MIN), which
// time_in_range rejects, so the caller's mandatory range check before using the result also catches it.
inline constexpr std::int64_t kGridInvalid = std::numeric_limits<std::int64_t>::min();

// Mathematical floor of num / den for den >= 1 (C++ "/" truncates toward zero); kGridInvalid (INT64_MIN) for
// den < 1 (CH03 3.1.2).
[[nodiscard]] constexpr std::int64_t floor_div(std::int64_t num, std::int64_t den) noexcept {
  if (den < 1) return kGridInvalid;
  const std::int64_t q = num / den;
  return (num % den != 0 && num < 0) ? q - 1 : q;
}

// Mathematical ceiling of num / den for den >= 1; kGridInvalid for den < 1.
[[nodiscard]] constexpr std::int64_t ceil_div(std::int64_t num, std::int64_t den) noexcept {
  if (den < 1) return kGridInvalid;
  const std::int64_t q = num / den;
  return (num % den != 0 && num > 0) ? q + 1 : q;
}

// Mathematical a mod h in [0, h) for h >= 1 (C++ "%" keeps the sign of a).
[[nodiscard]] constexpr std::int64_t pos_mod(std::int64_t a, std::int64_t h) noexcept {
  const std::int64_t r = a % h;
  return r < 0 ? r + h : r;
}

[[nodiscard]] constexpr bool grid_args_ok(std::int64_t t, std::int64_t t0, std::int64_t h) noexcept {
  return t > -kTimeEnd && t < kTimeEnd && t0 > -kTimeEnd && t0 < kTimeEnd && h >= 1 && h < kTimeEnd;
}

// ceil_{t0,h}(t) = t0 + h * ceil((t - t0) / h)   (EQ-03-006)
// Computed as t + ((t0 - t) mod h): the same value, with |t0 - t| < 2^63 and |result| < 2^63.
[[nodiscard]] constexpr std::int64_t grid_ceil(std::int64_t t, std::int64_t t0, std::int64_t h) noexcept {
  if (!grid_args_ok(t, t0, h)) return kGridInvalid;
  return t + pos_mod(t0 - t, h);
}

// floor_{t0,h}(t) = t0 + h * floor((t - t0) / h)   (EQ-03-006)
// Computed as t - ((t - t0) mod h), for the same reason.
[[nodiscard]] constexpr std::int64_t grid_floor(std::int64_t t, std::int64_t t0, std::int64_t h) noexcept {
  if (!grid_args_ok(t, t0, h)) return kGridInvalid;
  return t - pos_mod(t - t0, h);
}

}  // namespace sim::core
