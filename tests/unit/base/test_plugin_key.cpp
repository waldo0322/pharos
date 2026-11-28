// SPDX-License-Identifier: MIT
// CH02 TV-ARC-013: plugin stream key K_plg (EQ-02-011) and the inversion of EQ-03-012 that motivates it.
// The plugin random factory itself (RngService, sim_core) is not in this unit; this checks the key
// function it is meant to call.
#include "core/rng/plugin_key.hpp"  // first: the header must be self-contained

#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <pharos/rng.hpp>

#include "core/rng/key.hpp"
#include "rng_test_util.hpp"

using sim::rng::derive_key;
using sim::rng::kGamma;
using sim::rng::mix64;
using sim::rng::plugin_stream_key;
using sim::rng::Purpose;
using sim::rng::Stream;

TEST_CASE("TV-ARC-013 plugin stream keys, bit exact", "[base][rng][TV-ARC-013]") {
  struct Row {
    std::uint64_t m, r, e, j, key, kplg, x1, x2;
  };
  const Row rows[] = {
      {0x0123456789ABCDEFull, 7, 1, 0, 0x572a307c274e0a73ull, 0xc460bd69e4db18b3ull, 0x96a8839831459ce7ull,
       0xeb8c6042ba3e336full},
      {0x0123456789ABCDEFull, 7, 0, 1, 0xba071c70aaf463e9ull, 0x193615e47f9d6619ull, 0x25ecb64d8e44bcf9ull,
       0x4b367a4c01a82b1aull},
      {0x0000000000000001ull, 0, 2, 12345, 0x35d40a4988d1a3daull, 0x09daf5d7d984ef3aull, 0x4c21c53ea0c0bed5ull,
       0x370308e7df2e8d3dull},
  };
  for (const Row& row : rows) {
    INFO("M = " << row.m << ", r = " << row.r << ", entity = " << row.e << ", index = " << row.j);
    const std::uint64_t k = derive_key(row.m, row.r, Purpose::Plugin, row.e, row.j);
    CHECK(k == row.key);
    const std::uint64_t kp = plugin_stream_key(k);
    CHECK(kp == row.kplg);
    Stream s(kp);
    CHECK(s.next() == row.x1);
    CHECK(s.next() == row.x2);
    Stream plain(k);  // REQ-ARC-049: the plugin stream differs from the stream of K
    CHECK(plain.next() != row.x1);
  }
}

TEST_CASE("TV-ARC-013 second part: one raw output of a K stream reveals the run's other keys", "[base][rng][TV-ARC-013]") {
  using base_test::unmix64;
  const std::uint64_t m = 0x0123456789ABCDEFull;
  const std::uint64_t r = 7;
  const std::uint64_t e = 1;
  const std::uint64_t j = 0;
  const std::uint64_t k = derive_key(m, r, Purpose::Plugin, e, j);
  Stream s(k);
  const std::uint64_t x1 = s.next();
  CHECK(x1 == 0x674432733c9e68b5ull);  // TV-EXE-002 PLUGIN row
  const std::uint64_t k_back = unmix64(x1) - kGamma;
  CHECK(k_back == k);
  const std::uint64_t h3 = unmix64(k_back) ^ (j + 4u * kGamma);
  const std::uint64_t h2 = unmix64(h3) ^ (e + 3u * kGamma);
  const std::uint64_t h1 = unmix64(h2) ^ (static_cast<std::uint64_t>(Purpose::Plugin) + 2u * kGamma);
  CHECK(h1 == 0x494aeedda5680fa8ull);
  CHECK(h1 == mix64(mix64(m + kGamma) ^ (r + kGamma)));  // a function of (M, r) only
  const std::uint64_t rx_e = 12345000;
  const std::uint64_t rx_j = sim::rng::rx_noise_index(2, 9);
  std::uint64_t z = mix64(h1 ^ (static_cast<std::uint64_t>(Purpose::RxNoise) + 2u * kGamma));
  z = mix64(z ^ (rx_e + 3u * kGamma));
  const std::uint64_t k_rx = mix64(z ^ (rx_j + 4u * kGamma));
  CHECK(k_rx == 0xed0b4f02e9c788e4ull);  // TV-EXE-002 RX-NOISE row
  CHECK(k_rx == derive_key(m, r, Purpose::RxNoise, rx_e, rx_j));
}
