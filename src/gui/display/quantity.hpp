// SPDX-License-Identifier: MIT
// Quantity kinds of the CH13 13.4.4 number-display table. A kind fixes the screen unit, the digits and the function
// that makes the screen text; the exact copy of a record value never depends on it (it is the CSV text).
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <cstdint>
#include <string_view>

namespace sim::gui::display {

enum class Quantity : std::uint8_t {
  TIME,         // Time (int64 us): s, 6 decimals, EQ-13-020 (exact integer arithmetic)
  DURATION,     // delay, interval, slack (int64 us): ms, 3 decimals, ms form of EQ-13-020
  RANGE,        // distance, slant range (m): km, 3 decimals
  POSITION,     // ENU position (m): m, 1 decimal. SPEC-GAP: also used for metre-valued errors and standard deviations
  ANGLE,        // B, E, pointing (rad): deg, 3 decimals after x / K_d2r
  BEAMWIDTHS,   // beamwidth multiple (normalised pointing error): 3 decimals
  SPEED,        // speed, velocity (m/s): 1 decimal
  ACCEL,        // acceleration (m/s^2): 2 decimals
  DETSTAT,      // detection statistic Re, Z (linear, noise included): dB, 2 decimals, EQ-13-022
  DECIBEL,      // a value already in dB. SPEC-GAP: not a row of the table; 2 decimals as the _DB summary suffix
  PROBABILITY,  // p_exist, P_D estimate, mode probability: EQ-13-021
  RATIO,        // occupancy, U_nom: 4 decimals
  COVARIANCE,   // covariance element (unit^2): 3 significant digits, scientific 2
  COUNT,        // count, ID: decimal integer, no grouping
  FLAG,         // bool column: 0 or 1 as in the CSV
  TOKEN,        // enum or string column: the token itself
  PLAIN,        // SPEC-GAP: a value no table row covers (RCS, energy, NIS, monopulse ratio, ...): general, 4 digits
};

std::string_view to_token(Quantity q) noexcept;

// Unit written next to the screen number or in the column head (13.4.4: a number is never shown without its unit).
// Kinds with a fixed screen unit return it; the others return record_unit, the CH12 schema unit of the column.
std::string_view display_unit(Quantity q, std::string_view record_unit) noexcept;

}  // namespace sim::gui::display
