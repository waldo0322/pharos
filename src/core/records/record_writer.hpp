// SPDX-License-Identifier: MIT
// src/core/records/record_writer.hpp (sim_core, internal). Canonical binary encoding of one hash
// record (CH03 3.8.2, EQ-03-023; CH12 12.8.3): fields one by one, little-endian, never struct memory.
//
//   integers   declared width (u8, u16, u32, i32, u64, i64), little-endian two's complement
//   boolean    u8 0 or 1
//   enum       u16 code of CH12 12.8.2
//   string     u32 byte length, then the UTF-8 bytes, no terminating NUL
//   real       EQ-03-023: eight zero bytes for +-0, else the binary64 bits little-endian; NaN and
//              +-Inf are E-NUM (EncodeError below)
//
// The writer appends to a caller-owned buffer that is cleared at construction and keeps its
// capacity, so steady-state record production does not allocate (CH02 2.2.2).
#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

#include <pharos/types.hpp>

#include "core/records/stream_id.hpp"

namespace sim::core::records {

using RecordBuffer = std::vector<std::byte>;

// SPEC-GAP: CH02 2.4b.4 says a non-finite real in a hash record is E-NUM with rule NONFINITE, raised by
// sim_core's require_finite(span, where, t) as RunAbort{NUM}. The encoder does not know the engine time,
// so, like sim::geo::DomainError and sim::rng::DomainError, the writer throws this type, and
// run_error_of_current_exception (src/core/failure.hpp) turns it into RunAbort{NUM} at the two catch sites
// (run_one, plug-in host).
class EncodeError final : public std::exception {
 public:
  EncodeError(const char* where_name, std::uint32_t real_index) noexcept : where(where_name), index(real_index) {}
  const char* what() const noexcept override { return rule; }
  const char* rule = "NONFINITE";  // record token (CH02 2.4b.3)
  const char* where;               // record name, e.g. "track/UPDATE" (string literal)
  std::uint32_t index;             // 0-based position of the value among the record's real values
};

class RecordWriter {
 public:
  // Starts a record: clears buf (capacity kept). where must be a string literal; it names the record
  // in EncodeError.
  RecordWriter(RecordBuffer& buf, const char* where) noexcept;

  void u8(std::uint8_t v);
  void boolean(bool v);
  void u16(std::uint16_t v);
  void u32(std::uint32_t v);
  void i32(std::int32_t v);
  void u64(std::uint64_t v);
  void i64(std::int64_t v);
  void f64(double x);                        // EQ-03-023; throws EncodeError for NaN and +-Inf
  void f64_if(bool defined, double x);       // CH12 12.8.3 flag rule: 0.0 when defined is false,
                                             // whatever x holds (NaN allowed then)
  void f64s(std::span<const double> xs);     // f64 for each element, in order
  void i64s(std::span<const std::int64_t> xs);
  template <int N>
  void vec(const Vec<N>& v) { f64s(std::span<const double>(v.v)); }
  void str(std::string_view s);              // u32 length + bytes; std::length_error above 2^32 - 1 bytes
  template <class E>
    requires std::is_enum_v<E> && std::is_same_v<std::underlying_type_t<E>, std::uint16_t>
  void code(E e) { u16(static_cast<std::uint16_t>(e)); }

  std::span<const std::byte> bytes() const noexcept { return {buf_.data(), buf_.size()}; }
  std::size_t size() const noexcept { return buf_.size(); }

 private:
  void put_le(std::uint64_t v, int n);

  RecordBuffer& buf_;
  const char* where_;
  std::uint32_t reals_ = 0;  // real values written so far (index of EncodeError)
};

// EQ-03-023 on its own: the eight bytes of x, or EncodeError(where, index).
std::uint64_t canonical_f64_bits(double x, const char* where, std::uint32_t index);

// A hash record type of CH12 12.8.3: its stream, rec code, name, and an encode() overload found by
// argument-dependent lookup (the *_records.hpp headers).
template <class R>
concept HashRecord = requires(const R& r, RecordBuffer& b) {
  { R::kStream } -> std::convertible_to<StreamId>;
  { R::kRec } -> std::convertible_to<std::uint16_t>;
  { R::kName } -> std::convertible_to<const char*>;
  { encode(r, b) } -> std::same_as<std::span<const std::byte>>;
};

struct EncodedRecord {   // the two arguments of IRecordSink::hash_record (CH02 2.4.4)
  StreamId stream;
  std::span<const std::byte> bytes;   // view of the buffer passed to encode_record
};

template <HashRecord R>
EncodedRecord encode_record(const R& r, RecordBuffer& buf) {
  return {R::kStream, encode(r, buf)};
}

}  // namespace sim::core::records
