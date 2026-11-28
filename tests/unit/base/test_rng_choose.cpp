// SPDX-License-Identifier: MIT
// choose_sorted (CH03 3.5.3) against the literal pseudocode, on every tail store of stream.cpp: pairs on the stack
// (m <= 64), the whole tail on the stack (n - m <= 2048), the whole tail on the heap, and the ordered map. The (n, m)
// pairs are chosen so that drawn positions below m and repeated tail positions occur, which read back displaced
// entries.
#include <pharos/rng.hpp>

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/rng/key.hpp"

using sim::rng::derive_key;
using sim::rng::Purpose;
using sim::rng::Stream;

namespace {

struct Chosen {
  std::vector<std::int64_t> values;
  std::uint64_t draws;
};

// The pseudocode with the whole array a = [0, n).
Chosen choose_reference(std::uint64_t key, std::int64_t n, std::int64_t m) {
  Stream s(key);
  std::vector<std::int64_t> a(static_cast<std::size_t>(n));
  for (std::int64_t k = 0; k < n; ++k) a[static_cast<std::size_t>(k)] = k;
  for (std::int64_t i = 0; i < m; ++i) {
    const std::int64_t j = s.uniform_int(i, n - 1);
    std::swap(a[static_cast<std::size_t>(i)], a[static_cast<std::size_t>(j)]);
  }
  std::vector<std::int64_t> out(a.begin(), a.begin() + m);
  std::sort(out.begin(), out.end());
  return {out, s.draws()};
}

// The unit, with one guard cell after out[m - 1].
Chosen choose_unit(std::uint64_t key, std::int64_t n, std::int64_t m) {
  constexpr std::int64_t kGuard = -7;
  Stream s(key);
  std::vector<std::int64_t> buf(static_cast<std::size_t>(m) + 1, kGuard);
  s.choose_sorted(n, m, buf.data());
  CHECK(buf.back() == kGuard);  // nothing written past out[m - 1]
  buf.pop_back();
  return {buf, s.draws()};
}

}  // namespace

TEST_CASE("choose_sorted equals the CH03 pseudocode on every tail store", "[base][rng]") {
  struct Case {
    std::int64_t n, m;
  };
  const Case cases[] = {
      // pairs on the stack
      {1, 1}, {5, 5}, {40, 32}, {64, 64}, {69, 19}, {100, 64}, {1355, 2}, {6645, 64}, {100000, 64},
      // whole tail on the stack
      {65, 65}, {1355, 65}, {1355, 1000}, {1355, 1355}, {6645, 5000}, {65537, 65537}, {70000, 70000},
      // whole tail on the heap
      {6645, 100}, {70000, 60000}, {300000, 20000},
      // ordered map of the touched tail positions
      {100000, 5000}, {200000, 65}, {std::int64_t{1} << 20, 1000},
  };
  std::uint64_t index = 0;
  for (const Case& c : cases) {
    INFO("n = " << c.n << ", m = " << c.m);
    const std::uint64_t key = derive_key(4, 0, Purpose::Test, 300, index++);
    const Chosen want = choose_reference(key, c.n, c.m);
    const Chosen got = choose_unit(key, c.n, c.m);
    CHECK(got.values == want.values);
    CHECK(got.draws == want.draws);
  }
}

TEST_CASE("choose_sorted reference values above n = 65536", "[base][rng]") {
  // Key derive_key(1, 0, 99, 0, 19); values of the pseudocode (Python, exact integers).
  const std::uint64_t key = derive_key(1, 0, Purpose::Test, 0, 19);
  {
    const Chosen got = choose_unit(key, 70000, 60000);
    REQUIRE(got.values.size() == 60000);
    CHECK(got.values[0] == 0);
    CHECK(got.values[1] == 2);
    CHECK(got.values[2] == 3);
    CHECK(got.values.back() == 69999);
    CHECK(got.draws == 60000);
    CHECK(got.values == choose_reference(key, 70000, 60000).values);
  }
  {
    const Chosen got = choose_unit(key, 70000, 70000);
    REQUIRE(got.values.size() == 70000);
    bool identity = true;
    for (std::int64_t k = 0; k < 70000; ++k) identity = identity && got.values[static_cast<std::size_t>(k)] == k;
    CHECK(identity);
    CHECK(got.draws == 70000);
  }
  {
    const Chosen got = choose_unit(key, 100000, 5000);
    REQUIRE(got.values.size() == 5000);
    CHECK(got.values[0] == 9);
    CHECK(got.values[1] == 33);
    CHECK(got.values[2] == 63);
    CHECK(got.values.back() == 99935);
    CHECK(got.draws == 5000);
    CHECK(got.values == choose_reference(key, 100000, 5000).values);
  }
  {
    const Chosen got = choose_unit(key, 65537, 65537);
    CHECK(got.values == choose_reference(key, 65537, 65537).values);
    CHECK(got.draws == 65537);
  }
}

TEST_CASE("choose_sorted with m = 0 draws nothing and does not touch out", "[base][rng]") {
  Stream s(derive_key(1, 0, Purpose::Test, 0, 20));
  std::int64_t out[1] = {-7};
  s.choose_sorted(1355, 0, out);
  s.choose_sorted(std::int64_t{1} << 24, 0, out);
  s.choose_sorted(0, 0, nullptr);
  CHECK(out[0] == -7);
  CHECK(s.draws() == 0);
}
