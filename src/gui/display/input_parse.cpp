// SPDX-License-Identifier: MIT
#include "gui/display/input_parse.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <limits>
#include <system_error>

#include "core/serial/number.hpp"
#include "gui/display/number_text.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::display {

namespace {

bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

IntInput int_ok(std::int64_t v) noexcept { return {true, v, InputError::NONE}; }
IntInput int_fail(InputError e) noexcept { return {false, 0, e}; }
FloatInput float_fail(InputError e) noexcept { return {false, 0.0, e}; }

// Magnitude limit of an int64 result: 2^63 - 1, or 2^63 for a negative result.
constexpr std::uint64_t kPosLimit = 0x7FFFFFFFFFFFFFFFull;
constexpr std::uint64_t kNegLimit = 0x8000000000000000ull;

IntInput signed_result(bool negative, std::uint64_t mag) noexcept {
  if (mag > (negative ? kNegLimit : kPosLimit)) return int_fail(InputError::OUT_OF_RANGE);
  if (!negative) return int_ok(static_cast<std::int64_t>(mag));
  return int_ok(mag == kNegLimit ? std::numeric_limits<std::int64_t>::min() : -static_cast<std::int64_t>(mag));
}

// Pieces of <number> = -?[0-9]+(\.[0-9]+)?([eE][+-]?[0-9]+)? at the start of text.
struct NumberParts {
  bool negative = false;
  std::string_view int_digits;
  std::string_view frac_digits;
  bool has_fraction = false;
  bool has_exponent = false;
  std::int64_t exponent = 0;  // saturated at +-kExpClamp
  std::size_t length = 0;     // characters consumed
};

// Any exponent beyond this magnitude already decides the result (out of range, or 0), so larger ones are clamped
// before scaling: "1e400 s" is rejected without building a 400-digit number.
constexpr std::int64_t kExpClamp = 100000;

bool scan_number(std::string_view t, NumberParts* n) noexcept {
  std::size_t i = 0;
  if (i < t.size() && t[i] == '-') {
    n->negative = true;
    ++i;
  }
  const std::size_t i0 = i;
  while (i < t.size() && is_digit(t[i])) ++i;
  if (i == i0) return false;
  n->int_digits = t.substr(i0, i - i0);
  if (i < t.size() && t[i] == '.') {
    const std::size_t f0 = ++i;
    while (i < t.size() && is_digit(t[i])) ++i;
    if (i == f0) return false;
    n->frac_digits = t.substr(f0, i - f0);
    n->has_fraction = true;
  }
  if (i < t.size() && (t[i] == 'e' || t[i] == 'E')) {
    ++i;
    bool eneg = false;
    if (i < t.size() && (t[i] == '+' || t[i] == '-')) {
      eneg = t[i] == '-';
      ++i;
    }
    const std::size_t e0 = i;
    std::int64_t e = 0;
    while (i < t.size() && is_digit(t[i])) {
      if (e < kExpClamp) e = e * 10 + (t[i] - '0');
      ++i;
    }
    if (i == e0) return false;
    if (e > kExpClamp) e = kExpClamp;
    n->exponent = eneg ? -e : e;
    n->has_exponent = true;
  }
  n->length = i;
  return true;
}

// rnd(D * 10^p), D the decimal digit string (leading zeros allowed), half away from zero on the magnitude.
IntInput round_scaled(bool negative, std::string_view digits, std::int64_t p) noexcept {
  std::size_t first = 0;
  while (first < digits.size() && digits[first] == '0') ++first;
  digits.remove_prefix(first);
  if (digits.empty()) return int_ok(0);
  const std::int64_t n = static_cast<std::int64_t>(digits.size());
  if (n + p > 19) return int_fail(InputError::OUT_OF_RANGE);  // |x| >= 10^19 > 2^63
  // Integer part: the first n + p digits (followed by p zeros when p > 0); the next digit decides the rounding.
  const std::int64_t n_int = n + p;
  std::uint64_t mag = 0;
  for (std::int64_t k = 0; k < n_int; ++k) {
    const std::uint64_t d = k < n ? static_cast<std::uint64_t>(digits[static_cast<std::size_t>(k)] - '0') : 0u;
    mag = mag * 10u + d;  // at most 19 digits: below 10^19 < 2^64, no wrap
  }
  bool round_up = false;
  if (n_int >= 0 && n_int < n) {
    round_up = digits[static_cast<std::size_t>(n_int)] >= '5';  // fraction >= 0.5 iff its first digit >= 5
  }
  if (round_up) ++mag;  // mag < 10^19 here, so no wrap
  return signed_result(negative, mag);
}

bool mantissa_nonzero(std::string_view text) noexcept {
  for (char c : text) {
    if (c == 'e' || c == 'E') break;
    if (c >= '1' && c <= '9') return true;
  }
  return false;
}

// Decimal exponent of the leading nonzero digit of a from_chars "general" text (no sign, no blanks): the
// position of the first nonzero mantissa digit relative to the decimal point, plus the exponent. Only its sign
// is used, to tell overflow from underflow when from_chars reports result_out_of_range.
std::int64_t leading_decade(std::string_view text) noexcept {
  std::size_t i = (!text.empty() && text[0] == '-') ? 1 : 0;
  std::int64_t int_len = 0;
  std::int64_t lead_zero_frac = 0;
  bool seen_nonzero = false;
  bool in_frac = false;
  for (; i < text.size(); ++i) {
    const char c = text[i];
    if (c == '.') {
      in_frac = true;
      continue;
    }
    if (!is_digit(c)) break;
    if (!in_frac) {
      if (seen_nonzero || c != '0') {
        seen_nonzero = true;
        ++int_len;
      }
    } else if (!seen_nonzero) {
      if (c == '0') {
        ++lead_zero_frac;
      } else {
        seen_nonzero = true;
      }
    }
  }
  std::int64_t e = 0;
  if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
    ++i;
    bool neg = false;
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) neg = text[i++] == '-';
    for (; i < text.size() && is_digit(text[i]); ++i) {
      if (e < kExpClamp) e = e * 10 + (text[i] - '0');
    }
    if (neg) e = -e;
  }
  return (int_len > 0 ? int_len : -lead_zero_frac) + e;
}

}  // namespace

std::string_view to_token(InputError e) noexcept {
  switch (e) {
    case InputError::NONE: return "NONE";
    case InputError::EMPTY: return "EMPTY";
    case InputError::SYNTAX: return "SYNTAX";
    case InputError::INTEGER_ONLY: return "INTEGER_ONLY";
    case InputError::OUT_OF_RANGE: return "OUT_OF_RANGE";
    case InputError::TOO_LARGE: return "TOO_LARGE";
    case InputError::TOO_SMALL: return "TOO_SMALL";
    case InputError::NOT_FINITE: return "NOT_FINITE";
  }
  return "SYNTAX";
}

std::string_view input_error_key(InputError e) noexcept {
  switch (e) {
    case InputError::NONE: return {};
    case InputError::EMPTY: return K("display.input.empty");
    case InputError::SYNTAX: return K("display.input.syntax");
    case InputError::INTEGER_ONLY: return K("display.input.integer_only");
    case InputError::OUT_OF_RANGE: return K("display.input.out_of_range");
    case InputError::TOO_LARGE: return K("display.input.too_large");
    case InputError::TOO_SMALL: return K("display.input.too_small");
    case InputError::NOT_FINITE: return K("display.input.not_finite");
  }
  return K("display.input.syntax");
}

IntInput parse_int_field(std::string_view text) {
  if (text.empty()) return int_fail(InputError::EMPTY);
  NumberParts n;
  if (!scan_number(text, &n)) return int_fail(InputError::SYNTAX);
  if (n.length != text.size()) return int_fail(InputError::SYNTAX);
  if (n.has_fraction || n.has_exponent) return int_fail(InputError::INTEGER_ONLY);
  return round_scaled(n.negative, n.int_digits, 0);
}

IntInput parse_us_input(std::string_view text) {
  if (text.empty()) return int_fail(InputError::EMPTY);
  NumberParts n;
  if (!scan_number(text, &n)) return int_fail(InputError::SYNTAX);
  std::string_view rest = text.substr(n.length);
  while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
  std::int64_t scale = -1;  // -1: integer units (us, micro sign, none)
  if (rest.empty() || rest == "us" || rest == "\xC2\xB5s" || rest == "\xCE\xBCs") {
    scale = -1;
  } else if (rest == "s") {
    scale = 6;
  } else if (rest == "ms") {
    scale = 3;
  } else {
    return int_fail(InputError::SYNTAX);
  }
  if (rest.empty() && n.length != text.size()) return int_fail(InputError::SYNTAX);  // trailing blanks
  if (scale < 0) {
    if (n.has_fraction || n.has_exponent) return int_fail(InputError::INTEGER_ONLY);
    return round_scaled(n.negative, n.int_digits, 0);
  }
  // x * 10^scale = D * 10^(exponent - |frac| + scale), D = int digits followed by fraction digits.
  std::string digits(n.int_digits);
  digits += n.frac_digits;
  const std::int64_t p = n.exponent - static_cast<std::int64_t>(n.frac_digits.size()) + scale;
  return round_scaled(n.negative, digits, p);
}

FloatInput parse_float_field(std::string_view text) {
  if (text.empty()) return float_fail(InputError::EMPTY);
  double v = 0.0;
  const char* const first = text.data();
  const char* const last = text.data() + text.size();
  const std::from_chars_result r = std::from_chars(first, last, v, std::chars_format::general);
  if (r.ec == std::errc::invalid_argument || r.ptr != last) return float_fail(InputError::SYNTAX);
  if (r.ec == std::errc::result_out_of_range) {
    return float_fail(leading_decade(text) > 0 ? InputError::TOO_LARGE : InputError::TOO_SMALL);
  }
  if (r.ec != std::errc{}) return float_fail(InputError::SYNTAX);
  if (!std::isfinite(v)) return float_fail(InputError::NOT_FINITE);
  if (v == 0.0 && mantissa_nonzero(text)) return float_fail(InputError::TOO_SMALL);
  return {true, v, InputError::NONE};
}

std::string float_field_text(double x) {
  const serial::NumberText t = serial::format_toml_float(x);
  return t.ok ? std::string(t.view()) : std::string();
}

std::string us_field_seconds(std::int64_t t_us) { return txt_s(t_us); }

}  // namespace sim::gui::display
