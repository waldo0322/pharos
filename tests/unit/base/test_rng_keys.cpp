// SPDX-License-Identifier: MIT
// INF-RNG-v1 key derivation and raw outputs: TV-EXE-001, TV-EXE-002 (CH03 3.5.4, 3.5.5).
#include <pharos/rng.hpp>  // first: the public header must be self-contained

#include <algorithm>
#include <bit>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/rng/key.hpp"

using sim::rng::derive_key;
using sim::rng::mix64;
using sim::rng::Purpose;
using sim::rng::Stream;

TEST_CASE("TV-EXE-001 reference values of mix64 and SplitMix64", "[base][rng][TV-EXE-001]") {
  static_assert(mix64(1) == 0x5692161d100b05e5ull);  // constexpr, same value at compile time
  CHECK(mix64(0) == 0x0000000000000000ull);
  CHECK(mix64(1) == 0x5692161d100b05e5ull);
  CHECK(mix64(sim::rng::kGamma) == 0xe220a8397b1dcdafull);
  Stream s(0);
  CHECK(s.next() == 0xe220a8397b1dcdafull);  // first output of initial state 0
}

TEST_CASE("TV-EXE-001 key derivation and raw outputs, bit exact", "[base][rng][TV-EXE-001]") {
  struct Row {
    std::uint64_t m, r;
    Purpose p;
    std::uint64_t e, j, key, x1, x2, x3;
    double u01;
  };
  const Row rows[] = {
      {1, 0, Purpose::Scenario, 0, 0, 0x4191251fb5850703ull, 0x51f55415ea1ee1cfull, 0x568cc13dd26b9556ull,
       0x4a1a9d23fe7dc78cull, 0x1.47d55057a87b8p-2},
      {1, 1, Purpose::Scenario, 0, 0, 0xbdcb3497c9fcc545ull, 0x328eb014ef0aff34ull, 0xf2a8f4709516ceedull,
       0x38d59d028a08b173ull, 0x1.947580a77857cp-3},
      {20261023, 0, Purpose::Rcs, 5, 7, 0x77f099f33dd1355dull, 0x95a3ed218469d82bull, 0x1d0ad3db22b26083ull,
       0x10bdf440dcd0d5c8ull, 0x1.2b47da4308d3bp-1},
  };
  for (const Row& row : rows) {
    INFO("(M, r, p, e, j) = (" << row.m << ", " << row.r << ", " << static_cast<std::uint64_t>(row.p) << ", "
                               << row.e << ", " << row.j << ")");
    const std::uint64_t k = derive_key(row.m, row.r, row.p, row.e, row.j);
    CHECK(k == row.key);
    Stream s(k);
    CHECK(s.next() == row.x1);
    CHECK(s.next() == row.x2);
    CHECK(s.next() == row.x3);
    CHECK(s.draws() == 3);
    Stream s2(k);
    CHECK(std::bit_cast<std::uint64_t>(s2.uniform01()) == std::bit_cast<std::uint64_t>(row.u01));
  }
  // Decimal column of the first row.
  Stream s(derive_key(1, 0, Purpose::Scenario, 0, 0));
  CHECK(s.uniform01() == 0.3201496652128486);
}

TEST_CASE("TV-EXE-002 keys per purpose code, bit exact", "[base][rng][TV-EXE-002]") {
  const std::uint64_t m = 0x0123456789ABCDEFull;
  const std::uint64_t r = 7;
  struct Row {
    const char* name;
    std::uint64_t run;
    Purpose p;
    std::uint64_t e, j, key, x1, x2;
  };
  const Row rows[] = {
      {"SCENARIO(target)", r, Purpose::Scenario, 3, 2, 0x2e2725618cd910ccull, 0xb306f9060e24f3b7ull,
       0xc7868fc5dc722e91ull},
      {"SCENARIO(global g=0)", r, Purpose::Scenario, (std::uint64_t{1} << 32) + 0, 0, 0x47c5789ee008367eull,
       0xf446528c8c2d9103ull, 0xf9c8ba328adf49f9ull},
      {"TRAJECTORY", r, Purpose::Trajectory, 3, 0, 0x5d325f9a1e21c5a1ull, 0x03d8d0788ff8cd01ull,
       0xce5fcb044d53c860ull},
      {"RCS", r, Purpose::Rcs, 3, 41, 0x40e58543ae096805ull, 0xcc548aba2d1b50fbull, 0x1a339d3154fc1c53ull},
      {"RX-NOISE", r, Purpose::RxNoise, 12345000, sim::rng::rx_noise_index(2, 9), 0xed0b4f02e9c788e4ull,
       0x8a3b26dd91594d7bull, 0xad0e69ef1422c1e0ull},
      {"PHASE", r, Purpose::Phase, 3, 12345000, 0xcc7179ce124a0dbbull, 0xb8f812f839d0f191ull,
       0xb988fde858f6b650ull},
      {"PLUGIN", r, Purpose::Plugin, 1, 0, 0x572a307c274e0a73ull, 0x674432733c9e68b5ull, 0x782dd8fd07d579c0ull},
      {"FALSE-ALARM", r, Purpose::FalseAlarm, 12345000, 2, 0xd6b3b2dd1c00ae6eull, 0x1e60e165b32880a9ull,
       0x3becfa835ad7a0e9ull},
      {"CUE", r, Purpose::Cue, 3, 0, 0xd4e775bc220b268aull, 0xc2e94899d449025bull, 0xdeea017e51d2cb6bull},
      {"EVAL(run)", r, Purpose::Eval, 4, 999, 0xf0367bf05bf0bf07ull, 0x50db7c1b051b80a8ull, 0xe86a81a0de4b1d91ull},
      {"EVAL(campaign)", sim::rng::kCampaignRun, Purpose::Eval, 4, 999, 0xb304d7561809a7a1ull,
       0xae2cb8d6fd80f4f2ull, 0xf33963d5401704cfull},
  };
  CHECK(sim::rng::rx_noise_index(2, 9) == (std::uint64_t{1} << 16) * 2 + 9);
  for (const Row& row : rows) {
    INFO(row.name);
    const std::uint64_t k = derive_key(m, row.run, row.p, row.e, row.j);
    CHECK(k == row.key);
    Stream s(k);
    CHECK(s.next() == row.x1);
    CHECK(s.next() == row.x2);
  }
}

TEST_CASE("Purpose codes are the fixed values of CH03 3.6.1", "[base][rng]") {
  CHECK(static_cast<std::uint64_t>(Purpose::Scenario) == 1);
  CHECK(static_cast<std::uint64_t>(Purpose::Trajectory) == 2);
  CHECK(static_cast<std::uint64_t>(Purpose::Rcs) == 3);
  CHECK(static_cast<std::uint64_t>(Purpose::RxNoise) == 4);
  CHECK(static_cast<std::uint64_t>(Purpose::Phase) == 5);
  CHECK(static_cast<std::uint64_t>(Purpose::Plugin) == 6);
  CHECK(static_cast<std::uint64_t>(Purpose::FalseAlarm) == 8);
  CHECK(static_cast<std::uint64_t>(Purpose::Cue) == 9);
  CHECK(static_cast<std::uint64_t>(Purpose::Eval) == 10);
  CHECK(static_cast<std::uint64_t>(Purpose::Test) == 99);
}

TEST_CASE("CH03 3.5.1 record: keys differing only in j are distinct for j < 2^20", "[base][rng][record]") {
  // Same check as tv_rng.py: derive_key(5, 0, 4, 1000, j), j = 0 .. 2^20 - 1.
  std::vector<std::uint64_t> keys;
  keys.reserve(std::size_t{1} << 20);
  for (std::uint64_t j = 0; j < (std::uint64_t{1} << 20); ++j) keys.push_back(derive_key(5, 0, Purpose::RxNoise, 1000, j));
  std::sort(keys.begin(), keys.end());
  CHECK(std::adjacent_find(keys.begin(), keys.end()) == keys.end());
}
