// SPDX-License-Identifier: MIT
// Input fields of CH13 13.2.2 and 13.4.5: the int64 field, the float64 field and the unit input of integer-us keys
// (EQ-13-023). The fields only convert; range checks belong to the validation (CH10), whose result is the verdict
// source (13.2.2). Every parser takes the whole field text and never trims it.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace sim::gui::display {

enum class InputError : std::uint8_t {
  NONE,
  EMPTY,         // nothing typed
  SYNTAX,        // not the field grammar (blanks, '+', trailing characters, unknown unit, inf/nan spelling)
  INTEGER_ONLY,  // a fraction or an exponent where only an integer is accepted ("us" unit, no unit, int64 field)
  OUT_OF_RANGE,  // the integer result is outside int64
  TOO_LARGE,     // float64 overflow (1e400)
  TOO_SMALL,     // a nonzero decimal value that rounds to zero in binary64 (1e-400)
  NOT_FINITE,    // the text reads as inf or nan
};

std::string_view to_token(InputError e) noexcept;
// String-table key of the message shown next to the field (src/gui/strings/en_display.toml).
std::string_view input_error_key(InputError e) noexcept;

struct IntInput {
  bool ok = false;
  std::int64_t value = 0;
  InputError error = InputError::EMPTY;
};

struct FloatInput {
  bool ok = false;
  double value = 0.0;
  InputError error = InputError::EMPTY;
};

// 13.2.2 int64 field: a decimal integer -?[0-9]+ that consumes the whole string; blanks, '+' and values outside
// int64 are rejected. Leading zeros are accepted (the grammar is [0-9]+).
IntInput parse_int_field(std::string_view text);

// EQ-13-023, the field of an integer-us key (_us):
//   "<int> us", "<int> µs", "<int> μs", "<int>"  -> the integer
//   "<number> s"                                           -> rnd(x * 10^6)
//   "<number> ms"                                          -> rnd(x * 10^3)
// <int> = -?[0-9]+, <number> = -?[0-9]+(\.[0-9]+)?([eE][+-]?[0-9]+)?. Zero or more spaces (U+0020) between number
// and unit; no blank before or after, no '+'. x is the exact decimal rational, rnd is the nearest integer with 0.5
// away from zero, computed without binary64. A result outside int64 is rejected. Spaces are U+0020 only; a tab is a
// syntax error (13.4.5).
IntInput parse_us_input(std::string_view text);

// 13.2.2 float64 field: std::from_chars(general) that consumes the whole string with ec == errc{}, a finite result,
// and a nonzero result whenever the decimal value is nonzero. So blanks, '+', inf/nan, overflow (1e400) and
// underflow to zero (1e-400) are rejected and a nonzero subnormal (4e-324) is accepted.
FloatInput parse_float_field(std::string_view text);

// Display of a float64 field value: the shortest round-trip TOML text (CH10 10.1.8 real rule, CH12 12.2.4).
std::string float_field_text(double x);
// 13.2.2 int64 display "integer as it is, with the seconds form next to it" for _us keys: txt_s of the value (s).
std::string us_field_seconds(std::int64_t t_us);

}  // namespace sim::gui::display
