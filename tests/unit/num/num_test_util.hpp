// SPDX-License-Identifier: MIT
// Helpers shared by the num unit tests.
#pragma once

#include <bit>
#include <cmath>
#include <cstdint>

namespace numtest {

inline std::uint64_t bits(double x) { return std::bit_cast<std::uint64_t>(x); }

inline double rel_diff(double a, double b) { return std::fabs(a - b) / std::fabs(b); }

// Distance in units in the last place between two finite doubles of the same sign.
inline std::int64_t ulp_diff(double a, double b) {
  const auto ia = static_cast<std::int64_t>(bits(a));
  const auto ib = static_cast<std::int64_t>(bits(b));
  return ia > ib ? ia - ib : ib - ia;
}

// Small deterministic generator for test inputs (tests do not use <random>, CH03 3.7.1 #1).
struct SplitMix {
  std::uint64_t s;
  std::uint64_t next() {
    std::uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
  }
  double uniform01() { return static_cast<double>(next() >> 11) * 0x1p-53; }
  int below(int n) { return static_cast<int>(next() % static_cast<std::uint64_t>(n)); }
};

}  // namespace numtest
