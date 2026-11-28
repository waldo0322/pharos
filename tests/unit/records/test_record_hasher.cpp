// SPDX-License-Identifier: MIT
// TV-EXE-006 (CH03 3.8.4) rerun against the real record hasher and canonical writer, as the base unit
// report asked (its framing half used an encoder written in its test), plus the hasher's own rules:
// empty streams, streaming, prefix digests.
#include "core/hash/record_hasher.hpp"  // first: the header must be self-contained

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/hash/sha256.hpp"
#include "core/records/record_writer.hpp"
#include "records_test_util.hpp"

using sim::core::StreamId;
using sim::core::records::RecordBuffer;
using sim::core::records::RecordWriter;
using sim::hash::HashValue;
using sim::hash::RecordHasher;
using sim::hash::StreamHasher;
using records_test::CollectTap;
using records_test::hex;

namespace {

// The illustrative truth record of TV-EXE-006: u32 TargetId, i64 t, f64 p[3], f64 v[3]; no u16 rec.
std::vector<std::byte> tv006_record(std::uint32_t tid, std::int64_t t, const std::array<double, 3>& p,
                                    const std::array<double, 3>& v) {
  RecordBuffer buf;
  RecordWriter w(buf, "TV-EXE-006");
  w.u32(tid);
  w.i64(t);
  w.f64s(p);
  w.f64s(v);
  return buf;
}

const std::vector<std::byte> kRec1 = tv006_record(0, 0, {1000.0, -2000.5, 3000.25}, {-150.0, 0.0, -0.0});
const std::vector<std::byte> kRec2 = tv006_record(1, 50000, {0.1, 0.2, 0.3}, {1e-300, -1e300, 5e-324});

const char* const kTruthStreamHex =
    "0700000074727574682f313c0000000000000000000000000000000000000000408f400000000000429fc0000000008070a7400000"
    "000000c062c0000000000000000000000000000000003c0000000100000050c30000000000009a9999999999b93f9a9999999999c9"
    "3f333333333333d33f59f3f8c21f6ea5019c7500883ce437fe0100000000000000";

}  // namespace

TEST_CASE("TV-EXE-006 SHA-256 standard inputs through the base hash", "[records][hash][TV-EXE-006]") {
  using sim::hash::sha256;
  using sim::hash::to_hex;
  CHECK(to_hex(sha256(std::string_view(""))) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(to_hex(sha256(std::string_view("abc"))) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(to_hex(sha256(std::string_view("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"))) ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  const std::string million(1000000, 'a');
  CHECK(to_hex(sha256(std::string_view(million))) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("TV-EXE-006 framing and result hash with the record hasher", "[records][hash][TV-EXE-006]") {
  CollectTap truth_tap;
  RecordHasher h({&truth_tap, nullptr, nullptr, nullptr, nullptr});
  h.add(StreamId::TRUTH, kRec1);
  h.add(StreamId::TRUTH, kRec2);

  CHECK(truth_tap.bytes.size() == 139);
  CHECK(hex(truth_tap.bytes) == kTruthStreamHex);

  const sim::hash::ResultSummary s = h.summary();
  CHECK(s.streams[0].bytes == 139);
  CHECK(s.streams[0].records == 2);
  CHECK(s.streams[0].digest.hex() == "b3b1845be5269ed27b2f30273a7050b722c1fa91f53266ec39dec30bf0e36fb1");
  CHECK(s.streams[1].digest.hex() == "ecca5423d31bfdd92ed3f317c294b6f4003f099b95fa7adc260c5658331bb17b");
  CHECK(s.streams[2].digest.hex() == "a66e0fe889d2e318089674a2c3dbabac5c7277bd9d55792d3f16af7fe5307bbd");
  CHECK(s.streams[3].digest.hex() == "31a2e2c3ec3339dd0a8bac2acf09b61d8b68aed51aa268281cf69e56f07ab4a7");
  CHECK(s.streams[4].digest.hex() == "65b1f327a2d6fab3133693d9c00fdc116966e3c19aa8c123fec8ba83941c91d0");
  for (std::size_t i = 1; i < 5; ++i) CHECK(s.streams[i].records == 0);
  CHECK(s.result.hex() == "0e2ee15e5776d874f18c3f5b90e1afd8908052ee412573e7da2cf4cca3110485");
  CHECK(s.result.hex16() == "0e2ee15e5776d874");
}

TEST_CASE("TV-EXE-006 -0.0 encodes like +0.0", "[records][hash][TV-EXE-006]") {
  CHECK(tv006_record(0, 0, {1000.0, -2000.5, 3000.25}, {-150.0, 0.0, 0.0}) == kRec1);
  CHECK(tv006_record(0, 0, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}) == tv006_record(0, 0, {-0.0, -0.0, -0.0}, {-0.0, 0.0, -0.0}));
}

TEST_CASE("empty stream heads and their byte counts", "[records][hash]") {
  CollectTap tap;
  StreamHasher s("timeline", 1, &tap);
  CHECK(hex(tap.bytes) == "0a00000074696d656c696e652f31");   // u32 10, "timeline/1"
  CHECK(s.bytes() == 14);
  CHECK(s.records() == 0);
  CHECK(s.digest().hex() == sim::hash::to_hex(sim::hash::sha256(tap.bytes)));
  // A higher MAJOR changes the head and so the hash (CH03 3.8.3).
  StreamHasher s2("timeline", 12);
  CHECK(s2.bytes() == 15);
  CHECK(s2.digest() != s.digest());
}

TEST_CASE("stream digest equals SHA-256 of the consumed bytes, at every prefix", "[records][hash]") {
  CollectTap tap;
  StreamHasher s("track", 1, &tap);
  std::vector<std::string> prefixes;
  for (int i = 0; i < 40; ++i) {
    std::vector<std::byte> rec(static_cast<std::size_t>(i * 7 % 97), static_cast<std::byte>(i));
    s.add(rec);
    const HashValue d = s.digest();   // does not close the stream
    CHECK(d.hex() == sim::hash::to_hex(sim::hash::sha256(tap.bytes)));
    prefixes.push_back(d.hex());
  }
  CHECK(s.records() == 40);
  CHECK(s.bytes() == tap.bytes.size());
  CHECK(s.digest().hex() == prefixes.back());   // repeated digest() gives the same value
}

TEST_CASE("records of different streams may interleave", "[records][hash]") {
  RecordHasher grouped;
  RecordHasher mixed;
  const std::vector<std::byte> a = {std::byte{1}, std::byte{2}};
  const std::vector<std::byte> b = {std::byte{3}};
  grouped.add(StreamId::TRUTH, a);
  grouped.add(StreamId::TRUTH, b);
  grouped.add(StreamId::EVAL, b);
  mixed.add(StreamId::EVAL, b);
  mixed.add(StreamId::TRUTH, a);
  mixed.add(StreamId::TRUTH, b);
  CHECK(grouped.summary().result == mixed.summary().result);
  // Order inside a stream matters.
  RecordHasher swapped;
  swapped.add(StreamId::TRUTH, b);
  swapped.add(StreamId::TRUTH, a);
  swapped.add(StreamId::EVAL, b);
  CHECK(swapped.summary().result != grouped.summary().result);
  CHECK_THROWS_AS(grouped.add(static_cast<StreamId>(5), a), std::out_of_range);
}

TEST_CASE("combine is EQ-03-025 over the five raw 32-byte values", "[records][hash]") {
  RecordHasher h;
  const sim::hash::ResultSummary s = h.summary();
  sim::hash::Sha256 sha;
  for (const auto& st : s.streams) sha.update(st.digest.bytes.data(), 32);
  CHECK(s.result.bytes == sha.finish());
  CHECK(s.result.hex().size() == 64);
  CHECK(sim::hash::kVariantToken == "SHA256-RECORDS");
}
