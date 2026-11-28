// SPDX-License-Identifier: MIT
// Number text of CH13 13.4.4: the screen strings of every number (EQ-13-020 to EQ-13-022, the quantity table, the
// summary.csv suffix rule), the exact copy of display-only values, and the fitting of a string into a table cell.
//
// Rules shared by every function here:
// - Fixed-digit strings come from std::to_chars(fixed | scientific | general, p) on the binary64 value, correctly
//   rounded from its exact value (13.005 -> "13.01" at 2 decimals). Decimal point '.', ASCII '-', no digit grouping.
// - A rounded string whose digits are all 0 loses its sign ("-0.000" -> "0.000", -0.0 -> "0.0").
// - NaN and +-inf give the empty string: an empty record cell stays empty on screen, never 0 (13.4.4).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "gui/display/quantity.hpp"
#include "gui/model/display_text.hpp"

namespace sim::gui::display {

std::string fixed_text(double x, int decimals);
std::string scientific_text(double x, int decimals);
std::string general_text(double x, int precision);

// EQ-13-020: txt_s(t) = sgn(t) floor(|t| / 10^6) "." pad_6(|t| mod 10^6), and the ms form txt_ms with 10^3 and pad_3,
// integer arithmetic only. One implementation for the whole GUI: the shell's status bar needs it in builds without this
// package (gui/model/display_text.hpp), so the display names are that function.
using sim::gui::txt_ms;
using sim::gui::txt_s;
// Clock form h:mm:ss.ffffff by the same integer arithmetic; hours have no digit limit.
// SPEC-GAP: 13.4.4 shows the clock form only for t >= 0; a negative time gets the sign of txt_s in front.
std::string clock_text(std::int64_t t_us);

// EQ-13-021: "0", "1", scientific(p, 2) below 1e-4, fixed(p, 4), and "1-" scientific(1 - p, 2) above 1 - 1e-4. The
// bounds compare p itself with the binary64 constants 1e-4 and 1.0 - 1e-4 (never 1 - p).
// SPEC-GAP: a value outside [0, 1] is outside the definition; it is shown as fixed(p, 4).
std::string txt_p(double p);

// EQ-13-022: fixed(10 log10 y, 2) for y > 1e-10, "<=-100.00" otherwise (y is a linear power ratio).
std::string txt_db(double y);

// CH12 EQ-12-001 (std::to_chars without a format argument, -0.0 as "0"): the CSV text of a float64 value.
std::string shortest_text(double x);

// 13.4.4: the copy of a display-only value (13.4.6 prediction, extrapolated truth, aggregated ratio): the EQ-12-001
// shortest round-trip string and the EQ ID of its formula. SPEC-GAP: "<value><TAB><EQ ID>".
std::string display_copy_text(double x, std::string_view eq_id);

// Screen text of a value of kind q (13.4.4 table). Integer overload: TIME and DURATION use EQ-13-020 exactly, COUNT,
// TOKEN and PLAIN print the decimal integer, FLAG prints 0 or 1, the other kinds convert to binary64 first.
// Real overload: TIME and DURATION print the EQ-13-020 text when x is an integer, else fixed(x / 10^6, 6) and
// fixed(x / 10^3, 3); COUNT prints an integral x as an integer and anything else as general(x, 4).
std::string quantity_text(double x, Quantity q);
std::string quantity_text(std::int64_t v, Quantity q);

// summary.csv metric value (13.4.4 last table row) from the CSV value string. The unit comes from the token suffix:
// _M, _MPS, _MPS2: 2 decimals; _US: ms with 3 decimals (EQ-13-020 ms form when the value is an integer, else
// fixed(value / 1000, 3)); _DB: 2 decimals; _FRAC: 4 decimals; _S: 3 decimals; _JPS and no suffix: general, 4 digits.
// Count rows (form COUNT) print the decimal integer (13.4.4 row "counts"). An empty value stays empty; a value that
// is not a number is shown as it is. The exact copy is the CSV value string itself.
// Format the displayed difference using the same scale and precision as the two operands.
// A, B and B minus A use the same display precision. Values for Copy remain with the caller.
std::array<std::string, 3> summary_comparison(std::string_view metric, std::string_view form,
    std::string_view a, std::string_view b, std::string_view delta, std::string_view unit, bool percent);
std::string summary_value_text(std::string_view metric, std::string_view form, std::string_view value);
// Screen unit of a summary.csv metric by the same suffix rule ("ms" for _US, "" for _FRAC and no suffix).
std::string_view summary_unit(std::string_view metric) noexcept;

// Hash: lower-case hex, the first 16 characters in tables; the copy is all 64 (13.4.4).
std::string_view hash_text(std::string_view hex) noexcept;

// 13.4.4: a string cut to fit a cell ends with U+2026 and the cell shows the whole string on mouse-over.
inline constexpr std::string_view kEllipsis = "\xE2\x80\xA6";

struct FittedText {
  std::string text;
  bool truncated = false;
};

// The longest prefix of s (cut at a UTF-8 code point boundary) that fits in width together with the ellipsis.
// measure(std::string_view) returns the drawn width of a string in the caller's unit (pixels for ImGui).
template <class Measure>
FittedText fit_text(std::string_view s, float width, Measure&& measure) {
  if (measure(s) <= width) return {std::string(s), false};
  // Code point boundaries of s: every byte that is not a UTF-8 continuation byte (10xxxxxx).
  auto is_boundary = [&](std::size_t i) { return i == s.size() || (static_cast<unsigned char>(s[i]) & 0xC0u) != 0x80u; };
  std::size_t lo = 0;          // a prefix length known to fit (0 always "fits": the ellipsis alone is the floor)
  std::size_t hi = s.size();   // a prefix length known not to fit with the ellipsis (the whole string)
  std::string probe;
  while (hi - lo > 1) {
    std::size_t mid = lo + (hi - lo) / 2;
    while (mid > lo && !is_boundary(mid)) --mid;
    if (mid == lo) {
      mid = lo + 1;
      while (mid < hi && !is_boundary(mid)) ++mid;
      if (mid >= hi) break;
    }
    probe.assign(s.substr(0, mid));
    probe += kEllipsis;
    if (measure(std::string_view(probe)) <= width) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  std::string out(s.substr(0, lo));
  out += kEllipsis;
  return {std::move(out), true};
}

}  // namespace sim::gui::display
