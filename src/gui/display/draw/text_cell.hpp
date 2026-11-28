// SPDX-License-Identifier: MIT
// Table and read-out text with the 13.4.4 truncation rule: a string too wide for its cell ends with U+2026 and the
// whole string appears on mouse-over; a cut number is never shown silently. Call inside an ImGui window or table cell.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <string_view>

#include <imgui.h>

namespace sim::gui::display {

// Draws text into the available width of the current cell (ImGui::GetContentRegionAvail().x); colour col, or the
// style text colour when col is 0. Returns true when the text was cut.
bool fitted_text(std::string_view text, ImU32 col = 0);
// The same with an explicit width in pixels.
bool fitted_text(std::string_view text, float width_px, ImU32 col);

}  // namespace sim::gui::display
