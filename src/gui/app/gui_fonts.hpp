// SPDX-License-Identifier: MIT
// Screen font of CH13 13.1.5 and CH02 2.10.10: two OFL-1.1 fonts built into the executable and
// merged into one Dear ImGui font.
#pragma once

#include <vector>

#include "gui/font_ranges.hpp"

struct ImFont;

namespace sim::gui {

// Resource IDs written by cmake/units/gui_skeleton.cmake into the generated .rc file.
inline constexpr int kResAppIcon = 1;       // pharos.ico (ICON)
inline constexpr int kResBaseFont = 101;    // NotoSans-Regular.ttf
inline constexpr int kResHangulFont = 102;  // NotoSansKR-Regular.ttf

struct FontBlob {
  void* data = nullptr;  // resource memory: lives as long as the process
  int size = 0;
};

FontBlob load_font_resource(int resource_id);

// Adds the base font, then merges the Hangul font into it (MergeMode). Returns the font or nullptr.
ImFont* build_screen_font(const FontBlob& base, const FontBlob& hangul);

struct RangeCoverage {
  const GlyphRange* range = nullptr;
  int assigned = 0;     // code points of the range that Unicode assigns
  int from_base = 0;    // drawn from the base font (source 0)
  int from_hangul = 0;  // only in the Hangul font (source 1)
  std::vector<char32_t> missing;  // assigned code points in neither font
};

// Which font source supplies each code point of the 13.1.5 ranges (cmap lookup, no rasterising).
std::vector<RangeCoverage> screen_font_coverage(ImFont* font);

}  // namespace sim::gui
