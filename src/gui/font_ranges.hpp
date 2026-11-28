// SPDX-License-Identifier: MIT
// Glyph ranges, font roles and screen scale of CH13 13.1.5 (no Dear ImGui types here).
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <array>
#include <cstdint>

namespace sim::gui {

enum class FontRole : std::uint8_t { BASE, HANGUL };  // basic font (non-Hangul ranges), Hangul font

struct GlyphRange {
  char32_t first;
  char32_t last;
  FontRole role;
  const char* use;     // the "use" column of the 13.1.5 table
  const char* sample;  // UTF-8 sample text drawn by the skeleton
};

// The 13.1.5 range table, one row per contiguous range.
inline constexpr std::array<GlyphRange, 12> kGlyphRanges{{
    {0x0020, 0x007E, FontRole::BASE, "Latin, digits", "ABC xyz 0123 #%&?"},
    {0x00A0, 0x00FF, FontRole::BASE, "Latin-1: \xC2\xB5 \xC2\xB0 \xC2\xB1 \xC2\xB2 \xC2\xB3 \xC3\x97",
     "\xC2\xB5s 90\xC2\xB0 \xC2\xB1""3 m\xC2\xB2 m\xC2\xB3 2\xC3\x97"},
    {0x0391, 0x03C9, FontRole::BASE, "symbol names",
     "\xCF\x83 \xCE\xBB \xCF\x84 \xCF\x81 \xCE\x94 \xCE\xA9 \xCE\xB1 \xCE\xB2"},
    {0x2010, 0x2027, FontRole::BASE, "dashes, ellipsis",
     "\xE2\x80\x90 \xE2\x80\x93 \xE2\x80\x94 \xE2\x80\x98 \xE2\x80\x99 \xE2\x80\x9C \xE2\x80\x9D \xE2\x80\xA2 \xE2\x80\xA6"},
    {0x2190, 0x2193, FontRole::BASE, "arrows", "\xE2\x86\x90 \xE2\x86\x91 \xE2\x86\x92 \xE2\x86\x93"},
    {0x2212, 0x2212, FontRole::BASE, "minus", "\xE2\x88\x92""5"},
    {0x2248, 0x2248, FontRole::BASE, "almost equal", "a \xE2\x89\x88 b"},
    {0x221E, 0x221E, FontRole::BASE, "infinity", "\xE2\x88\x9E"},
    {0x2264, 0x2265, FontRole::BASE, "less/greater or equal", "a \xE2\x89\xA4 b \xE2\x89\xA5 c"},
    {0x1100, 0x11FF, FontRole::HANGUL, "Hangul Jamo", "\xE1\x84\x80 \xE1\x84\x81 \xE1\x84\x82 \xE1\x85\xA1 \xE1\x86\xA8"},
    {0x3130, 0x318F, FontRole::HANGUL, "Hangul Compatibility Jamo",
     "\xE3\x84\xB1 \xE3\x84\xB4 \xE3\x85\x8E \xE3\x85\x8F \xE3\x85\xA3"},
    {0xAC00, 0xD7A3, FontRole::HANGUL, "Hangul syllables",
     "\xEA\xB0\x80 \xEA\xB0\x81 \xED\x95\x9C \xEA\xB8\x80 \xED\x9E\xA3"},
}};

// Code points inside the 13.1.5 ranges that Unicode leaves unassigned, so no font has them:
// U+03A2 (Greek), U+3130 and U+318F (Hangul Compatibility Jamo).
inline constexpr std::array<char32_t, 3> kUnassignedInRanges{0x03A2, 0x3130, 0x318F};

bool is_unassigned_in_ranges(char32_t c) noexcept;

// 13.1.5: screen scale = (monitor DPI / 96) x session.font_scale; base text size = 16 px x scale.
inline constexpr double kBaseFontPx = 16.0;
inline constexpr double kFontScaleMin = 0.75;  // session.font_scale range (13.6.2)
inline constexpr double kFontScaleMax = 3.0;
inline constexpr double kFontScaleDefault = 1.0;

// A session.font_scale outside [0.75, 3.0] (or NaN) falls back to the default (13.6.2: a bad session
// file starts with the defaults and is reported in one line, not as E-CFG).
double sanitize_font_scale(double font_scale) noexcept;
double screen_scale(unsigned dpi, double font_scale) noexcept;
double base_font_px(unsigned dpi, double font_scale) noexcept;

}  // namespace sim::gui
