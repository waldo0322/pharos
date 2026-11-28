// SPDX-License-Identifier: MIT
// CH02 EQ-02-011: one-way transform of the purpose-6 key into the start state of a plugin stream.
#include "core/rng/plugin_key.hpp"

#include <array>
#include <cstddef>

#include "core/hash/sha256.hpp"

namespace sim::rng {

std::uint64_t plugin_stream_key(std::uint64_t k) {
  static constexpr char kTag[] = "PHAROS-PLUGIN-RNG";  // 17 ASCII bytes, the NUL is not hashed
  constexpr std::size_t kTagLen = sizeof(kTag) - 1;
  std::array<std::uint8_t, kTagLen + 8> msg{};
  for (std::size_t i = 0; i < kTagLen; ++i) msg[i] = static_cast<std::uint8_t>(kTag[i]);
  for (std::size_t i = 0; i < 8; ++i) msg[kTagLen + i] = static_cast<std::uint8_t>(k >> (8 * i));  // LE64(k)
  const hash::Sha256Digest d = hash::sha256(msg);
  std::uint64_t out = 0;
  for (std::size_t i = 0; i < 8; ++i) out |= static_cast<std::uint64_t>(d[i]) << (8 * i);  // LE64^-1
  return out;
}

}  // namespace sim::rng
