// SPDX-License-Identifier: MIT
// Helpers for the records unit tests: hexadecimal text of byte strings and a tap that keeps the bytes
// a stream hash consumes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "core/hash/record_hasher.hpp"

namespace records_test {

inline std::string hex(std::span<const std::byte> b) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string s;
  s.reserve(2 * b.size());
  for (std::byte x : b) {
    const auto u = static_cast<unsigned>(x);
    s.push_back(kDigits[u >> 4]);
    s.push_back(kDigits[u & 0x0Fu]);
  }
  return s;
}

inline std::string hex(std::span<const std::uint8_t> b) {
  return hex(std::span<const std::byte>(reinterpret_cast<const std::byte*>(b.data()), b.size()));
}

class CollectTap final : public sim::hash::StreamTap {
 public:
  void on_bytes(std::span<const std::uint8_t> b) override { bytes.insert(bytes.end(), b.begin(), b.end()); }
  std::vector<std::uint8_t> bytes;
};

}  // namespace records_test
