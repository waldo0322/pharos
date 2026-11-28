// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdio>

#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"
#include "gui/replay/playback_time.hpp"

namespace sim::gui::replay {

// The host reserves the rail gutter in its work rectangle even when the scrollbar is hidden.
inline float replay_rail_width() {
  return std::max(1.f, std::min(ImGui::GetContentRegionAvail().x,
      ImGui::GetCurrentWindow()->WorkRect.Max.x - ImGui::GetCursorScreenPos().x));
}

// The caller owns the clock and feedback. A single run and a pair use the same
// controls even though their seek commands update different observation views.
template<class Player>
void draw_playback_fields(Player& player, const Strings& s, std::int64_t wall, std::string& feedback,
                          bool linked) {
  const auto& clock = player.clock();
  const bool ended = player.t_disp(wall) == clock.t_end();
  const bool playing = clock.playing();
  if (!linked) {
    ui::subheading(s.tr("replay.controls.playback"));
    ImGui::TextUnformatted(s.tr(ended ? "replay.controls.ended" : playing ? "replay.controls.playing" : "replay.controls.paused"));
  }
  const auto& style = ImGui::GetStyle();
  const float width = linked ? ImGui::GetContentRegionAvail().x : replay_rail_width();
  const float button_width = ImGui::CalcTextSize(s.tr("replay.controls.restart")).x + 2 * style.FramePadding.x;
  const std::string button = std::string(s.tr(playing ? "replay.controls.pause" : ended ?
                                "replay.controls.restart" : "replay.controls.play")) + "###play";
  ImGui::BeginDisabled(clock.t_end() == 0);
  const ImVec2 extent{linked ? std::min(width, button_width) : width, 0};
  if (playing ? ui::ordinary_action(button.c_str(), extent) : ui::primary_action(button.c_str(), extent)) {
    feedback.clear();
    player.toggle(wall);
  }
  ImGui::EndDisabled();
  ui::hover_reason(s.tr(!clock.t_end() ? "replay.controls.empty" : playing ? "replay.controls.pause_tip" :
                        ended ? "replay.controls.restart_tip" : "replay.controls.play_tip"));

  const auto speed_label = [&](std::int64_t pm) {
    return pm ? speed_factor_text(pm) : std::string(s.tr("replay.controls.speed_max"));
  };
  const float label_width = std::max(ImGui::CalcTextSize(s.tr("replay.controls.speed")).x,
                                     ImGui::CalcTextSize(s.tr("replay.controls.time")).x);
  const float input_width = std::max(ImGui::CalcTextSize(s.tr("replay.controls.speed_max")).x,
                                     ImGui::CalcTextSize("000.000").x) + ImGui::GetFrameHeight() + 2 * style.FramePadding.x;
  auto field = [&](const char* label, const char* help) {
    if (linked && ImGui::GetItemRectMax().x + 2 * style.ItemSpacing.x + label_width + input_width <=
                      ImGui::GetCursorScreenPos().x + width) ImGui::SameLine();
    const auto start = ImGui::GetCursorPosX();
    const auto available = linked ? ImGui::GetContentRegionAvail().x : width;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(s.tr(label));
    ui::hover_reason(s.tr(help));
    if (available >= label_width + style.ItemSpacing.x + input_width)
      ImGui::SameLine(start + label_width + style.ItemSpacing.x);
    ImGui::SetNextItemWidth(std::min(input_width, linked ? ImGui::GetContentRegionAvail().x : replay_rail_width()));
  };
  field("replay.controls.speed", "replay.controls.speed_tip");
  const auto current_speed = speed_label(clock.speed_pm());
  if (ui::value_combo("##playback_speed", current_speed.c_str())) {
    feedback.clear();
    for (const auto step : kSpeedSteps) {
      const bool current = step == clock.speed_pm();
      if (ImGui::Selectable(speed_label(step).c_str(), current)) player.set_speed(step, wall);
      if (current) ImGui::SetItemDefaultFocus();
      ui::hover_reason(s.tr(step ? "replay.controls.speed_tip" : "replay.controls.speed_max_tip"));
    }
    ImGui::EndCombo();
  } else ui::hover_reason((current_speed + " · " + s.tr("replay.controls.speed_tip")).c_str());
  field("replay.controls.time", "replay.controls.time_tip");
  const auto readout = time_readout(player.t_disp(wall));
  const auto value = readout.substr(0, readout.find(' '));
  char seconds[64];
  std::snprintf(seconds, sizeof(seconds), "%s", value.c_str());
  if (ImGui::InputText("##playback_seconds", seconds, sizeof(seconds),
                       ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
    feedback.clear();
    if (value != seconds) {
      if (const auto t = playback_time_input(seconds, clock.t_end(), s, feedback)) player.seek(*t, wall);
    }
  } else if (ImGui::IsItemEdited()) feedback.clear();
  ui::hover_reason(s.tr("replay.controls.time_tip"));
  if (linked && ended) {
    ui::same_line_if_fits(s.tr("replay.controls.ended"));
    ImGui::TextUnformatted(s.tr("replay.controls.ended"));
  }
  if (linked) ui::same_line_if_fits(s.tr("replay.controls.empty"));
  ui::status_slot(feedback);
}

template<class Player>
void draw_playback_bar(Player& player, const Strings& s, std::int64_t wall, std::string& feedback,
                       const std::string& end_label) {
  const auto end = player.clock().t_end();
  double position = end ? static_cast<double>(player.t_disp(wall)) / static_cast<double>(end) : 0.;
  const double first = 0., last = 1.;
  const auto time = time_readout(player.t_disp(wall));
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(time.c_str());
  const float label_space = std::max(0.f, ImGui::CalcTextSize(time_readout(end).c_str()).x - ImGui::CalcTextSize(time.c_str()).x);
  ImGui::SameLine(0.f, ImGui::GetStyle().ItemSpacing.x + label_space);
  const float width = std::max(1.f, ImGui::GetContentRegionAvail().x -
      ImGui::CalcTextSize(end_label.c_str()).x - ImGui::GetStyle().ItemSpacing.x);
  ImGui::BeginDisabled(end == 0);
  ImGui::SetNextItemWidth(width);
  if (ImGui::SliderScalar("##recording_scrubber", ImGuiDataType_Double, &position, &first, &last, "",
                          ImGuiSliderFlags_NoInput | ImGuiSliderFlags_NoRoundToFormat)) {
    const auto us = position * static_cast<double>(end);
    player.seek(us >= static_cast<double>(end) ? end : static_cast<Time>(us), wall);
    feedback.clear();
  }
  ImGui::EndDisabled();
  ui::hover_reason(s.tr(end ? "replay.controls.scrubber_tip" : "replay.controls.empty"));
  ImGui::SameLine();
  ImGui::TextUnformatted(end_label.c_str());
  ui::hover_reason(s.tr("replay.controls.endpoint_tip"));
}

template<class Player>
void draw_linked_transport(Player& pair, const Strings& s, std::int64_t wall, std::string& feedback,
                           Time end_a, Time end_b) {
  draw_playback_fields(pair, s, wall, feedback, true);
  draw_playback_bar(pair, s, wall, feedback, s.fmt("replay.controls.pair_endpoint",
      {{"a", plain_number(end_a / 1e6)}, {"b", plain_number(end_b / 1e6)}}));
}

}  // namespace sim::gui::replay
