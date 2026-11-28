// SPDX-License-Identifier: MIT
// TV-GUI-009 (EQ-13-018, EQ-13-019): luminance and contrast of the 15 tokens against the 4 backgrounds, the check
// values, rule 5, the 13.4.2 wedge claims, and the usage rules 1 and 2 of 13.4.3 (REQ-GUI-044 (1), code check).
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <string>

#include "gui/display/colors.hpp"
#include "gui/display/symbol_style.hpp"

using namespace sim::gui::display;
using sim::gui::Theme;

namespace {

struct Row {
  Color c;
  const char* hex;
  double l;
  double vs_dark_bg, vs_dark_panel, vs_light_bg, vs_light_panel;
  DarkUse use;
};

// The TV-GUI-009 table as printed (L to 6 decimals, contrast to 4 decimals).
constexpr std::array<Row, 15> kTable{{
    {Color::ORANGE, "#E69F00", 0.416193, 8.3176, 7.4019, 2.2523, 2.0119, DarkUse::SYMBOL_TEXT},
    {Color::SKY_BLUE, "#56B4E9", 0.405041, 8.1187, 7.2248, 2.3075, 2.0612, DarkUse::SYMBOL_TEXT},
    {Color::BLUISH_GREEN, "#009E73", 0.256915, 5.4759, 4.8730, 3.4211, 3.0560, DarkUse::SYMBOL_TEXT},
    {Color::YELLOW, "#F0E442", 0.744054, 14.1672, 12.6074, 1.3223, 1.1812, DarkUse::SYMBOL_TEXT},
    {Color::BLUE, "#0072B2", 0.152490, 3.6127, 3.2150, 5.1854, 4.6320, DarkUse::SYMBOL_ONLY},
    {Color::VERMILLION, "#D55E00", 0.221515, 4.8443, 4.3109, 3.8672, 3.4544, DarkUse::SYMBOL_ONLY},
    {Color::REDDISH_PURPLE, "#CC79A7", 0.293021, 6.1200, 5.4463, 3.0610, 2.7343, DarkUse::SYMBOL_TEXT},
    {Color::BLACK, "#000000", 0.0, 1.1210, 1.2597, 21.0000, 18.7585, DarkUse::NOT_USED},
    {Color::WHITE, "#FFFFFF", 1.0, 18.7337, 16.6712, 1.0000, 1.1195, DarkUse::SYMBOL_TEXT},
    {Color::GREY_60, "#999999", 0.318547, 6.5755, 5.8515, 2.8490, 2.5449, DarkUse::SYMBOL_TEXT},
    {Color::GREY_40, "#666666", 0.132868, 3.2627, 2.9035, 5.7418, 5.1290, DarkUse::NOT_USED},
    {Color::TEXT_DARK, "#E6E6E6", 0.791298, 15.0101, 13.3575, 1.2481, 1.1149, DarkUse::BODY_TEXT},
    {Color::MUTED_DARK, "#A6A6A6", 0.381326, 7.6955, 6.8483, 2.4344, 2.1745, DarkUse::MUTED_TEXT},
    {Color::TEXT_LIGHT, "#1A1A1A", 0.010330, 1.0764, 1.0440, 17.4043, 15.5466, DarkUse::LIGHT_BODY},
    {Color::MUTED_LIGHT, "#595959", 0.099899, 2.6744, 2.3800, 7.0047, 6.2570, DarkUse::LIGHT_MUTED},
}};

constexpr double kTol = 1e-4;          // TV-GUI-009 tolerance
constexpr double kLumPrinted = 5e-7 + 1e-12;  // L printed with 6 decimals: compared at that rounding

std::string hex_of(Rgb8 v) {
  constexpr const char* d = "0123456789ABCDEF";
  std::string s = "#";
  for (std::uint8_t c : {v.r, v.g, v.b}) {
    s += d[c >> 4];
    s += d[c & 15];
  }
  return s;
}

double lum_of(RgbF c) { return luminance(c); }

}  // namespace

TEST_CASE("TV-GUI-009 luminance and contrast of the 15 tokens", "[gui_display][TV-GUI-009]") {
  for (const Row& r : kTable) {
    INFO(std::string(to_token(r.c)));
    CHECK(hex_of(rgb(r.c)) == r.hex);
    CHECK(color_info(r.c).dark_use == r.use);
    CHECK(std::fabs(luminance(r.c) - r.l) <= kLumPrinted);
    CHECK(std::fabs(contrast(r.c, Color::DARK_BG) - r.vs_dark_bg) <= kTol);
    CHECK(std::fabs(contrast(r.c, Color::DARK_PANEL) - r.vs_dark_panel) <= kTol);
    CHECK(std::fabs(contrast(r.c, Color::LIGHT_BG) - r.vs_light_bg) <= kTol);
    CHECK(std::fabs(contrast(r.c, Color::LIGHT_PANEL) - r.vs_light_panel) <= kTol);
  }
  CHECK(hex_of(rgb(Color::DARK_BG)) == "#121212");
  CHECK(hex_of(rgb(Color::DARK_PANEL)) == "#1E1E1E");
  CHECK(hex_of(rgb(Color::LIGHT_BG)) == "#FFFFFF");
  CHECK(hex_of(rgb(Color::LIGHT_PANEL)) == "#F2F2F2");
  for (std::size_t i = 0; i < kColorCount; ++i) CHECK(static_cast<std::size_t>(kColors[i].color) == i);
}

TEST_CASE("TV-GUI-009 check values and the pairwise range", "[gui_display][TV-GUI-009]") {
  CHECK(std::fabs(contrast(Color::WHITE, Color::BLACK) - 21.0) <= kTol);
  CHECK(std::fabs(contrast_ratio(luminance(Rgb8{0x76, 0x76, 0x76}), luminance(Color::WHITE)) - 4.5422) <= kTol);
  CHECK(contrast(Color::WHITE, Color::BLACK) == contrast(Color::BLACK, Color::WHITE));
  // 13.4.3: the seven chromatic colours differ by 1.02 - 3.92 among themselves (ORANGE-SKY_BLUE 1.0245).
  constexpr std::array<Color, 7> k7{Color::ORANGE, Color::SKY_BLUE, Color::BLUISH_GREEN, Color::YELLOW, Color::BLUE,
                                    Color::VERMILLION, Color::REDDISH_PURPLE};
  double lo = 99.0;
  double hi = 0.0;
  for (std::size_t i = 0; i < k7.size(); ++i) {
    for (std::size_t j = i + 1; j < k7.size(); ++j) {
      const double c = contrast(k7[i], k7[j]);
      lo = std::fmin(lo, c);
      hi = std::fmax(hi, c);
    }
  }
  CHECK(std::fabs(contrast(Color::ORANGE, Color::SKY_BLUE) - 1.0245) <= kTol);
  CHECK(std::fabs(lo - 1.0245) <= kTol);
  CHECK(std::fabs(hi - 3.9215) <= kTol);  // YELLOW-BLUE, printed as 3.92
  // "on both backgrounds the seven colours exceed the 3:1 graphics contrast"
  for (Color c : k7) {
    CHECK(contrast(c, Color::DARK_BG) >= kGraphicContrastMin);
    CHECK(contrast(c, Color::DARK_PANEL) >= kGraphicContrastMin);
  }
}

TEST_CASE("TV-GUI-009 rule 5: TEXT_LIGHT letters on timeline bars", "[gui_display][TV-GUI-009]") {
  struct P {
    Color bar;
    double cr;
  };
  constexpr std::array<P, 8> pairs{{{Color::ORANGE, 7.7274}, {Color::SKY_BLUE, 7.5426}, {Color::BLUISH_GREEN, 5.0873},
                                    {Color::YELLOW, 13.1619}, {Color::GREY_60, 6.1089}, {Color::VERMILLION, 4.5005},
                                    {Color::REDDISH_PURPLE, 5.6858}, {Color::BLUE, 3.3564}}};
  for (const P& p : pairs) {
    INFO(std::string(to_token(p.bar)));
    CHECK(std::fabs(contrast(kBarLetterColor, p.bar) - p.cr) <= kTol);
    CHECK(bar_letter_allowed(p.bar) == (p.bar != Color::BLUE));
    if (bar_letter_allowed(p.bar)) CHECK(contrast(kBarLetterColor, p.bar) >= kTextContrastMin);
  }
  // Every lettered timeline mark sits on a colour that allows letters.
  for (const TimelineStyle& s : kTimelineStyles) {
    if (!s.letter.empty()) CHECK(bar_letter_allowed(s.color));
  }
}

TEST_CASE("13.4.2 wedge contrast claims (tv_gui_contrast.py)", "[gui_display][TV-GUI-009]") {
  // SKY_BLUE track symbol on a SKY_BLUE wedge: 1.00 opaque, 5.11 at fill opacity 0.25 over DARK_BG.
  CHECK(std::fabs(contrast(Color::SKY_BLUE, Color::SKY_BLUE) - 1.0) <= kTol);
  const double on_fill = contrast_ratio(luminance(Color::SKY_BLUE), lum_of(composite(Color::SKY_BLUE, 0.25, Color::DARK_BG)));
  CHECK(std::fabs(on_fill - 5.1136) <= kTol);
  // VERMILLION on a YELLOW 0.25 fill: 2.47 (< 3, hence the border).
  const double v_on_y = contrast_ratio(luminance(Color::VERMILLION), lum_of(composite(Color::YELLOW, 0.25, Color::DARK_BG)));
  CHECK(std::fabs(v_on_y - 2.4744) <= 5e-5);
  // DARK_BG border against every symbol colour: at least 4.84 (VERMILLION 4.8443).
  constexpr std::array<Color, 8> symbols{Color::ORANGE, Color::YELLOW, Color::SKY_BLUE, Color::GREY_60,
                                         Color::WHITE, Color::REDDISH_PURPLE, Color::VERMILLION, Color::BLUISH_GREEN};
  double lo = 99.0;
  for (Color c : symbols) lo = std::fmin(lo, contrast(c, kSymbolBorderColor));
  CHECK(std::fabs(lo - 4.8443) <= kTol);
  CHECK(lo >= kGraphicContrastMin);
}

TEST_CASE("13.4.3 rules 1 and 2 hold for the colour definition (REQ-GUI-044 (1))", "[gui_display][TV-GUI-009]") {
  for (std::size_t i = 0; i < kTokenCount; ++i) {
    const Color c = kColors[i].color;
    INFO(std::string(to_token(c)));
    if (text_allowed(c, Theme::DARK)) {
      CHECK(contrast(c, Color::DARK_BG) >= kTextContrastMin);
      CHECK(contrast(c, Color::DARK_PANEL) >= kTextContrastMin);
    }
    if (symbol_allowed(c, Theme::DARK) || line_allowed(c, Theme::DARK)) {
      CHECK(contrast(c, Color::DARK_BG) >= kGraphicContrastMin);
      CHECK(contrast(c, Color::DARK_PANEL) >= kGraphicContrastMin);
    }
    if (text_allowed(c, Theme::LIGHT)) {
      CHECK(contrast(c, Color::LIGHT_BG) >= kTextContrastMin);
      CHECK(contrast(c, Color::LIGHT_PANEL) >= kTextContrastMin);
    }
    if (line_allowed(c, Theme::LIGHT)) {
      CHECK(contrast(c, Color::LIGHT_BG) >= kGraphicContrastMin);
      CHECK(contrast(c, Color::LIGHT_PANEL) >= kGraphicContrastMin);
    }
  }
  CHECK(!text_allowed(Color::BLUE, Theme::DARK));
  CHECK(!text_allowed(Color::VERMILLION, Theme::DARK));
  CHECK(!text_allowed(Color::BLACK, Theme::DARK));
  CHECK(!symbol_allowed(Color::GREY_40, Theme::DARK));
  CHECK(text_allowed(Color::TEXT_DARK, Theme::DARK));
  CHECK(text_allowed(Color::MUTED_DARK, Theme::DARK));
  CHECK(text_allowed(Color::TEXT_LIGHT, Theme::LIGHT));
  CHECK(!text_allowed(Color::TEXT_DARK, Theme::LIGHT));
  CHECK(!line_allowed(Color::ORANGE, Theme::LIGHT));
  CHECK(!symbol_allowed(Color::DARK_BG, Theme::DARK));
  // Theme colours: text on its own background passes 4.5 in both themes.
  for (Theme t : {Theme::DARK, Theme::LIGHT}) {
    CHECK(contrast(body_text(t), plot_background(t)) >= kTextContrastMin);
    CHECK(contrast(body_text(t), panel_background(t)) >= kTextContrastMin);
    CHECK(contrast(muted_text(t), panel_background(t)) >= kTextContrastMin);
    CHECK(contrast(truth_symbol_color(t), plot_background(t)) >= kGraphicContrastMin);
  }
  // Every symbol and timeline colour of 13.4.2 is a DARK symbol colour (rule 1).
  for (const TimelineStyle& s : kTimelineStyles) CHECK(symbol_allowed(s.color, Theme::DARK));
  for (TrackGlyph g : {TrackGlyph::INIT_ACQUIRE, TrackGlyph::INIT_CONFIRMING, TrackGlyph::CONFIRMED,
                       TrackGlyph::COASTING, TrackGlyph::ENDED}) {
    CHECK(symbol_allowed(track_glyph_style(g).color, Theme::DARK));
  }
}
