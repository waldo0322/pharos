// SPDX-License-Identifier: MIT
// INF-TIME-v1 (CH03 3.1): TV-EXE-007 and the [D] facts of CH03 3.1.2 - 3.1.3 and CH00 0.9.
#include <pharos/types.hpp>  // first: the public header must be self-contained

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "core/time.hpp"

namespace {

std::uint64_t bits(double x) { return std::bit_cast<std::uint64_t>(x); }

}  // namespace

TEST_CASE("TV-EXE-007 us to seconds (EQ-03-003), bit exact", "[base][time][TV-EXE-007]") {
  struct Row {
    sim::Time t;
    double sec;
  };
  const Row rows[] = {
      {1, 0x1.0c6f7a0b5ed8dp-20},
      {3, 0x1.92a737110e454p-19},
      {1000, 0x1.0624dd2f1a9fcp-10},
      {50000, 0x1.999999999999ap-5},
      {100000, 0x1.999999999999ap-4},
      {123456789, 0x1.edd3c07ee0b0bp+6},
      {180000000, 0x1.6800000000000p+7},
      {2251799813685247, 0x1.0c6f7a0b5ed8bp+31},
  };
  for (const Row& r : rows) {
    INFO("t = " << r.t);
    CHECK(bits(sim::to_seconds(r.t)) == bits(r.sec));
  }
  CHECK(sim::kPhysTimeMax == 2251799813685247);  // last row is 2^51 - 1
}

TEST_CASE("TV-EXE-007 seconds to us (EQ-03-004), bit exact", "[base][time][TV-EXE-007]") {
  struct Row {
    double x;
    double prod;
    sim::Time us;
    bool ok;
  };
  const Row rows[] = {
      {0.1, 0x1.86a0000000000p+16, 100000, true},
      {0.25, 0x1.e848000000000p+17, 250000, true},
      {1e-06, 0x1.0000000000000p+0, 1, true},
      {5e-07, 0x1.0000000000000p-1, 1, true},
      {1.5e-06, 0x1.8000000000000p+0, 2, true},
      {2.5e-06, 0x1.4000000000000p+1, 3, true},
      {-2.5e-06, -0x1.4000000000000p+1, -3, false},  // the helper rejects it as out of range
      {1.0000005, 0x1.e848100000001p+19, 1000001, true},
  };
  for (const Row& r : rows) {
    INFO("x = " << r.x);
    volatile double x = r.x;  // keep the product a run-time multiplication
    const double prod = x * 1e6;
    CHECK(bits(prod) == bits(r.prod));
    CHECK(std::llround(prod) == r.us);
    const sim::TimeConv c = sim::to_us(r.x);
    CHECK(c.ok == r.ok);
    CHECK(c.t_us == (r.ok ? r.us : -1));
  }
}

TEST_CASE("TV-EXE-007 integer grid (EQ-03-006), exact", "[base][time][TV-EXE-007]") {
  struct Row {
    std::int64_t t, t0, h, up, down;
  };
  const Row rows[] = {
      {0, 0, 50000, 0, 0},
      {1, 0, 50000, 50000, 0},
      {50000, 0, 50000, 50000, 50000},
      {1234567, 0, 50000, 1250000, 1200000},
      {1234567, 3000, 50000, 1253000, 1203000},
      {2999, 3000, 50000, 3000, -47000},
  };
  for (const Row& r : rows) {
    INFO("t = " << r.t << ", t0 = " << r.t0 << ", h = " << r.h);
    CHECK(sim::core::grid_ceil(r.t, r.t0, r.h) == r.up);
    CHECK(sim::core::grid_floor(r.t, r.t0, r.h) == r.down);
  }
  // The last row's floor is negative: it must fail the range check before becoming a Time (CH03 3.1.4).
  CHECK_FALSE(sim::core::time_in_range(sim::core::grid_floor(2999, 3000, 50000)));
}

TEST_CASE("to_us rejects non-finite and out-of-range inputs (CH03 3.1.2)", "[base][time]") {
  CHECK_FALSE(sim::to_us(std::nan("")).ok);
  CHECK_FALSE(sim::to_us(HUGE_VAL).ok);
  CHECK_FALSE(sim::to_us(-HUGE_VAL).ok);
  CHECK_FALSE(sim::to_us(0x1p62 / 1e6 * 2.0).ok);
  CHECK(sim::to_us(-4.9e-7).ok);  // y = -0.49 rounds to 0
  CHECK(sim::to_us(-4.9e-7).t_us == 0);
  CHECK_FALSE(sim::to_us(-5e-7).ok);  // y = -0.5 is outside (-0.5, 2^62)
  // Largest binary64 below 2^62 is 2^62 - 512; its llround stays inside [0, 2^62) (CH03 3.1.2 [D]).
  const double y_max = std::nextafter(0x1p62, 0.0);
  CHECK(y_max == 0x1p62 - 512.0);
  CHECK(std::llround(y_max) == sim::kTimeEnd - 512);
}

TEST_CASE("to_us rounds with llround and stops at the upper edge (EQ-03-004)", "[base][time]") {
  // Rows 1-2: fl(x 10^6) is an odd integer above 2^52, where floor(y + 0.5) would round y + 0.5 to even.
  // Rows 3-4: the largest x that is accepted, and the next binary64, whose product is exactly 2^62.
  struct Row {
    double x;
    double prod;
    bool ok;
    sim::Time us;
  };
  const Row rows[] = {
      {0x1.8ba7e582b06b7p+32, 0x1.7953aa5cd6873p+52, true, 6638003586689139},
      {0x1.416d72d16d53ap+32, 0x1.328984d3c1a71p+52, true, 5392659153427057},
      {0x1.0c6f7a0b5ed8cp+42, 0x1.ffffffffffffep+61, true, 4611686018427386880},
      {0x1.0c6f7a0b5ed8dp+42, 0x1p+62, false, -1},
  };
  for (const Row& r : rows) {
    INFO("x = " << r.x);
    volatile double x = r.x;  // keep the product a run-time multiplication
    CHECK(bits(x * 1e6) == bits(r.prod));
    const sim::TimeConv c = sim::to_us(r.x);
    CHECK(c.ok == r.ok);
    CHECK(c.t_us == r.us);
  }
}

TEST_CASE("time_add and time_mul report overflow as a status value (CH03 3.1.1, CH02 2.4b.4)", "[base][time]") {
  using sim::core::kTimeOverflow;
  using sim::core::time_add;
  using sim::core::time_mul;
  const sim::Time end = sim::kTimeEnd;
  CHECK(time_add(0, 0) == 0);
  CHECK(time_add(50000, 1000) == 51000);
  CHECK(time_add(end - 2, 1) == end - 1);
  CHECK(time_add(end - 1, 1) == kTimeOverflow);  // the TST-EXE-002 injection (2^62 - 1, 1)
  CHECK(time_add(end - 1, end - 1) == kTimeOverflow);
  CHECK(time_add(-1, 5) == kTimeOverflow);       // kNoTime is not a time
  CHECK(time_add(end, 0) == kTimeOverflow);
  const sim::Time f_end = sim::Time{1} << 31;
  CHECK(time_mul(3, 1000) == 3000);
  CHECK(time_mul(f_end - 1, f_end - 1) == (f_end - 1) * (f_end - 1));
  CHECK(time_mul(f_end, 1) == kTimeOverflow);
  CHECK(time_mul(1, f_end) == kTimeOverflow);
  CHECK(time_mul(-1, 1) == kTimeOverflow);
  CHECK(time_mul(0, 5) == 0);
  CHECK(time_mul(5, 0) == 0);
  CHECK(time_mul(0, 0) == 0);
  CHECK_FALSE(sim::core::time_in_range(kTimeOverflow));
  static_assert(time_add(1, 2) == 3);
}

TEST_CASE("grid functions take negative arguments (EQ-03-006, CH03 3.1.4)", "[base][time]") {
  // Values of EQ-03-006 in exact integer arithmetic.
  struct Row {
    std::int64_t t, t0, h, up, down;
  };
  const std::int64_t big = sim::kTimeEnd - 1;  // 2^62 - 1
  const Row rows[] = {
      {-1, 0, 50000, 0, -50000},
      {-50000, 0, 50000, -50000, -50000},
      {-50001, 0, 50000, -50000, -100000},
      {10, -50000, 50000, 50000, 0},
      {0, -1, 50000, 49999, -1},
      {-7, 3, 5, -7, -7},
      {-1, 0, 10, 0, -10},
      {-big, big, big, -big, -big},
      {big, -big, big, big, big},
  };
  for (const Row& r : rows) {
    INFO("t = " << r.t << ", t0 = " << r.t0 << ", h = " << r.h);
    CHECK(sim::core::grid_ceil(r.t, r.t0, r.h) == r.up);
    CHECK(sim::core::grid_floor(r.t, r.t0, r.h) == r.down);
  }
  static_assert(sim::core::grid_floor(-1, 0, 50000) == -50000);
  static_assert(sim::core::grid_ceil(10, -50000, 50000) == 50000);
}

TEST_CASE("grid functions reject arguments outside their domain", "[base][time]") {
  using sim::core::grid_ceil;
  using sim::core::grid_floor;
  using sim::core::kGridInvalid;
  const std::int64_t end = sim::kTimeEnd;
  CHECK(grid_ceil(5, 0, 0) == kGridInvalid);
  CHECK(grid_floor(5, 0, -1) == kGridInvalid);
  CHECK(grid_ceil(5, 0, end) == kGridInvalid);  // h < 2^62
  CHECK(grid_floor(5, 0, end) == kGridInvalid);
  CHECK(grid_floor(0, end, 10) == kGridInvalid);
  CHECK(grid_ceil(0, -end, 10) == kGridInvalid);
  CHECK(grid_ceil(end, 0, 10) == kGridInvalid);
  CHECK(grid_floor(-end, 0, 10) == kGridInvalid);
  CHECK_FALSE(sim::core::time_in_range(kGridInvalid));
  // Extremes of the domain stay inside int64.
  const std::int64_t big = end - 1;
  CHECK(grid_ceil(big, 0, big) == big);
  CHECK(grid_floor(0, big, big) == 0);
  CHECK(grid_ceil(1, big, big) == big);
  CHECK(grid_floor(1, big, big) == 0);
  CHECK(grid_ceil(-big, -big + 1, big) == -big + 1);
  CHECK(grid_floor(big, big - 1, big) == big - 1);
}

TEST_CASE("floor_div and ceil_div: mathematical rounding, kGridInvalid for den < 1", "[base][time]") {
  using sim::core::ceil_div;
  using sim::core::floor_div;
  using sim::core::kGridInvalid;
  CHECK(floor_div(7, 2) == 3);
  CHECK(ceil_div(7, 2) == 4);
  CHECK(floor_div(-7, 2) == -4);
  CHECK(ceil_div(-7, 2) == -3);
  CHECK(floor_div(-8, 2) == -4);
  CHECK(ceil_div(-8, 2) == -4);
  CHECK(floor_div(0, 5) == 0);
  CHECK(ceil_div(0, 5) == 0);
  const std::int64_t min64 = std::numeric_limits<std::int64_t>::min();
  const std::int64_t max64 = std::numeric_limits<std::int64_t>::max();
  CHECK(floor_div(max64, 1) == max64);
  CHECK(ceil_div(max64, max64) == 1);
  CHECK(floor_div(min64 + 1, max64) == -1);
  CHECK(floor_div(7, 0) == kGridInvalid);
  CHECK(ceil_div(7, 0) == kGridInvalid);
  CHECK(floor_div(7, -1) == kGridInvalid);
  CHECK(ceil_div(7, -2) == kGridInvalid);
  CHECK(floor_div(min64, -1) == kGridInvalid);  // would overflow
  static_assert(floor_div(1, 0) == kGridInvalid);
}

TEST_CASE("CH03 3.1.2 record: division and multiplication differ on 1 452 029 of 1..5e6", "[base][time][record]") {
  std::int64_t differ_all = 0;
  std::int64_t differ_hi = 0;
  volatile double inv = 1e-6;
  for (std::int64_t t = 1; t <= 5000000; ++t) {
    const double x = static_cast<double>(t);
    const bool d = (x / 1e6) != (x * inv);
    differ_all += d ? 1 : 0;
    if (t >= 1000000) differ_hi += d ? 1 : 0;
  }
  CHECK(differ_all == 1452029);
  CHECK(differ_hi == 1146351);
  // Example of CH03 3.1.2: t = 50 000.
  volatile double t50k = 50000.0;
  CHECK(bits(t50k / 1e6) == bits(0x1.999999999999ap-5));
  CHECK(bits(t50k * inv) == bits(0x1.9999999999999p-5));
}

TEST_CASE("CH03 3.1.3 record: round trip us(sec(t)) = t (EQ-03-007)", "[base][time][record]") {
  for (sim::Time t = 0; t <= 2000000; ++t) {
    const sim::TimeConv c = sim::to_us(sim::to_seconds(t));
    if (!(c.ok && c.t_us == t)) {
      FAIL("round trip failed at t = " << t);
    }
  }
  const sim::TimeConv top = sim::to_us(sim::to_seconds(sim::kPhysTimeMax));
  CHECK(top.ok);
  CHECK(top.t_us == sim::kPhysTimeMax);
  // First failure example of the bit-length-52 sample.
  const sim::Time t52 = 4424135411133143;
  const sim::TimeConv c52 = sim::to_us(sim::to_seconds(t52));
  CHECK(c52.ok);
  CHECK(c52.t_us == 4424135411133144);
}
