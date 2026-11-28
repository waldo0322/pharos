// SPDX-License-Identifier: MIT
// Colour definition of CH13 13.4.3 (REQ-GUI-044 (1) inspects this file): the 15 colour tokens and the 4 theme
// backgrounds with their sRGB values (TV-GUI-009), the "use on DARK" usage column, the WCAG 2.1 relative luminance
// (EQ-13-018) and contrast ratio (EQ-13-019), and the usage rules 1, 2 and 5. No other file of the GUI writes a colour
// value. The palette is the Okabe-Ito set; its hex values are normative (open item U-3).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "gui/model/session.hpp"  // Theme

namespace sim::gui::display {

enum class Color : std::uint8_t {
  ORANGE,
  SKY_BLUE,
  BLUISH_GREEN,
  YELLOW,
  BLUE,
  VERMILLION,
  REDDISH_PURPLE,
  BLACK,
  WHITE,
  GREY_60,
  GREY_40,
  TEXT_DARK,
  MUTED_DARK,
  TEXT_LIGHT,
  MUTED_LIGHT,
  // backgrounds (13.4.3: DARK_BG plot area, DARK_PANEL window; LIGHT_* for the optional LIGHT theme)
  DARK_BG,
  DARK_PANEL,
  LIGHT_BG,
  LIGHT_PANEL,
};

inline constexpr std::size_t kColorCount = 19;
inline constexpr std::size_t kTokenCount = 15;  // the tokens of the TV-GUI-009 table (backgrounds excluded)

// "Use on DARK" column of the TV-GUI-009 table.
enum class DarkUse : std::uint8_t {
  SYMBOL_TEXT,   // symbols, text
  SYMBOL_ONLY,   // symbols only (no text)
  NOT_USED,      // not used
  BODY_TEXT,     // body text
  MUTED_TEXT,    // secondary text, axes
  LIGHT_BODY,    // LIGHT body text
  LIGHT_MUTED,   // LIGHT secondary text
  BACKGROUND,    // a background, not a token
};

struct Rgb8 {
  std::uint8_t r, g, b;
};

struct ColorInfo {
  Color color;
  std::string_view name;  // token name as written in the spec
  Rgb8 rgb;
  DarkUse dark_use;
};

inline constexpr std::array<ColorInfo, kColorCount> kColors{{
    {Color::ORANGE, "ORANGE", {0xE6, 0x9F, 0x00}, DarkUse::SYMBOL_TEXT},
    {Color::SKY_BLUE, "SKY_BLUE", {0x56, 0xB4, 0xE9}, DarkUse::SYMBOL_TEXT},
    {Color::BLUISH_GREEN, "BLUISH_GREEN", {0x00, 0x9E, 0x73}, DarkUse::SYMBOL_TEXT},
    {Color::YELLOW, "YELLOW", {0xF0, 0xE4, 0x42}, DarkUse::SYMBOL_TEXT},
    {Color::BLUE, "BLUE", {0x00, 0x72, 0xB2}, DarkUse::SYMBOL_ONLY},
    {Color::VERMILLION, "VERMILLION", {0xD5, 0x5E, 0x00}, DarkUse::SYMBOL_ONLY},
    {Color::REDDISH_PURPLE, "REDDISH_PURPLE", {0xCC, 0x79, 0xA7}, DarkUse::SYMBOL_TEXT},
    {Color::BLACK, "BLACK", {0x00, 0x00, 0x00}, DarkUse::NOT_USED},
    {Color::WHITE, "WHITE", {0xFF, 0xFF, 0xFF}, DarkUse::SYMBOL_TEXT},
    {Color::GREY_60, "GREY_60", {0x99, 0x99, 0x99}, DarkUse::SYMBOL_TEXT},
    {Color::GREY_40, "GREY_40", {0x66, 0x66, 0x66}, DarkUse::NOT_USED},
    {Color::TEXT_DARK, "TEXT_DARK", {0xE6, 0xE6, 0xE6}, DarkUse::BODY_TEXT},
    {Color::MUTED_DARK, "MUTED_DARK", {0xA6, 0xA6, 0xA6}, DarkUse::MUTED_TEXT},
    {Color::TEXT_LIGHT, "TEXT_LIGHT", {0x1A, 0x1A, 0x1A}, DarkUse::LIGHT_BODY},
    {Color::MUTED_LIGHT, "MUTED_LIGHT", {0x59, 0x59, 0x59}, DarkUse::LIGHT_MUTED},
    {Color::DARK_BG, "DARK_BG", {0x12, 0x12, 0x12}, DarkUse::BACKGROUND},
    {Color::DARK_PANEL, "DARK_PANEL", {0x1E, 0x1E, 0x1E}, DarkUse::BACKGROUND},
    {Color::LIGHT_BG, "LIGHT_BG", {0xFF, 0xFF, 0xFF}, DarkUse::BACKGROUND},
    {Color::LIGHT_PANEL, "LIGHT_PANEL", {0xF2, 0xF2, 0xF2}, DarkUse::BACKGROUND},
}};

constexpr const ColorInfo& color_info(Color c) noexcept { return kColors[static_cast<std::size_t>(c)]; }
constexpr Rgb8 rgb(Color c) noexcept { return color_info(c).rgb; }
constexpr std::string_view to_token(Color c) noexcept { return color_info(c).name; }

// A blended colour in 8-bit sRGB units, not rounded (tv_gui_contrast.py blends this way).
struct RgbF {
  double r, g, b;
};

// EQ-13-018: C = C8 / (255 * 12.92) when C8 / 255 <= 0.04045, else ((C8 / 255 + 0.055) / 1.055)^2.4.
double channel_linear(double c8) noexcept;
// EQ-13-018: L_Y = 0.2126 C_R + 0.7152 C_G + 0.0722 C_B.
double luminance(Rgb8 c) noexcept;
double luminance(RgbF c) noexcept;
inline double luminance(Color c) noexcept { return luminance(rgb(c)); }
// EQ-13-019: (L_Y1 + 0.05) / (L_Y2 + 0.05) with L_Y1 the larger of the two; the argument order does not matter.
double contrast_ratio(double l_a, double l_b) noexcept;
inline double contrast(Color a, Color b) noexcept { return contrast_ratio(luminance(a), luminance(b)); }
// fg drawn with opacity alpha over bg: alpha fg + (1 - alpha) bg per sRGB channel.
RgbF composite(Color fg, double alpha, Color bg) noexcept;

inline constexpr double kTextContrastMin = 4.5;     // WCAG 2.1 sec. 1.4.3
inline constexpr double kGraphicContrastMin = 3.0;  // WCAG 2.1 sec. 1.4.11

// Theme backgrounds and text colours.
constexpr Color plot_background(Theme t) noexcept { return t == Theme::DARK ? Color::DARK_BG : Color::LIGHT_BG; }
constexpr Color panel_background(Theme t) noexcept { return t == Theme::DARK ? Color::DARK_PANEL : Color::LIGHT_PANEL; }
constexpr Color body_text(Theme t) noexcept { return t == Theme::DARK ? Color::TEXT_DARK : Color::TEXT_LIGHT; }
constexpr Color muted_text(Theme t) noexcept { return t == Theme::DARK ? Color::MUTED_DARK : Color::MUTED_LIGHT; }
// 13.4.2 truth target symbol: WHITE on DARK, BLACK on LIGHT.
constexpr Color truth_symbol_color(Theme t) noexcept { return t == Theme::DARK ? Color::WHITE : Color::BLACK; }
// 13.4.3 rule 5: letters on beam-timeline bars are TEXT_LIGHT in both themes; BLUE bars carry no letters.
inline constexpr Color kBarLetterColor = Color::TEXT_LIGHT;
// 13.4.2: track, truth and detection symbols on wedges get a 1 px DARK_BG border.
inline constexpr Color kSymbolBorderColor = Color::DARK_BG;
// 13.4.3 rule 2: in LIGHT every filled symbol and bar gets a 1 px TEXT_LIGHT outline.
inline constexpr Color kLightOutlineColor = Color::TEXT_LIGHT;

// Rule 1 (DARK) and rule 2 (LIGHT).
// DARK: symbols and lines use the "symbol" colours; MUTED_DARK ("secondary text, axes") also draws axes, rings, FOV
// edges (13.4.2 symbol table). Text uses TEXT_DARK, MUTED_DARK and the colours marked "text"; BLUE and VERMILLION
// never carry text.
// LIGHT: lines use BLACK, BLUE, BLUISH_GREEN, VERMILLION and GREY_40 (3:1 on both light backgrounds); text uses
// TEXT_LIGHT and MUTED_LIGHT; every colour may fill a symbol or bar, which then gets the TEXT_LIGHT outline.
bool symbol_allowed(Color c, Theme t) noexcept;
bool line_allowed(Color c, Theme t) noexcept;
bool text_allowed(Color c, Theme t) noexcept;

}  // namespace sim::gui::display
