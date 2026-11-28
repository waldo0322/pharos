// SPDX-License-Identifier: MIT
// INF-RNG-v1 key derivation (CH03 EQ-03-012; mix64 of EQ-03-011 is inline in key.hpp).
// All arithmetic is uint64, mod 2^64.
#include "core/rng/key.hpp"

namespace sim::rng {

std::uint64_t derive_key(std::uint64_t master, std::uint64_t run, Purpose p,
                         std::uint64_t entity, std::uint64_t index) {
  const std::uint64_t h0 = mix64(master + kGamma);
  const std::uint64_t h1 = mix64(h0 ^ (run + kGamma));
  const std::uint64_t h2 = mix64(h1 ^ (static_cast<std::uint64_t>(p) + 2u * kGamma));
  const std::uint64_t h3 = mix64(h2 ^ (entity + 3u * kGamma));
  return mix64(h3 ^ (index + 4u * kGamma));
}

}  // namespace sim::rng
