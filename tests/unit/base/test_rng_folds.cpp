// SPDX-License-Identifier: MIT
// Regression folds of the distribution transforms (REQ-EXE-015: the pseudocode's functions and operation order;
// CH03 3.8.5 R1: identical bits with the pinned toolset). 100 000 results of one transform are folded as
// h = mix64(h ^ bits(v)), complex_normal real part then imaginary part, with key derive_key(1, 0, 99, 200 + d, 0).
// The expected folds were produced by a one-operation-per-statement reference written from the CH03 3.5.3 text and
// run in the product environment, static UCRT with _set_FMA3_enable(0) as in pilot_test_main.cpp.
// The last bits of log, cos and pow differ between environments (FMA3 on or off,
// other C run-times), so the rows that use them are hard checks only with the pinned toolset; elsewhere the
// 1e-14 rows of TV-EXE-003 apply. The rows of uniform, phase and uniform01 use exact operations only.
#include <pharos/rng.hpp>

#include <bit>
#include <cstdint>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#if defined(_MSC_VER) && defined(_M_X64)
#include <math.h>  // _get_FMA3_enable (x64 UCRT)
#endif

#include "core/rng/key.hpp"

namespace {

#if defined(_MSC_FULL_VER) && _MSC_FULL_VER == 194435228 && defined(_M_X64) && !defined(_DLL)
constexpr bool kPinnedToolset = true;  // MSVC 19.44.35228 with the static UCRT
#else
constexpr bool kPinnedToolset = false;
#endif

constexpr int kSamples = 100000;

struct Folded {
  std::uint64_t fold;
  std::uint64_t draws;
};

// Row d of the fold table: the transform and the key both follow from d.
Folded fold_row(int d) {
  sim::rng::Stream s(sim::rng::derive_key(1, 0, sim::rng::Purpose::Test, 200 + static_cast<std::uint64_t>(d), 0));
  std::uint64_t h = 0;
  const auto add = [&h](double v) { h = sim::rng::mix64(h ^ std::bit_cast<std::uint64_t>(v)); };
  for (int i = 0; i < kSamples; ++i) {
    switch (d) {
      case 1: add(s.normal()); break;
      case 2: add(s.exponential()); break;
      case 3: add(s.gamma(2.0)); break;
      case 4: add(s.gamma(0.5)); break;
      case 5: add(s.gamma(3.7)); break;
      case 6: add(s.gamma(0.3)); break;
      case 7: {
        const std::pair<double, double> z = s.complex_normal();
        add(z.first);
        add(z.second);
        break;
      }
      case 8: add(s.uniform(-2.0, 3.0)); break;
      case 9: add(s.phase()); break;
      case 10: add(s.uniform01()); break;
      default: FAIL("no fold row " << d);
    }
  }
  return {h, s.draws()};
}

}  // namespace

TEST_CASE("fold regression of uniform(a, b), phase and uniform01 (any IEEE 754 platform)", "[base][rng]") {
  struct Row {
    int d;
    std::uint64_t fold;
  };
  const Row rows[] = {
      {8, 0x7ecc8258e7021503ull},
      {9, 0x1dbb68b5511e68a9ull},
      {10, 0x6c530e3fe716ceb1ull},
  };
  for (const Row& r : rows) {
    INFO("row d = " << r.d);
    const Folded got = fold_row(r.d);
    CHECK(got.fold == r.fold);
    CHECK(got.draws == 100000);
  }
}

TEST_CASE("fold regression of normal, exponential, gamma and complex_normal (product environment)", "[base][rng]") {
  struct Row {
    int d;
    std::uint64_t fold;
    std::uint64_t draws;
    bool draws_fixed;  // true when the count does not depend on an acceptance decision
  };
  const Row rows[] = {
      {1, 0x91560ac90786933eull, 200000, true},   // normal
      {2, 0xfdb1105e3c79c70cull, 100000, true},   // exponential
      {3, 0x8cb80ffea5f4f1e5ull, 305703, false},  // gamma(2.0)
      {4, 0x2852b98ab0b5bfaaull, 408018, false},  // gamma(0.5)
      {5, 0x225ec8ebce6edcb7ull, 302679, false},  // gamma(3.7)
      {6, 0x6b0bf6a0004fb5c2ull, 409919, false},  // gamma(0.3)
      {7, 0x6e5dfa907af201a6ull, 400000, true},   // complex_normal
  };
  if constexpr (kPinnedToolset) {
#if defined(_MSC_VER) && defined(_M_X64)
    CHECK(_get_FMA3_enable() == 0);  // the test main must set the product environment
#endif
  } else {
    WARN("not the pinned toolset: only the draw counts of normal, exponential and complex_normal are checked");
  }
  for (const Row& r : rows) {
    INFO("row d = " << r.d);
    const Folded got = fold_row(r.d);
    if constexpr (kPinnedToolset) {
      CHECK(got.fold == r.fold);
      CHECK(got.draws == r.draws);
    } else {
      if (r.draws_fixed) CHECK(got.draws == r.draws);
    }
  }
}
