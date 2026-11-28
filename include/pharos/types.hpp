// SPDX-License-Identifier: MIT
// include/pharos/types.hpp (sim_api, public, header-only).
// Basic types and identifiers of CH02 2.4a, with the INF-TIME-v1 public helpers of CH03 3.1.1.
#pragma once

#include <cmath>
#include <compare>
#include <cstdint>

namespace sim {

using Time = std::int64_t;          // microseconds since run start, [0, 2^62)
using TrackId = std::uint32_t;      // 1, 2, ... in creation order; 0 = none
using JobId = std::uint64_t;        // 1, 2, ... in creation order
using DetectionId = std::uint64_t;  // 1, 2, ... in creation order

struct ClassId {  // scenario class name, ASCII, <= 32 chars
  char name[33];  // NUL-terminated, bytes after the NUL are zero
  friend constexpr auto operator<=>(const ClassId&, const ClassId&) = default;
};

struct DwellKey {
  Time start_us;
  std::uint8_t idx;  // dwell start and index in the look (0-based)
  friend constexpr auto operator<=>(const DwellKey&, const DwellKey&) = default;
};

template <int N>
struct Vec {  // fixed size, value semantics
  static_assert(N >= 1 && N <= 10);
  double v[N];
};

template <int R, int C>
struct Mat {  // fixed size, row-major
  static_assert(R >= 1 && R <= 10 && C >= 1 && C <= 10);
  double m[R][C];
};

// INF-TIME-v1 (CH03 3.1.1).
inline constexpr Time kTimeEnd = Time{1} << 62;            // EQ-03-002, exclusive upper bound
inline constexpr Time kPhysTimeMax = (Time{1} << 51) - 1;  // EQ-03-007

// EQ-03-003: one binary64 division. Never t_us * 1e-6.
inline double to_seconds(Time t_us) { return static_cast<double>(t_us) / 1e6; }

struct TimeConv {  // t_us = -1 when ok is false
  bool ok;
  Time t_us;
};

// EQ-03-004: llround(fl(x * 1e6)); ok is false for NaN, +-inf and results outside [0, 2^62).
inline TimeConv to_us(double x_s) {
  const double y = x_s * 1e6;
  if (!(y > -0.5 && y < 0x1p62)) return {false, -1};
  return {true, static_cast<Time>(std::llround(y))};
}

}  // namespace sim
