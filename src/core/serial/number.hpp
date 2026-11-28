// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/serial/number.hpp (sim_serial). Number text of INF-SERIAL-v1 (CH12 12.2.2 - 12.2.4) and of RFC 8785
// JCS (CH10 10.1.9, CH12 12.7.3).
//   txt        EQ-12-001: CSV and JSON text, std::to_chars without a format argument, -0.0 written as 0
//   toml float CH12 12.2.4 / CH10 10.1.8 rule 4: txt with ".0" appended when it has neither '.' nor 'e'
//   jcs number RFC 8785 sec. 3.2.2.3 (ECMAScript Number::toString) in the four-rule form of CH10 10.1.9
// Every function takes a finite binary64. NaN and +-inf give ok = false and no text; the caller raises E-NUM
// (CH02 2.4b.4). The functions allocate nothing, so CSV writers can call them per cell.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace sim::serial {

// Longest text: 24 characters (e.g. -2.2250738585072014e-308, 0.0000012345678901234567 with sign).
inline constexpr std::size_t kNumberTextMax = 32;

struct NumberText {
  char buf[kNumberTextMax];
  std::uint8_t len;
  bool ok;  // false: the input was NaN or +-inf
  std::string_view view() const noexcept { return {buf, len}; }
};

NumberText format_txt(double x) noexcept;         // EQ-12-001
NumberText format_toml_float(double x) noexcept;  // CH12 12.2.4
NumberText format_jcs_number(double x) noexcept;  // RFC 8785 sec. 3.2.2.3

// Appending forms; false (nothing appended) for NaN and +-inf.
[[nodiscard]] bool append_txt(std::string& out, double x);
[[nodiscard]] bool append_toml_float(std::string& out, double x);
[[nodiscard]] bool append_jcs_number(std::string& out, double x);

// Integers: decimal, '-' only for negative values, no '+' or leading zeros (CH12 12.2.1, CH10 10.1.8 rule 4).
void append_int(std::string& out, std::int64_t v);
void append_uint(std::string& out, std::uint64_t v);

// Largest integer magnitude written as a JSON number (CH12 12.2.3: |v| < 2^53).
inline constexpr std::int64_t kJsonIntLimit = std::int64_t{1} << 53;

}  // namespace sim::serial
