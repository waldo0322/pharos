// SPDX-License-Identifier: MIT
// src/core/hash/sha256.hpp (sim_base, internal). SHA-256 of FIPS 180-4, own implementation
// (CH02 2.10.7), checked with CH03 TV-EXE-006. Streaming: callers never collect records in memory
// (CH03 3.8.3).
// SPEC-GAP: the spec fixes the file and the algorithm but no C++ interface; this one is chosen
// for the record hasher (streaming update), the registry hash and EQ-02-011 (one-shot).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace sim::hash {

inline constexpr std::size_t kSha256Bytes = 32;
using Sha256Digest = std::array<std::uint8_t, kSha256Bytes>;  // raw 32-byte value (CH03 3.8.3)

class Sha256 {
 public:
  Sha256() noexcept { reset(); }
  void reset() noexcept;
  void update(std::span<const std::uint8_t> bytes) noexcept;
  void update(const void* data, std::size_t size) noexcept;
  void update(std::string_view text) noexcept;
  // Pads, returns the digest and resets the object to the empty-message state.
  Sha256Digest finish() noexcept;

 private:
  void compress(const std::uint8_t* block) noexcept;

  std::array<std::uint32_t, 8> h_{};
  std::array<std::uint8_t, 64> buf_{};
  std::uint64_t total_bytes_ = 0;
  std::size_t fill_ = 0;
};

Sha256Digest sha256(std::span<const std::uint8_t> bytes) noexcept;
Sha256Digest sha256(std::string_view text) noexcept;

// Lower-case hexadecimal, 64 characters (CH03 3.8.3 display form).
std::string to_hex(const Sha256Digest& d);

}  // namespace sim::hash
