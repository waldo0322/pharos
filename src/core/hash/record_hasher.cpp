// SPDX-License-Identifier: MIT
// src/core/hash/record_hasher.cpp (sim_core). INF-HASH-v2: EQ-03-024 and EQ-03-025 (CH03 3.8.3).
#include "core/hash/record_hasher.hpp"

#include <charconv>
#include <limits>
#include <stdexcept>

#include "core/records/codes.hpp"

namespace sim::hash {

namespace {

constexpr char kHexDigits[] = "0123456789abcdef";

void put_u32le(std::uint8_t (&out)[4], std::uint32_t v) noexcept {
  for (int i = 0; i < 4; ++i) out[i] = static_cast<std::uint8_t>(v >> (8 * i));
}

StreamHasher make_stream(core::StreamId s, StreamTap* tap) {
  return StreamHasher(core::records::stream_name(s), core::records::stream_major(s), tap);
}

}  // namespace

std::string HashValue::hex() const {
  std::string s;
  s.reserve(64);
  for (std::uint8_t b : bytes) {
    s.push_back(kHexDigits[b >> 4]);
    s.push_back(kHexDigits[b & 0x0Fu]);
  }
  return s;
}

StreamHasher::StreamHasher(std::string_view name, std::uint16_t major, StreamTap* tap) : tap_(tap) {
  // Head record: ASCII stream name, '/', MAJOR in decimal (CH03 3.8.3), framed like any record.
  char head[64];
  if (name.size() + 1 + 5 > sizeof head) throw std::length_error("hash stream name too long");
  std::size_t n = 0;
  for (char c : name) head[n++] = c;
  head[n++] = '/';
  const auto res = std::to_chars(head + n, head + sizeof head, major);
  n = static_cast<std::size_t>(res.ptr - head);
  std::uint8_t len[4];
  put_u32le(len, static_cast<std::uint32_t>(n));
  feed(len, 4);
  feed(reinterpret_cast<const std::uint8_t*>(head), n);
}

void StreamHasher::feed(const std::uint8_t* p, std::size_t n) {
  sha_.update(p, n);
  bytes_ += n;
  if (tap_ != nullptr) tap_->on_bytes({p, n});
}

void StreamHasher::add(std::span<const std::byte> record) {
  if (record.size() > std::numeric_limits<std::uint32_t>::max())
    throw std::length_error("hash record longer than 2^32 - 1 bytes");
  std::uint8_t len[4];
  put_u32le(len, static_cast<std::uint32_t>(record.size()));
  feed(len, 4);
  feed(reinterpret_cast<const std::uint8_t*>(record.data()), record.size());
  ++records_;
}

HashValue StreamHasher::digest() const {
  HashValue h;
  Sha256 copy = sha_;  // finishing a copy leaves this stream open
  h.bytes = copy.finish();
  return h;
}

HashValue combine(const std::array<HashValue, core::kStreamCount>& streams) {
  HashValue h;
  Sha256 sha;
  for (const HashValue& s : streams) sha.update(s.bytes.data(), s.bytes.size());
  h.bytes = sha.finish();
  return h;
}

RecordHasher::RecordHasher(const std::array<StreamTap*, core::kStreamCount>& taps)
    : streams_{make_stream(core::StreamId::TRUTH, taps[0]), make_stream(core::StreamId::TIMELINE, taps[1]),
               make_stream(core::StreamId::MEAS, taps[2]), make_stream(core::StreamId::TRACK, taps[3]),
               make_stream(core::StreamId::EVAL, taps[4])} {}

void RecordHasher::add(core::StreamId s, std::span<const std::byte> record) {
  const std::size_t i = core::stream_index(s);
  if (i >= streams_.size()) throw std::out_of_range("unknown hash stream");
  streams_[i].add(record);
}

const StreamHasher& RecordHasher::stream(core::StreamId s) const {
  const std::size_t i = core::stream_index(s);
  if (i >= streams_.size()) throw std::out_of_range("unknown hash stream");
  return streams_[i];
}

ResultSummary RecordHasher::summary() const {
  ResultSummary r{};
  std::array<HashValue, core::kStreamCount> h{};
  for (std::size_t i = 0; i < streams_.size(); ++i) {
    const auto s = static_cast<core::StreamId>(i);
    h[i] = streams_[i].digest();
    r.streams[i] = StreamSummary{core::records::stream_name(s), core::records::stream_major(s), streams_[i].records(),
                                 streams_[i].bytes(), h[i]};
  }
  r.result = combine(h);
  return r;
}

}  // namespace sim::hash
