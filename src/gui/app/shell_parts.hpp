// SPDX-License-Identifier: MIT
// Parts of the window shell that come from units configured after gui_shell; cmake/units/gui_shell.cmake generates
// their definitions at the end of configuration, next to the screen table (make_screen_panel).
#pragma once

#include "gui/model/session.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"

struct ImGuiStyle;

namespace sim::gui {

// The replay controls of 13.2.15 (unit gui_replay: play, pause, speed list, event, track and target jumps, scrub bar)
// for vm.replay, drawn into the current window. False when the view model has no replay service or the build has no
// gui_replay unit.
bool draw_replay_controls_bar(const ViewModel& vm, const Strings& str, float scale);

// The 13.4.3 colours of unit gui_display on the window chrome (DARK_PANEL / LIGHT_PANEL windows, TEXT_* and MUTED_*
// text) and the ImPlot plot area (DARK_BG / LIGHT_BG); nothing without that unit (the stock Dear ImGui colours).
void apply_display_colors(ImGuiStyle& style, Theme theme);

}  // namespace sim::gui
