// SPDX-License-Identifier: MIT
#pragma once

#include <tuple>
#include "gui/app/widgets.hpp"
#include "gui/display/draw/symbols.hpp"

namespace sim::gui::gantt {
inline void marker_legend(Theme theme, const Strings& strings, bool release_span, bool track_ended) {
  ImGui::TextDisabled("%s", strings.tr("panel.gantt.markers"));
  const float h = ImGui::GetTextLineHeight();
  const float r = std::max(3.5f, h * .28f);
  auto entry = [&](const char* key, auto glyph) {
    const auto label = strings.tr(key);
    ui::same_line_if_fits(ImGui::CalcTextSize(label).x + 2 * r + ImGui::GetStyle().ItemSpacing.x);
    ImGui::BeginGroup();
    const auto p = ImGui::GetCursorScreenPos();
    glyph(ImGui::GetWindowDrawList(), ImVec2{p.x + r, p.y + .5f * h});
    ImGui::Dummy({2 * r, h});
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
    ImGui::EndGroup();
    ui::hover_reason(strings.tr(std::string(key) + "_tip"));
  };
  using display::TimelineMark;
  for (auto [mark, key] : {std::pair{TimelineMark::LATE, "panel.gantt.late_mark"},
        {TimelineMark::CLAMP, "panel.gantt.clamp_mark"}, {TimelineMark::DISCARD, "panel.gantt.discard_mark"},
        {TimelineMark::DECISION_REPORT, "panel.gantt.decision_mark"}})
    entry(key, [&](ImDrawList* dl, ImVec2 c) { display::draw_timeline_marker(dl, c, mark, r, theme); });
  if (release_span) entry("panel.gantt.release_span", [&](ImDrawList* dl, ImVec2 c) {
    display::draw_release_span(dl, {c.x-r,c.y-r}, {c.x+r,c.y+r}, theme);
  });
  if (track_ended) entry("panel.gantt.track_ended", [&](ImDrawList* dl, ImVec2 c) {
    display::draw_track_symbol(dl, c, display::TrackGlyph::ENDED, {theme, r, 1.5f, false}, false);
  });
}
}  // namespace sim::gui::gantt
