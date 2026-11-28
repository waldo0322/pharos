// SPDX-License-Identifier: MIT
#pragma once

#include "gui/app/widgets.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::ui {
// These bounds are present before the simulator produces its first look.
inline bool map_boundary_legend(const Strings& strings, float scale, bool field_of_view, bool ranges) {
  const float h = ImGui::GetTextLineHeight();
  const ImU32 color = ImGui::GetColorU32(ImGuiCol_TextDisabled);
  auto entry = [&](bool dotted, const char* name, const char* tip) {
    ImGui::BeginGroup();
    const auto p = ImGui::GetCursorScreenPos();
    const ImVec2 c{p.x + h*.5f, p.y + h*.5f};
    auto* list = ImGui::GetWindowDrawList();
    if (dotted) {
      for (int i = -1; i <= 1; ++i) list->AddCircleFilled({c.x+i*h*.3f,c.y}, 1.25f*scale, color);
    } else list->AddLine({c.x-h*.4f,c.y+h*.3f}, {c.x+h*.4f,c.y-h*.3f}, color);
    ImGui::Dummy({h,h});
    ImGui::SameLine(0, 2*scale);
    ImGui::TextUnformatted(name);
    ImGui::EndGroup();
    ImGui::SetItemTooltip("%s", strings.tr(tip));
  };
  if (field_of_view) entry(false, "Field of view", "geo.layer.fov_tip");
  if (ranges) {
    if (field_of_view) same_line_if_fits("    Min / max range");
    entry(true, "Min / max range", "geo.layer.receive_window_tip");
  }
  return field_of_view || ranges;
}
}  // namespace sim::gui::ui
