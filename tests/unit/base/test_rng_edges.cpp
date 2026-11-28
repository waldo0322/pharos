// SPDX-License-Identifier: MIT
// Exact vectors for rules of the CH03 3.5.3 pseudocode that sampled rows cannot see: the formula of uniform(a, b),
// the rejection threshold of uniform_int (EQ-03-018) for small R, the strict comparisons of bernoulli, binomial and
// categorical, the scaling by W in categorical, and the upper limits n = 2^24. Most use keys whose first raw output
// is chosen (EQ-03-013 inverted). Values computed from the spec text in exact arithmetic (Python); every operation
// involved is exact, so they hold on any IEEE 754 platform.
#include <pharos/rng.hpp>

#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "core/rng/key.hpp"
#include "rng_test_util.hpp"

using base_test::bit_equal;
using base_test::key_with_first_output;
using sim::rng::derive_key;
using sim::rng::Purpose;
using sim::rng::Stream;

TEST_CASE("uniform(a, b) = a + (b - a) * uniform01(), bit exact", "[base][rng]") {
  {
    Stream s(derive_key(1, 0, Purpose::Test, 0, 13));
    const double want[] = {-0x1.2693e0eed354ep+0, -0x1.425a98a985d24p-1, -0x1.32545e9525a84p+0,
                           0x1.1b81a6db7e2eep+0};
    for (double w : want) CHECK(bit_equal(s.uniform(-2.0, 3.0), w));
    CHECK(s.draws() == 4);
  }
  {
    Stream s(derive_key(1, 0, Purpose::Test, 0, 14));
    const double want[] = {0x1.5ea68df99c5dfp-1, 0x1.c75e97def9542p-2, 0x1.aa72a510db638p-2, 0x1.5118e2eea9049p-1};
    for (double w : want) CHECK(bit_equal(s.uniform(0.1, 0.7), w));
    CHECK(s.draws() == 4);
  }
}

TEST_CASE("uniform_int rejects exactly the raw outputs below theta of EQ-03-018", "[base][rng]") {
  // x1 is the first raw output of the key: theta - 1 is rejected (one more draw), theta is accepted.
  struct Row {
    std::int64_t lo, hi;
    std::uint64_t key, x1;
    std::int64_t result;
    std::uint64_t draws;
  };
  const std::int64_t p62 = std::int64_t{1} << 62;
  const std::uint64_t p63 = std::uint64_t{1} << 63;
  const Row rows[] = {
      {0, 2, 0x61c8864680b583ebull, 0, 1, 2},                      // R = 3, theta = 1
      {0, 2, 0xf8364607e9c949bdull, 1, 1, 1},
      {-3, 5, 0x9cd9f015db4e58b7ull, 6, 0, 2},                     // R = 9, theta = 7
      {-3, 5, 0xf4077b0dbebc73c0ull, 7, 4, 1},
      {0, 5, 0x8692f6950ca2a279ull, 3, 2, 2},                      // R = 6, theta = 4
      {0, 5, 0xbb7f855425049b55ull, 4, 4, 1},
      {1, 6, 0x8692f6950ca2a279ull, 3, 3, 2},
      {1, 6, 0xbb7f855425049b55ull, 4, 5, 1},
      {-p62, p62, 0xea81f8e8c877763aull, p63 - 2, 500560562723275622, 2},  // R = 2^63 + 1, theta = 2^63 - 1
      {-p62, p62, 0x0d4f88b4067761bdull, p63 - 1, 4611686018427387903, 1},
  };
  for (const Row& r : rows) {
    INFO("uniform_int(" << r.lo << ", " << r.hi << "), x1 = " << r.x1);
    CHECK(key_with_first_output(r.x1) == r.key);
    Stream s(r.key);
    CHECK(s.uniform_int(r.lo, r.hi) == r.result);
    CHECK(s.draws() == r.draws);
  }
}

TEST_CASE("bernoulli, binomial and categorical compare u < p and u < acc strictly", "[base][rng]") {
  struct Row {
    std::uint64_t key;
    double u;
    bool bern_half, bern_quarter;
    std::int64_t binom, cat_halves, cat_quarters;
  };
  const Row rows[] = {
      {0x2fedf1efce1d5545ull, 0x1p-1, false, false, 0, 1, 2},
      {0x401a54da5ea00c6aull, 0x1.ffffffffffffep-2, true, false, 1, 0, 1},
      {0x7d6c2e9076b45a87ull, 0x1p-2, true, false, 1, 0, 1},
      {0x1bdd74c759b0bdb7ull, 0x1.8p-1, false, false, 0, 1, 2},
  };
  const double halves[] = {0.5, 0.5};
  const double quarters[] = {0.25, 0.25, 0.5};
  for (const Row& r : rows) {
    INFO("key = " << r.key);
    CHECK(bit_equal(Stream(r.key).uniform01(), r.u));
    CHECK(Stream(r.key).bernoulli(0.5) == r.bern_half);
    CHECK(Stream(r.key).bernoulli(0.25) == r.bern_quarter);
    CHECK(Stream(r.key).binomial(1, 0.5) == r.binom);
    CHECK(Stream(r.key).categorical(halves, 2) == r.cat_halves);
    CHECK(Stream(r.key).categorical(quarters, 3) == r.cat_quarters);
  }
}

TEST_CASE("categorical scales uniform01 by W and does not normalise the weights", "[base][rng]") {
  {
    Stream s(derive_key(1, 0, Purpose::Test, 0, 15));
    const double w[] = {3.0, 1.0, 4.0, 1.0, 5.0};
    const std::int64_t want[] = {2, 2, 4, 4, 4, 0, 1, 2, 1, 4, 0, 4, 2, 0, 0, 2};
    for (std::int64_t x : want) CHECK(s.categorical(w, 5) == x);
    CHECK(s.draws() == 16);
  }
  {
    Stream s(derive_key(1, 0, Purpose::Test, 0, 16));
    const double w[] = {0.1, 0.7, 0.2};
    const std::int64_t want[] = {1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 2, 1, 1, 0, 1, 1};
    for (std::int64_t x : want) CHECK(s.categorical(w, 3) == x);
    CHECK(s.draws() == 16);
  }
  // fl(u W) equals a partial sum: the spec's form gives these answers; normalised weights (acc += w[i] / W against
  // uniform01) and u < acc / W both give the other category.
  struct Row {
    std::uint64_t key;
    double u;
    double w[3];
    std::int64_t want;
  };
  const Row rows[] = {
      {0xc395023b4564bb01ull, 0x1.89d89d89d89d8p-2, {5.0, 3.0, 5.0}, 1},
      {0x96d6b7f5037923a6ull, 0x1.aaaaaaaaaaaaap-1, {7.0, 3.0, 2.0}, 2},
      {0x61eba60609100e7bull, 0x1.a2e8ba2e8ba2ep-2, {9.0, 8.0, 5.0}, 1},
  };
  for (const Row& r : rows) {
    INFO("key = " << r.key);
    CHECK(bit_equal(Stream(r.key).uniform01(), r.u));
    CHECK(Stream(r.key).categorical(r.w, 3) == r.want);
  }
}

TEST_CASE("binomial and choose_sorted accept n = 2^24", "[base][rng]") {
  const std::int64_t n_max = std::int64_t{1} << 24;
  {
    const std::uint64_t k = derive_key(1, 0, Purpose::Test, 0, 17);
    CHECK(k == 0x07234de7758e0f8aull);
    Stream s(k);
    CHECK(s.binomial(n_max, 0.37) == 6208597);
    CHECK(s.draws() == 16777216);
  }
  {
    Stream s(derive_key(1, 0, Purpose::Test, 0, 18));
    std::int64_t out[3] = {};
    s.choose_sorted(n_max, 3, out);
    CHECK(out[0] == 3926742);
    CHECK(out[1] == 7998642);
    CHECK(out[2] == 8209829);
    CHECK(s.draws() == 3);
  }
}
