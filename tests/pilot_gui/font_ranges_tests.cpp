// SPDX-License-Identifier: MIT
// Glyph range table and screen scale of CH13 13.1.5, session.font_scale range of 13.6.2.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <iterator>
#include <limits>
#include <vector>

#include "gui/font_ranges.hpp"

using namespace sim::gui;
using Catch::Matchers::WithinAbs;

namespace {

std::vector<char32_t> decode_utf8(const char* s) {
  std::vector<char32_t> out;
  const auto* p = reinterpret_cast<const unsigned char*>(s);
  while (*p != 0) {
    char32_t c = 0;
    int extra = 0;
    if (*p < 0x80) {
      c = *p;
    } else if ((*p & 0xE0) == 0xC0) {
      c = *p & 0x1Fu;
      extra = 1;
    } else if ((*p & 0xF0) == 0xE0) {
      c = *p & 0x0Fu;
      extra = 2;
    } else {
      c = *p & 0x07u;
      extra = 3;
    }
    ++p;
    for (int i = 0; i < extra && *p != 0; ++i, ++p) c = (c << 6) | (*p & 0x3Fu);
    out.push_back(c);
  }
  return out;
}

}  // namespace

TEST_CASE("the range table is the table of 13.1.5", "[pilot][gui_skeleton][fonts]") {
  struct Row {
    char32_t first, last;
    FontRole role;
  };
  const Row spec[] = {
      {0x0020, 0x007E, FontRole::BASE},   {0x00A0, 0x00FF, FontRole::BASE},   {0x0391, 0x03C9, FontRole::BASE},
      {0x2010, 0x2027, FontRole::BASE},   {0x2190, 0x2193, FontRole::BASE},   {0x2212, 0x2212, FontRole::BASE},
      {0x2248, 0x2248, FontRole::BASE},   {0x221E, 0x221E, FontRole::BASE},   {0x2264, 0x2265, FontRole::BASE},
      {0x1100, 0x11FF, FontRole::HANGUL}, {0x3130, 0x318F, FontRole::HANGUL}, {0xAC00, 0xD7A3, FontRole::HANGUL},
  };
  REQUIRE(kGlyphRanges.size() == std::size(spec));
  for (std::size_t i = 0; i < kGlyphRanges.size(); ++i) {
    INFO("row " << i);
    CHECK(kGlyphRanges[i].first == spec[i].first);
    CHECK(kGlyphRanges[i].last == spec[i].last);
    CHECK(kGlyphRanges[i].role == spec[i].role);
  }
}

TEST_CASE("each sample draws only ASCII and code points of its own range", "[pilot][gui_skeleton][fonts]") {
  for (const GlyphRange& r : kGlyphRanges) {
    INFO("range U+" << std::hex << static_cast<unsigned>(r.first));
    bool has_own = false;
    for (char32_t c : decode_utf8(r.sample)) {
      const bool ascii = c >= 0x20 && c <= 0x7E;
      const bool own = c >= r.first && c <= r.last;
      CHECK((ascii || own));
      has_own = has_own || own;
    }
    CHECK(has_own);
  }
}

TEST_CASE("unassigned code points inside the ranges", "[pilot][gui_skeleton][fonts]") {
  CHECK(is_unassigned_in_ranges(0x03A2));
  CHECK(is_unassigned_in_ranges(0x3130));
  CHECK(is_unassigned_in_ranges(0x318F));
  CHECK_FALSE(is_unassigned_in_ranges(0x03A3));
  CHECK_FALSE(is_unassigned_in_ranges(0xAC00));
}

TEST_CASE("screen scale is (DPI / 96) x session.font_scale, base text 16 px x scale", "[pilot][gui_skeleton][fonts]") {
  CHECK_THAT(screen_scale(96, 1.0), WithinAbs(1.0, 1e-12));
  CHECK_THAT(screen_scale(144, 1.0), WithinAbs(1.5, 1e-12));
  CHECK_THAT(screen_scale(192, 1.25), WithinAbs(2.5, 1e-12));
  CHECK_THAT(base_font_px(96, 1.0), WithinAbs(16.0, 1e-12));
  CHECK_THAT(base_font_px(144, 1.0), WithinAbs(24.0, 1e-12));
  CHECK_THAT(base_font_px(120, 0.75), WithinAbs(15.0, 1e-12));
  CHECK_THAT(screen_scale(0, 1.0), WithinAbs(1.0, 1e-12));  // invalid window: 96 DPI
}

TEST_CASE("session.font_scale outside [0.75, 3.0] falls back to 1.0", "[pilot][gui_skeleton][fonts]") {
  CHECK(sanitize_font_scale(0.75) == 0.75);
  CHECK(sanitize_font_scale(3.0) == 3.0);
  CHECK(sanitize_font_scale(1.5) == 1.5);
  CHECK(sanitize_font_scale(0.7499) == 1.0);
  CHECK(sanitize_font_scale(3.0001) == 1.0);
  CHECK(sanitize_font_scale(std::numeric_limits<double>::quiet_NaN()) == 1.0);
  CHECK(sanitize_font_scale(std::numeric_limits<double>::infinity()) == 1.0);
}
