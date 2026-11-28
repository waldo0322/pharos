// SPDX-License-Identifier: MIT
#include "gui/font_ranges.hpp"

namespace sim::gui {

bool is_unassigned_in_ranges(char32_t c) noexcept {
  for (char32_t u : kUnassignedInRanges) {
    if (u == c) return true;
  }
  return false;
}

double sanitize_font_scale(double font_scale) noexcept {
  if (!(font_scale >= kFontScaleMin && font_scale <= kFontScaleMax)) return kFontScaleDefault;
  return font_scale;
}

double screen_scale(unsigned dpi, double font_scale) noexcept {
  const unsigned d = dpi == 0 ? 96u : dpi;  // GetDpiForWindow returns 0 for an invalid window
  return static_cast<double>(d) / 96.0 * sanitize_font_scale(font_scale);
}

double base_font_px(unsigned dpi, double font_scale) noexcept {
  return kBaseFontPx * screen_scale(dpi, font_scale);
}

}  // namespace sim::gui
