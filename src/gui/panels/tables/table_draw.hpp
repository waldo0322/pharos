// SPDX-License-Identifier: MIT
// Dear ImGui helpers of the table screens TRACKS and EVENTS: the "all + choices" combo of the filters, a text box on
// a std::string, and the cell text with the 13.4.4 cut rule (display::fitted_text). Call inside an ImGui window.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

#include <imgui.h>

namespace sim::gui::tables {

// A combo whose first entry is all_text (value "") followed by choices. Returns true when value changed.
bool choice_combo(const char* id, std::string& value, std::span<const std::string> choices, const char* all_text,
                  float width_px);
// A combo over fixed labels; index is the chosen entry. Returns true when it changed.
bool index_combo(const char* id, int& index, std::span<const char* const> labels, float width_px);
// A single-line text box bound to text (grows as needed), with a grey hint while empty. Returns true when edited;
// *entered (optional) is set when Enter was pressed in it.
bool text_box(const char* id, std::string& text, const char* hint, float width_px, bool* entered = nullptr);
// Cell text cut to the cell width with "…" and the whole text on mouse-over (13.4.4).
void cell_text(std::string_view text);
// A filter bar that wraps: each group of items (a label and its field) continues the current line when it fits before
// the right edge, else starts a new line, so a narrow docked screen keeps every filter reachable. reserve_px keeps
// the top-right corner free for the shell's TRUTH badge (13.3.2).
class FlowRow {
 public:
  explicit FlowRow(float reserve_px);
  void next(float group_width_px);  // call before each group
  // Width of a label, the item spacing and a field of field_px; of a checkbox with its label.
  static float labelled(const char* label, float field_px);
  static float checkbox(const char* label);

 private:
  float right_ = 0.0f;
  bool first_ = true;
};
// The fold arrow in front of a filter bar: the further filters show when the user opened them, or, before the user
// chose, when the screen is at least wide_px wide (a narrow docked screen keeps its rows for the table). Returns
// whether they show.
bool filter_fold(const char* id, std::optional<bool>& user_open, float wide_px);
// The width the shell's TRUTH badge takes at the top right of a screen of scale ctx.scale (gui/app/shell_ui.cpp).
float truth_badge_width(float scale);

// First width of a fixed column: the wider of its head and a typical cell, plus room for the sort arrow. Cut cells
// measure only their cut width, so a column cannot fit itself to its cells; the user may resize it.
float column_width(std::string_view head, std::string_view sample);

}  // namespace sim::gui::tables
