// SPDX-License-Identifier: MIT
// Screen words of the display rules, from the string table (src/gui/strings/en_display.toml):
// the "display" mark of display-only values (13.4.4, 13.4.6), the ellipse legend (13.4.6), the input-field messages
// (13.2.2, 13.4.5) and the converted value shown next to a unit-input field before it is committed (13.4.5).
#pragma once

#include <cstdint>
#include <string>

#include "gui/display/input_parse.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::display {

// The mark next to every display-only value (13.2.8 "(display)" columns, running RT metrics, 13.4.6 values).
std::string display_mark(const Strings& str);
// Legend of the error ellipse: "posterior covariance contour (no process noise, gamma_P = <value>)"; the spec forbids
// calling it a "95 % region" (ADR-0137). gamma is written with 3 decimals.
std::string ellipse_legend(const Strings& str, double gamma);
// Message of a rejected field (empty for InputError::NONE).
std::string input_error_text(const Strings& str, InputError e);
// "= <t_us> µs (<txt_s> s)": the converted integer next to a unit-input field (13.4.5).
std::string us_input_converted(const Strings& str, std::int64_t t_us);

}  // namespace sim::gui::display
