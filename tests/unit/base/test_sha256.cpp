// SPDX-License-Identifier: MIT
// TV-EXE-006 (CH03 3.8.4): SHA-256 standard inputs and the framing rules of EQ-03-023 - EQ-03-025.
// The canonical record encoder is sim_core's record_hasher (not in this unit), so the framing part
// uses a minimal encoder written here from EQ-03-023 and EQ-03-024 to check the SHA-256 side and
// the expected bytes of the spec.
#include "core/hash/sha256.hpp"  // first: the header must be self-contained

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using sim::hash::Sha256;
using sim::hash::Sha256Digest;
using sim::hash::sha256;
using sim::hash::to_hex;

namespace {

using Bytes = std::vector<std::uint8_t>;

void put_u32(Bytes& b, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put_i64(Bytes& b, std::int64_t v) {
  const auto u = static_cast<std::uint64_t>(v);
  for (int i = 0; i < 8; ++i) b.push_back(static_cast<std::uint8_t>(u >> (8 * i)));
}
void put_f64(Bytes& b, double x) {  // EQ-03-023 (finite inputs only in this test)
  REQUIRE(std::isfinite(x));
  const std::uint64_t u = (x == 0.0) ? 0u : std::bit_cast<std::uint64_t>(x);
  for (int i = 0; i < 8; ++i) b.push_back(static_cast<std::uint8_t>(u >> (8 * i)));
}
void put_frame(Bytes& out, const Bytes& payload) {  // frame(b) = u32le(|b|) || b
  put_u32(out, static_cast<std::uint32_t>(payload.size()));
  out.insert(out.end(), payload.begin(), payload.end());
}
Bytes header(std::string_view name) {  // frame("<name>/1")
  Bytes payload;
  const std::string s = std::string(name) + "/1";
  payload.assign(s.begin(), s.end());
  Bytes out;
  put_frame(out, payload);
  return out;
}
Bytes truth_rec(std::uint32_t tid, std::int64_t t, const double (&p)[3], const double (&v)[3]) {
  Bytes payload;
  put_u32(payload, tid);
  put_i64(payload, t);
  for (double x : p) put_f64(payload, x);
  for (double x : v) put_f64(payload, x);
  Bytes out;
  put_frame(out, payload);
  return out;
}
std::string hex_bytes(const Bytes& b) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string s;
  for (std::uint8_t x : b) {
    s.push_back(kDigits[x >> 4]);
    s.push_back(kDigits[x & 0x0Fu]);
  }
  return s;
}

}  // namespace

TEST_CASE("TV-EXE-006 SHA-256 of the standard inputs", "[base][hash][TV-EXE-006]") {
  CHECK(to_hex(sha256(std::string_view(""))) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(to_hex(sha256(std::string_view("abc"))) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(to_hex(sha256(std::string_view("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"))) ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  const std::string million(1000000, 'a');
  CHECK(to_hex(sha256(std::string_view(million))) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("SHA-256 streaming gives the one-shot digest for every split", "[base][hash]") {
  const std::string million(1000000, 'a');
  const Sha256Digest one = sha256(std::string_view(million));
  Sha256 h;
  std::size_t pos = 0;
  std::size_t step = 1;
  while (pos < million.size()) {  // uneven chunks cross every block-boundary case
    const std::size_t len = std::min(step, million.size() - pos);
    h.update(million.data() + pos, len);
    pos += len;
    step = step % 131 + 7;
  }
  CHECK(h.finish() == one);
  // finish() resets the object.
  h.update(std::string_view("abc"));
  CHECK(to_hex(h.finish()) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  // Lengths around the padding boundary (55, 56, 63, 64, 65 bytes) agree between the two paths.
  for (std::size_t n : {55u, 56u, 57u, 63u, 64u, 65u, 119u, 120u, 128u}) {
    const std::string s(n, 'x');
    Sha256 a;
    for (char ch : s) a.update(&ch, 1);
    CHECK(a.finish() == sha256(std::string_view(s)));
  }
}

TEST_CASE("SHA-256 of n bytes 'x' around the padding boundary, external digests", "[base][hash]") {
  // Digests from Python hashlib. A 55-byte tail is the only length whose padding fits in one block.
  struct Row {
    std::size_t n;
    const char* digest;
  };
  const Row rows[] = {
      {55, "d5e285683cd4efc02d021a5c62014694958901005d6f71e89e0989fac77e4072"},
      {56, "04c26261370ee7541549d16dee320c723e3fd14671e66a099afe0a377c16888e"},
      {57, "ae14a2563ccf969d99aca69ce6bb74981f734bbf9f655f73b8f06db68cab5217"},
      {63, "75220b47218278e656f2013bb8f0c455a25eaf01e86c64924e9d48d89776d6f2"},
      {64, "7ce100971f64e7001e8fe5a51973ecdfe1ced42befe7ee8d5fd6219506b5393c"},
      {65, "9537c5fdf120482f7d58d25e9ed583f52c02b4e304ea814db1633ad565aed7e9"},
      {119, "000b48d4edf0fa7bee3c6236ecd2785baa5db4eeb8bb54341b029e0d9fa5fb0c"},
      {120, "13f05a0b594787f5ecd315edc96141bd3243203d1b7d4f0836f37308b276ba98"},
      {128, "24da1b81d0b16df6428eee73c69fcb2a93c76bc6df706f0c6670fe6bfe800464"},
  };
  for (const Row& r : rows) {
    INFO("n = " << r.n);
    const std::string s(r.n, 'x');
    CHECK(to_hex(sha256(std::string_view(s))) == r.digest);
    Sha256 bytewise;
    for (char ch : s) bytewise.update(&ch, 1);
    CHECK(to_hex(bytewise.finish()) == r.digest);
  }
}

TEST_CASE("SHA-256 of a message longer than 2^24 bytes", "[base][hash]") {
  // 2^24 + 1 bytes 'a' (hashlib): the length field keeps every bit of a byte count above 2^24.
  const std::string s((std::size_t{1} << 24) + 1, 'a');
  CHECK(to_hex(sha256(std::string_view(s))) == "422a9e5e816110dadfa124eb2cf93a83fba87ab1cf10596fd9c4037aa6891503");
}

// Hidden (2 to 4 s; ctest does not run it): pu_base_tests "[slow]".
TEST_CASE("SHA-256 of 2^29 zero bytes: bit length exactly 2^32", "[base][hash][.slow]") {
  const std::vector<std::uint8_t> chunk(std::size_t{1} << 20, 0);
  Sha256 h;
  for (int i = 0; i < 512; ++i) h.update(chunk);
  Sha256 h_abc = h;
  CHECK(to_hex(h.finish()) == "9acca8e8c22201155389f65abbf6bc9723edc7384ead80503839f49dcc56d767");
  h_abc.update(std::string_view("abc"));
  CHECK(to_hex(h_abc.finish()) == "717dbb38e902c8ccfec58bd3ad0c34913fab4850d86992ad326ed3ada0382653");
}

TEST_CASE("TV-EXE-006 framing and result hash (EQ-03-024, EQ-03-025)", "[base][hash][TV-EXE-006]") {
  Bytes truth = header("truth");
  const Bytes r1 = truth_rec(0, 0, {1000.0, -2000.5, 3000.25}, {-150.0, 0.0, -0.0});
  const Bytes r2 = truth_rec(1, 50000, {0.1, 0.2, 0.3}, {1e-300, -1e300, 5e-324});
  truth.insert(truth.end(), r1.begin(), r1.end());
  truth.insert(truth.end(), r2.begin(), r2.end());
  CHECK(truth.size() == 139);
  CHECK(hex_bytes(truth) ==
        "0700000074727574682f313c0000000000000000000000000000000000000000408f400000000000429fc0000000008070a7400000"
        "000000c062c0000000000000000000000000000000003c0000000100000050c30000000000009a9999999999b93f9a9999999999c9"
        "3f333333333333d33f59f3f8c21f6ea5019c7500883ce437fe0100000000000000");

  const Sha256Digest h_truth = sha256(truth);
  const Sha256Digest h_timeline = sha256(header("timeline"));
  const Sha256Digest h_meas = sha256(header("meas"));
  const Sha256Digest h_track = sha256(header("track"));
  const Sha256Digest h_eval = sha256(header("eval"));
  CHECK(to_hex(h_truth) == "b3b1845be5269ed27b2f30273a7050b722c1fa91f53266ec39dec30bf0e36fb1");
  CHECK(to_hex(h_timeline) == "ecca5423d31bfdd92ed3f317c294b6f4003f099b95fa7adc260c5658331bb17b");
  CHECK(to_hex(h_meas) == "a66e0fe889d2e318089674a2c3dbabac5c7277bd9d55792d3f16af7fe5307bbd");
  CHECK(to_hex(h_track) == "31a2e2c3ec3339dd0a8bac2acf09b61d8b68aed51aa268281cf69e56f07ab4a7");
  CHECK(to_hex(h_eval) == "65b1f327a2d6fab3133693d9c00fdc116966e3c19aa8c123fec8ba83941c91d0");

  Sha256 all;  // EQ-03-025, streamed
  for (const Sha256Digest* d : {&h_truth, &h_timeline, &h_meas, &h_track, &h_eval}) all.update(*d);
  const std::string h = to_hex(all.finish());
  CHECK(h == "0e2ee15e5776d874f18c3f5b90e1afd8908052ee412573e7da2cf4cca3110485");
  CHECK(h.substr(0, 16) == "0e2ee15e5776d874");

  // -0.0 in record 1 encodes like +0.0.
  CHECK(truth_rec(0, 0, {1000.0, -2000.5, 3000.25}, {-150.0, 0.0, 0.0}) == r1);
}
