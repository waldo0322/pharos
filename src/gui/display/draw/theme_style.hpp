// SPDX-License-Identifier: MIT
// Theme colours of the window chrome from the 13.4.3 tokens: window and popup backgrounds (DARK_PANEL / LIGHT_PANEL),
// body and muted text (TEXT_* / MUTED_*), and the plot area (DARK_BG / LIGHT_BG). Call after ImGui::StyleColors*()
// so the remaining stock colours stay as they are.
#pragma once

#include <imgui.h>
#include <implot.h>

#include "gui/display/colors.hpp"

namespace sim::gui::display {

ImVec4 im_color4(Color c, double alpha = 1.0) noexcept;

void apply_theme_colors(ImGuiStyle& style, Theme t) noexcept;
void apply_plot_colors(ImPlotStyle& style, Theme t) noexcept;

}  // namespace sim::gui::display
