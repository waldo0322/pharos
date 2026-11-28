// SPDX-License-Identifier: MIT
// src/core/hash/record_hasher.hpp (sim_core, internal). INF-HASH-v2 (CH03 3.8): record framing, the
// five stream hashes and the result hash.
//
//   frame(b) = u32le(|b|) || b
//   H_x = SHA256(frame("x/v_x") || frame(rec_x,1) || frame(rec_x,2) || ...)                 EQ-03-024
//   H   = SHA256(H_truth || H_timeline || H_meas || H_track || H_eval)                       EQ-03-025
//
// Records are hashed in the order the engine makes them (CH03 3.8.1), streamed, never collected in
// memory (CH03 3.8.3). A stream without records hashes to the hash of its head record alone.
//
// The record bus of sim_log (CH12 12.0.3, "StreamHasher x5") owns one RecordHasher per run and calls
// add() from IRecordSink::hash_record (CH02 2.4.4). summary() gives the values of the manifest
// object results (CH12 12.7.1), the DONE line result_hash (CH12 12.1.3) and result_hash16.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "core/hash/sha256.hpp"
#include "core/records/stream_id.hpp"

namespace sim::hash {

// The only variant of INF-HASH-v2 (CH03 3.8): the token of manifest results.variant (CH12 12.7.1).
inline constexpr std::string_view kVariantToken = "SHA256-RECORDS";

// A stream hash H_x or the result hash H: the 32-byte SHA-256 value.
struct HashValue {
  std::array<std::uint8_t, 32> bytes{};

  // 64 lower-case hexadecimal digits (CH12 12.1.3).
  std::string hex() const;
  std::string hex16() const { return hex().substr(0, 16); }   // summary form (CH03 3.8.3)
  friend bool operator==(const HashValue&, const HashValue&) = default;
};

// Optional observer of the exact bytes a stream hash consumes (head frame, then each record frame),
// for a record dump (CH14 14.7.1 records/) or a test. It must not feed anything back.
class StreamTap {
 public:
  virtual ~StreamTap() = default;
  virtual void on_bytes(std::span<const std::uint8_t> bytes) = 0;
};

class StreamHasher {   // one stream, EQ-03-024
 public:
  // Feeds frame("<name>/<major>") at once. name is ASCII; major is written in decimal.
  StreamHasher(std::string_view name, std::uint16_t major, StreamTap* tap = nullptr);

  // Feeds frame(record). record is the canonical encoding of CH12 12.8.3 (u16 rec first), without
  // the u32 frame length. std::length_error if it is longer than 2^32 - 1 bytes.
  void add(std::span<const std::byte> record);

  std::uint64_t records() const noexcept { return records_; }   // records added (head not counted)
  std::uint64_t bytes() const noexcept { return bytes_; }       // stream bytes, head and frames included
  // H_x of the bytes fed so far. Leaves the state unchanged, so a stopped run closes its hashes with
  // the records made up to the stop (CH12 12.8.4), and a dump can take prefix hashes.
  HashValue digest() const;

 private:
  void feed(const std::uint8_t* p, std::size_t n);

  Sha256 sha_;
  StreamTap* tap_;
  std::uint64_t records_ = 0;
  std::uint64_t bytes_ = 0;
};

struct StreamSummary {   // manifest results.streams.<x> (CH12 12.7.1)
  std::string_view name;
  std::uint16_t major;
  std::uint64_t records;
  std::uint64_t bytes;
  HashValue digest;
};

struct ResultSummary {   // manifest results (CH12 12.7.1), DONE result_hash (CH12 12.1.3)
  std::array<StreamSummary, core::kStreamCount> streams;   // CH03 3.8.1 order
  HashValue result;
};

// EQ-03-025 of five stream hashes in CH03 3.8.1 order.
HashValue combine(const std::array<HashValue, core::kStreamCount>& streams);

class RecordHasher {   // the five streams of a run and the result hash
 public:
  // Stream heads use the names and MAJOR numbers of CH12 12.8.1. taps[i] observes stream i.
  explicit RecordHasher(const std::array<StreamTap*, core::kStreamCount>& taps = {});

  void add(core::StreamId s, std::span<const std::byte> record);   // std::out_of_range for a bad id
  const StreamHasher& stream(core::StreamId s) const;
  ResultSummary summary() const;   // any time; the state is unchanged

 private:
  std::array<StreamHasher, core::kStreamCount> streams_;
};

}  // namespace sim::hash
