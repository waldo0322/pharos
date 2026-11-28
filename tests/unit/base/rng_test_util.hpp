// SPDX-License-Identifier: MIT
// Test helpers for the base unit: inverse of mix64 (CH03 3.5.1 bijection, CH02 TV-ARC-013 second part)
// and a relative-tolerance comparison that also reports whether the value was bit exact.
#pragma once

#include <bit>
#include <cmath>
#include <cstdint>

#include "core/rng/key.hpp"

namespace base_test {

// Inverse of z ^ (z >> s).
inline std::uint64_t unxorshift(std::uint64_t z, int s) {
  std::uint64_t x = z;
  for (int i = 0; i < 64 / s + 1; ++i) x = z ^ (x >> s);
  return x;
}

// Multiplicative inverse modulo 2^64 of an odd constant (Newton iteration).
inline std::uint64_t inverse_odd(std::uint64_t c) {
  std::uint64_t inv = c;  // correct to 3 bits for odd c
  for (int i = 0; i < 6; ++i) inv *= 2u - c * inv;
  return inv;
}

// Inverse of EQ-03-011.
inline std::uint64_t unmix64(std::uint64_t z) {
  z = unxorshift(z, 31);
  z *= inverse_odd(0x94D049BB133111EBull);
  z = unxorshift(z, 27);
  z *= inverse_odd(0xBF58476D1CE4E5B9ull);
  return unxorshift(z, 30);
}

// Key whose stream returns x as its first raw output (EQ-03-013 inverted).
inline std::uint64_t key_with_first_output(std::uint64_t x) { return unmix64(x) - sim::rng::kGamma; }

inline bool rel_close(double got, double want, double rel) {
  return std::fabs(got - want) <= rel * std::fabs(want);
}

inline bool bit_equal(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b); }

}  // namespace base_test
