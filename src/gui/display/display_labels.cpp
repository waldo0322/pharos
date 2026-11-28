// SPDX-License-Identifier: MIT
#include "gui/display/display_labels.hpp"

#include "gui/display/number_text.hpp"

namespace sim::gui::display {

std::string display_mark(const Strings& str) { return str.tr("display.mark_display"); }

std::string ellipse_legend(const Strings& str, double gamma) {
  const std::string g = fixed_text(gamma, 3);
  return str.fmt("display.ellipse_legend", {{"gamma", g}});
}

std::string input_error_text(const Strings& str, InputError e) {
  if (e == InputError::NONE) return {};
  return str.tr(input_error_key(e));
}

std::string us_input_converted(const Strings& str, std::int64_t t_us) {
  const std::string us = std::to_string(t_us);
  const std::string s = txt_s(t_us);
  return str.fmt("display.input.converted", {{"us", us}, {"s", s}});
}

}  // namespace sim::gui::display
