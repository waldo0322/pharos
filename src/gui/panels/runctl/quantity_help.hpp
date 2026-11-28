// SPDX-License-Identifier: MIT
#pragma once

#include <imgui.h>
#include <string>
#include "gui/model/strings.hpp"

namespace sim::gui {

// Match the literal pieces of a formatted label (e.g. "Lateness, quantile {p}").
inline bool matches_caption(std::string_view pattern, std::string_view caption) {
  while (true) {
    const auto open = pattern.find('{');
    if (open == pattern.npos) return caption == pattern;
    if (!caption.starts_with(pattern.substr(0, open))) return false;
    caption.remove_prefix(open);
    const auto close = pattern.find('}', open + 1);
    if (close == pattern.npos) return false;
    pattern.remove_prefix(close + 1);
    if (pattern.empty()) return !caption.empty();
    const auto literal = pattern.substr(0, pattern.find('{'));
    if (literal.empty()) return false;
    const auto next = caption.find(literal, 1);
    if (next == caption.npos) return false;
    caption.remove_prefix(next);
  }
}

// Render models also serve headless readers and supply already-formatted captions.
// Resolve their original glossary entry only when the corresponding item is hovered.
inline void caption_help(const Strings& strings, std::string_view prefix, std::string_view caption) {
  if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) return;
  for (const auto& row : string_rows()) {
    const std::string_view key = row.key;
    if (!key.starts_with(prefix) || key.ends_with("_tip")) continue;
    if (!matches_caption(row.en, caption)) continue;
    const std::string tip_key = std::string(key) + "_tip";
    const char* help = strings.tr(tip_key);
    if (help != tip_key.data()) ImGui::SetTooltip("%s", help);
    return;
  }
}

}  // namespace sim::gui
