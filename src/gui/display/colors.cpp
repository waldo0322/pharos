// SPDX-License-Identifier: MIT
#include "gui/display/colors.hpp"

#include <cmath>

namespace sim::gui::display {

double channel_linear(double c8) noexcept {
  const double c = c8 / 255.0;
  if (c <= 0.04045) return c8 / (255.0 * 12.92);
  return std::pow((c + 0.055) / 1.055, 2.4);
}

double luminance(RgbF c) noexcept {
  return 0.2126 * channel_linear(c.r) + 0.7152 * channel_linear(c.g) + 0.0722 * channel_linear(c.b);
}

double luminance(Rgb8 c) noexcept { return luminance(RgbF{double(c.r), double(c.g), double(c.b)}); }

double contrast_ratio(double l_a, double l_b) noexcept {
  const double hi = l_a >= l_b ? l_a : l_b;
  const double lo = l_a >= l_b ? l_b : l_a;
  return (hi + 0.05) / (lo + 0.05);
}

RgbF composite(Color fg, double alpha, Color bg) noexcept {
  const Rgb8 f = rgb(fg);
  const Rgb8 b = rgb(bg);
  auto mix = [alpha](std::uint8_t x, std::uint8_t y) { return alpha * double(x) + (1.0 - alpha) * double(y); };
  return RgbF{mix(f.r, b.r), mix(f.g, b.g), mix(f.b, b.b)};
}

bool symbol_allowed(Color c, Theme t) noexcept {
  const DarkUse u = color_info(c).dark_use;
  if (u == DarkUse::BACKGROUND) return false;
  if (t == Theme::LIGHT) return true;  // rule 2: filled with the TEXT_LIGHT outline
  return u == DarkUse::SYMBOL_TEXT || u == DarkUse::SYMBOL_ONLY || c == Color::MUTED_DARK;
}

bool line_allowed(Color c, Theme t) noexcept {
  if (t == Theme::DARK) return symbol_allowed(c, t);
  return c == Color::BLACK || c == Color::BLUE || c == Color::BLUISH_GREEN || c == Color::VERMILLION ||
         c == Color::GREY_40;
}

bool text_allowed(Color c, Theme t) noexcept {
  if (t == Theme::LIGHT) return c == Color::TEXT_LIGHT || c == Color::MUTED_LIGHT;
  const DarkUse u = color_info(c).dark_use;
  return u == DarkUse::SYMBOL_TEXT || u == DarkUse::BODY_TEXT || u == DarkUse::MUTED_TEXT;
}

}  // namespace sim::gui::display
