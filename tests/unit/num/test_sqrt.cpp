// SPDX-License-Identifier: MIT
// TV-EXE-015 (CH03 3.10.5, 3.7.2): std::sqrt is correctly rounded in this build. If it is not, the spec
// treats std::sqrt as an approximate function (3.7.2).
#include <cmath>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "num_test_util.hpp"

using numtest::bits;

TEST_CASE("TV-EXE-015 std::sqrt correct rounding, bit exact", "[num][TV-EXE-015]") {
  struct Row {
    double x;
    double r;
  };
  const Row rows[] = {
      {0x1.0000000000000p+1, 0x1.6a09e667f3bcdp+0},
      {0x1.999999999999ap-4, 0x1.43d136248490fp-2},
      {0x1.34a456d5cfaadp+10, 0x1.191761cc918f0p+5},
      {0x0.0000000000001p-1022, 0x1.0000000000000p-537},
      {0x1.fffffffffffffp+1023, 0x1.fffffffffffffp+511},
      {0x1.fffffffffffffp-1, 0x1.fffffffffffffp-1},
  };
  for (const Row& row : rows) {
    // volatile: evaluate at run time with the build's sqrt, not only by compile-time folding (CH03 U-3)
    volatile double vx = row.x;
    const double x = vx;
    INFO("x = " << x);
    CHECK(bits(std::sqrt(x)) == bits(row.r));
    CHECK(bits(std::sqrt(row.x)) == bits(row.r));
  }
}
