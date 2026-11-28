// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>

#include "pilot_smoke/smoke.hpp"

TEST_CASE("toolchain matches the spec baseline", "[pilot][smoke]") {
  CHECK(pilot_smoke::cplusplus_value() >= 202002L);  // /std:c++20 /Zc:__cplusplus
  CHECK(pilot_smoke::msc_full_ver() == 194435228);   // CH02 2.10.1 baseline toolset
}

TEST_CASE("floating-point environment follows CH02 2.10.6", "[pilot][smoke]") {
  CHECK(pilot_smoke::disable_fma3() == 0);
  // Control bits only (masks, rounding, DAZ, FTZ); the low six bits are sticky status flags.
  CHECK((pilot_smoke::mxcsr() & 0xFFC0u) == 0x1F80u);
  volatile double a = 0.1;
  volatile double b = 10.0;
  CHECK(pilot_smoke::contraction_probe(a, b) == 0.0);
}
