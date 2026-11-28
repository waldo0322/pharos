// SPDX-License-Identifier: MIT
// Dear ImGui helpers shared by the three editor screens: a std::string text box, the theme colours of 13.4.3 that the
// screens use (muted text, the attention text of a mark, the red border of CFG_RANGE, the frame of a field a
// validation message points at), and tooltips.
#pragma once

#include <string>
#include <string_view>

#include <imgui.h>

#include "gui/display/colors.hpp"

namespace sim::gui::editor_panels {

ImVec4 muted_color(Theme t) noexcept;
// Text of a mark (rule token, input error): ORANGE in DARK (rule 1 allows it for text), body text in LIGHT.
ImVec4 attention_color(Theme t) noexcept;
// The CFG_RANGE border of 13.2.2 (red border): VERMILLION, a line colour in both themes.
ImU32 range_border_color() noexcept;
// The frame of a field a validation message points at (REQ-GUI-037): YELLOW in DARK, BLUE in LIGHT (rules 1, 2).
ImU32 highlight_border_color(Theme t) noexcept;

// A single-line text box on a std::string; returns true when the text changed this frame.
bool input_text(const char* id, const char* hint, std::string& text, ImGuiInputTextFlags flags = 0);
// A frame around the last item.
void frame_last_item(ImU32 color, float thickness);
bool input_wrapped(const char* id, std::string& text, float width);
// A table cell whose whole width answers the mouse (the copy of Ctrl+C), not only its text: mark the start before the
// cell's content, ask after it.
class CellArea {
 public:
  CellArea() : start_(ImGui::GetCursorScreenPos()), width_(ImGui::GetContentRegionAvail().x) {}
  bool hovered() const;

 private:
  ImVec2 start_;
  float width_;
};
// Match the three columns of the Duration form above, including run-only rows.
inline void run_form_columns() {
  ImGui::TableSetupColumn("Setting", ImGuiTableColumnFlags_WidthStretch, 1.2f);
  ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.65f);
  ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthStretch, 1.f);
}
void tooltip_last_item(std::string_view text);
void text_colored(const ImVec4& c, std::string_view s);
void text_muted(Theme t, std::string_view s);
// Wrapped body text.
void text_wrapped(std::string_view s);
std::string fit_label(std::string_view text, float width);
// A table group heading can use the remaining columns of its otherwise empty row.
bool table_group_heading(const std::string& text, bool disclosure);
// Keep a scrolling form's bottom edge on a complete row. The table still lays
// out all rows so its enclosing child keeps its full scroll range.
class WholeTableRows {
 public:
  explicit WholeTableRows(const char* table, bool single_line_estimate = false);
  void row();
  ~WholeTableRows();
 private:
  ImGuiStorage* storage_;
  ImGuiID id_;
  float top_;
  int rows_ = 0;
};
bool selectable_wrapped(const char* id, std::string_view label, bool selected,
                        ImGuiSelectableFlags flags = ImGuiSelectableFlags_None, float width = 0);

}  // namespace sim::gui::editor_panels
