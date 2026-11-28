// SPDX-License-Identifier: MIT
// src/core/constants.hpp (sim_base, internal). The only place where physical and numerical constants
// are written as values (CH00 0.8a INF-CONST-v1, CH03 3.7.2, REQ-EXE-023).
#pragma once

namespace sim::constants {

// INF-CONST-v1 (CH00 0.8a), variant STANDARD: internal constants (layer INTERNAL), not configuration keys.
// SPEC-GAP: CH00 0.8a calls the names "const.*" the code names of the constants but gives no C++ spelling
// ("const" is a keyword and "." is not an identifier character). Mapping used here: const.<a>.<b> ->
// sim::constants::<a>::<b>.
inline constexpr double c_mps = 299792458.0;   // const.c_mps, c, m/s (SI defining value)
inline constexpr double g0_mps2 = 9.80665;     // const.g0_mps2, g0, m/s^2 (defining value)

namespace wgs84 {
inline constexpr double a_m = 6378137.0;             // const.wgs84.a_m, semi-major axis, m
inline constexpr double inv_f = 298.257223563;       // const.wgs84.inv_f, 1/f
}  // namespace wgs84

// Constants that would need a transcendental function, as hexadecimal binary64 literals (CH03 3.7.2).
// The names are the ones of the CH03 3.7.2 table.
inline constexpr double PI = 0x1.921fb54442d18p+1;         // 3.141592653589793
inline constexpr double TWO_PI = 0x1.921fb54442d18p+2;     // 6.283185307179586
inline constexpr double INV_SQRT2 = 0x1.6a09e667f3bcdp-1;  // 0.7071067811865476
inline constexpr double LN_2PI = 0x1.d67f1c864beb5p+0;     // 1.8378770664093456 (correctly rounded)
inline constexpr double TWO_M53 = 0x1p-53;                 // 1.1102230246251565e-16
inline constexpr double GOLDEN_C = 0x1.8722191a02d60p-2;   // 0.3819660112501051 = fl(0.5 (3 - fl(sqrt 5)))
inline constexpr double SQRT_EPS = 0x1p-26;                // 1.4901161193847656e-08
inline constexpr double THETA13 = 0x1.57cd8b04397b4p+2;    // 5.371920351148152 (num.expm.theta13, CH03 3.10)
// 0.8211872075749082: the binary64 value nearest to (1/2) F^-1_{chi^2_1}(0.8), with 0.8 = 2c - 1 at
// c = track_mgmt.pdest.conf_one_sided = 0.90; the profile lower-limit threshold delta of CH03 3.10.7 (CH07 EQ-07-052).
inline constexpr double PDEST_DELTA_L = 0x1.a472a650db07dp-1;

// Literals other chapters need, kept here because they would need a transcendental function (CH03 REQ-EXE-023).
// CH06 6.2: Omega_0 of MDL-RAD-LINK-v1:PUBLISHED, 10^25.76 correctly rounded (5.754399e25 m^2 s^-1, 257.6 dB).
inline constexpr double OMEGA0_PUBLISHED = 0x1.7ccb513534a81p+85;
// CH06 6.4.6 (EQ-06-087): K_GAUSS = 40 ln2 / ln10 = 12.041199826559248, the binary64 value nearest to it.
inline constexpr double K_GAUSS = 0x1.8151824c7587fp+3;
// ln 2 correctly rounded (0.6931471805599453), the exponent factor of CH06 EQ-06-024.
// SPEC-GAP: CH06 6.4.6 gives no literal for it.
inline constexpr double LN_2 = 0x1.62e42fefa39efp-1;
// CH07 7.9.3 (EQ-07-050): ln 10^-18 correctly rounded (-41.44653167389282; also the binary64 of ln(fl(1e-18))), the
// log of the stop ratio of the mixture series, compared in the log domain (CH03 3.7.2 table).
inline constexpr double PDEST_LN_MIX_TAIL = -0x1.4b927f32bffb8p+5;

// Internal constants (layer INTERNAL, not configuration keys) that units of different libraries read and that cannot
// include each other's headers (CH02 2.1.3), defined once here. The values are the ones of the chapters' internal
// constant tables; the units keep their local names as aliases.
inline constexpr double R_MIN_M = 1.0;                  // geo.num.r_min_m, r_min of EQ-04-009 (CH04 MDL-GEO-FRAMES-v1, 4.4.5)
inline constexpr double EXIST_P_CLAMP = 1.0e-12;        // track_mgmt.exist.p_clamp, epsilon_p of EQ-07-045 (CH07 7.8.4)
inline constexpr double AIRCRAFT_MIN_SPEED_MPS = 50.0;  // target_model.aircraft.min_speed_mps, v_min (CH05 5.2.9)

// Constants derived from the ones above by exact operations only (CH03 3.7.2), so that compile-time
// evaluation gives the bits of a run-time evaluation.
// CH04 EQ-04-012: K_d2r = pi_d / 180, one binary64 division (0.017453292519943295); every deg -> rad
// conversion multiplies by it.
inline constexpr double K_D2R = PI / 180.0;

// CH04 EQ-04-001 (4.1.2): f = 1 / inv_f, e2 = f (2 - f), b = a (1 - f); e2 = 0.0066943799901413165,
// b = 6356752.314245179 m. Defined once here from the INF-CONST-v1 values by exact operations only.
namespace wgs84 {
inline constexpr double f = 1.0 / inv_f;         // flattening
inline constexpr double e2 = f * (2.0 - f);      // first eccentricity squared
inline constexpr double b_m = a_m * (1.0 - f);   // semi-minor axis, m
}  // namespace wgs84

}  // namespace sim::constants
