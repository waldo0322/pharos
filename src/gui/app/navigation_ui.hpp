// SPDX-License-Identifier: MIT
#pragma once

#include <imgui_internal.h>

#include "gui/model/shell_actions.hpp"

namespace sim::gui {

inline void finish_typed_frame(ShellActions& actions) {
  if (actions.typed_edit && (actions.typed_edit->owner.widget != ImGui::GetActiveID() || !GImGui->ActiveIdIsAlive))
    actions.commit_typed();
}

// A region owns the controls in its nested tables and scrolling children.
inline ImGuiWindow* keyboard_region(ImGuiWindow* window) {
  for (auto* w = window; w; w = w->ParentWindow) {
    if (w == w->RootWindow) return w;
    const std::string_view full = w->Name;
    const auto name = full.substr(full.rfind('/') + 1);
    for (const auto part : {"upper-content-", "lower-content-", "findings_", "details_", "##report_page_",
                            "##foreground_summary_", "##retained_evidence_", "##terminal_report_",
                            "##retained_timeline_", "##report_", "##row_"})
      if (name.starts_with(part)) return w;
  }
  return window;
}

inline void widget_tip(const char* text) {
  const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled |
                                            ImGuiHoveredFlags_NoNavOverride);
  const bool focused = GImGui->NavCursorVisible && ImGui::IsItemFocused() && !GImGui->HoveredId &&
                       !GImGui->HoveredIdPreviousFrame && !GImGui->HoveredIdIsDisabled;
  if (!hovered && !focused) return;
  if (!hovered) ImGui::SetNextWindowPos({ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y});
  ImGui::SetTooltip("%s", text);
}

// Dock focus and scrolling take effect on different frames. Acknowledge only the visible item.
inline void reveal_last_item(Navigation& nav) {
  if (!nav.pending) return;
  nav.seen = true;
  auto* window = ImGui::GetCurrentWindow();
  const auto id = ImGui::GetItemID();
  const ImRect rect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
  ImGui::ScrollToRectEx(window, rect, ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_KeepVisibleCenterY);
  if (!id || !ImGui::IsItemVisible() || window->Hidden ||
      !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
  const bool focused = GImGui->NavId == id && GImGui->NavWindow == window;
  ImGui::SetFocusID(id, window);
  ImGui::SetNavCursorVisible(true);
  if (focused) {
    if (nav.to.widget && ImGui::GetActiveID() != id) ImGui::ActivateItemByID(id);
    nav.pending = false;
  }
}

}  // namespace sim::gui
