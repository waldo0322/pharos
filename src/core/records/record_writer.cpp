// SPDX-License-Identifier: MIT
// src/core/records/record_writer.cpp (sim_core). CH03 3.8.2, EQ-03-023; CH12 12.8.3.
#include "core/records/record_writer.hpp"

#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace sim::core::records {

std::uint64_t canonical_f64_bits(double x, const char* where, std::uint32_t index) {
  if (!std::isfinite(x)) throw EncodeError(where, index);
  const std::uint64_t bits = std::bit_cast<std::uint64_t>(x);
  // +0.0 and -0.0 (all bits but the sign zero) give eight zero bytes. The test reads the bits, so a
  // subnormal keeps its bits even if the MXCSR DAZ flag were set (CH03 3.7.2 keeps it off).
  return (bits << 1) == 0 ? 0u : bits;
}

RecordWriter::RecordWriter(RecordBuffer& buf, const char* where) noexcept : buf_(buf), where_(where) { buf_.clear(); }

void RecordWriter::put_le(std::uint64_t v, int n) {
  for (int i = 0; i < n; ++i) buf_.push_back(static_cast<std::byte>((v >> (8 * i)) & 0xFFu));
}

void RecordWriter::u8(std::uint8_t v) { put_le(v, 1); }
void RecordWriter::boolean(bool v) { put_le(v ? 1u : 0u, 1); }
void RecordWriter::u16(std::uint16_t v) { put_le(v, 2); }
void RecordWriter::u32(std::uint32_t v) { put_le(v, 4); }
void RecordWriter::i32(std::int32_t v) { put_le(static_cast<std::uint32_t>(v), 4); }
void RecordWriter::u64(std::uint64_t v) { put_le(v, 8); }
void RecordWriter::i64(std::int64_t v) { put_le(static_cast<std::uint64_t>(v), 8); }

void RecordWriter::f64(double x) {
  put_le(canonical_f64_bits(x, where_, reals_), 8);
  ++reals_;
}

void RecordWriter::f64_if(bool defined, double x) {
  if (defined) {
    f64(x);
  } else {
    put_le(0u, 8);
    ++reals_;
  }
}

void RecordWriter::f64s(std::span<const double> xs) {
  for (double x : xs) f64(x);
}

void RecordWriter::i64s(std::span<const std::int64_t> xs) {
  for (std::int64_t v : xs) i64(v);
}

void RecordWriter::str(std::string_view s) {
  if (s.size() > std::numeric_limits<std::uint32_t>::max()) throw std::length_error("hash record string too long");
  u32(static_cast<std::uint32_t>(s.size()));
  for (char c : s) buf_.push_back(static_cast<std::byte>(static_cast<unsigned char>(c)));
}

}  // namespace sim::core::records
