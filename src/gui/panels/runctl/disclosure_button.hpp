// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <imgui.h>

namespace sim::gui {

// Keep the label and the disclosure arrow in one keyboard-focusable control.
inline bool disclosure_button(const char* label) {
  const auto& style = ImGui::GetStyle();
  const float radius = ImGui::GetFontSize() * 0.24f;
  const float width = ImGui::CalcTextSize(label, nullptr, true).x + 2.0f * style.FramePadding.x +
                      style.ItemInnerSpacing.x + 2.0f * radius;
  ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
  const bool pressed = ImGui::Button(label, ImVec2(width, 0.0f));
  ImGui::PopStyleVar();
  if (ImGui::IsItemVisible()) {
    const ImVec2 edge = ImGui::GetItemRectMax();
    const float x = edge.x - style.FramePadding.x - radius;
    const float y = (ImGui::GetItemRectMin().y + edge.y) * 0.5f;
    ImGui::GetWindowDrawList()->AddTriangleFilled({x - radius, y - radius * 0.5f},
        {x + radius, y - radius * 0.5f}, {x, y + radius * 0.75f}, ImGui::GetColorU32(ImGuiCol_Text));
  }
  return pressed;
}

}  // namespace sim::gui
