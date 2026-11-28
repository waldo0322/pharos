// SPDX-License-Identifier: MIT
// INF-CONST-v1 (CH00 0.8a) and the binary64 constants of CH03 3.7.2. The spec's own test of
// INF-CONST-v1 is CH04 TV-GEO-002 (geo unit); these cases check the table values and the stated
// properties of the hexadecimal constants.
#include "core/constants.hpp"  // first: the header must be self-contained

#include <bit>
#include <cmath>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <pharos/types.hpp>

namespace c = sim::constants;

namespace {

std::uint64_t bits(double x) { return std::bit_cast<std::uint64_t>(x); }

double run_time(double x) {  // keeps a value out of constant folding
  volatile double v = x;
  return v;
}

}  // namespace

TEST_CASE("INF-CONST-v1 table values (CH00 0.8a)", "[base][const]") {
  CHECK(bits(c::c_mps) == bits(299792458.0));
  CHECK(bits(c::g0_mps2) == bits(9.80665));
  CHECK(bits(c::wgs84::a_m) == bits(6378137.0));
  CHECK(bits(c::wgs84::inv_f) == bits(298.257223563));
}

TEST_CASE("CH00 0.8a [INFO] distances of waveform 8 with c", "[base][const][record]") {
  // tau_e = 93.6 us, t_d = 1000 us; the spec rounds to 0.1 m.
  const double tau_e_s = 93.6e-6;
  const double t_d_s = sim::to_seconds(1000);
  CHECK(std::fabs(c::c_mps * tau_e_s / 2.0 - 14030.3) < 0.05);
  CHECK(std::fabs((t_d_s - tau_e_s) * c::c_mps / 2.0 - 135865.9) < 0.05);
  CHECK(std::fabs(c::c_mps * t_d_s / 2.0 - 149896.2) < 0.05);
}

TEST_CASE("CH03 3.7.2 hexadecimal constants match their decimal column", "[base][const]") {
  CHECK(bits(c::PI) == bits(3.141592653589793));
  CHECK(bits(c::TWO_PI) == bits(6.283185307179586));
  CHECK(bits(c::INV_SQRT2) == bits(0.7071067811865476));
  CHECK(bits(c::LN_2PI) == bits(1.8378770664093456));
  CHECK(bits(c::TWO_M53) == bits(1.1102230246251565e-16));
  CHECK(bits(c::GOLDEN_C) == bits(0.3819660112501051));
  CHECK(bits(c::SQRT_EPS) == bits(1.4901161193847656e-08));
  CHECK(bits(c::THETA13) == bits(5.371920351148152));
  CHECK(bits(c::PDEST_DELTA_L) == bits(0.8211872075749082));
}

TEST_CASE("CH03 3.7.2 constants have the stated exact derivations", "[base][const]") {
  CHECK(c::TWO_PI == 2.0 * c::PI);                     // exact power-of-two scaling
  CHECK(c::TWO_M53 == std::ldexp(1.0, -53));
  CHECK(c::SQRT_EPS == std::ldexp(1.0, -26));
  CHECK(c::INV_SQRT2 == std::sqrt(run_time(0.5)));     // sqrt is an exact operation (CH03 3.7.2)
  // GOLDEN_C = fl(0.5 (3 - fl(sqrt 5))): every step is exact or correctly rounded.
  const double s5 = std::sqrt(run_time(5.0));
  CHECK(c::GOLDEN_C == 0.5 * (3.0 - s5));
  // Literals of CH03 3.5.3.
  CHECK(bits(1.0 / 3.0) == bits(0x1.5555555555555p-2));
  CHECK(bits(0.0331) == bits(0x1.0f27bb2fec56dp-5));
}

TEST_CASE("CH03 3.7.2 [D] log(2 pi) of this CRT versus LN_2PI (record, not a requirement)", "[base][const][record]") {
  // The spec only says approximate functions may differ by about 1 ulp; LN_2PI is the correctly
  // rounded value and never computed. This case records what the pinned CRT gives.
  const double l = std::log(run_time(c::TWO_PI));
  const std::int64_t ulps = static_cast<std::int64_t>(bits(l)) - static_cast<std::int64_t>(bits(c::LN_2PI));
  INFO("std::log(TWO_PI) - LN_2PI = " << ulps << " ulp");
  CHECK((ulps >= -1 && ulps <= 1));
}
