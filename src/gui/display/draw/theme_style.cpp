// SPDX-License-Identifier: MIT
#include "gui/display/draw/theme_style.hpp"
#include "gui/app/widgets.hpp"

namespace sim::gui::display {

ImVec4 im_color4(Color c, double alpha) noexcept {
  const Rgb8 v = rgb(c);
  return ImVec4(static_cast<float>(v.r) / 255.0f, static_cast<float>(v.g) / 255.0f, static_cast<float>(v.b) / 255.0f,
                static_cast<float>(alpha));
}

void apply_theme_colors(ImGuiStyle& style, Theme t) noexcept {
  ui::control_style(style, t == Theme::LIGHT, style.FontScaleMain * style.FontScaleDpi);
  const ImVec4 panel = im_color4(panel_background(t));
  style.Colors[ImGuiCol_Text] = im_color4(body_text(t));
  style.Colors[ImGuiCol_TextDisabled] = im_color4(muted_text(t));
  style.Colors[ImGuiCol_WindowBg] = panel;
  style.Colors[ImGuiCol_ChildBg] = panel;
  style.Colors[ImGuiCol_PopupBg] = t == Theme::LIGHT ? ImVec4(.98f,.98f,.98f,1) : ImVec4(.17f,.18f,.20f,1);
  style.Colors[ImGuiCol_MenuBarBg] = panel;
}

void apply_plot_colors(ImPlotStyle& style, Theme t) noexcept {
  style.Colors[ImPlotCol_PlotBg] = im_color4(plot_background(t));
  style.Colors[ImPlotCol_AxisText] = im_color4(muted_text(t));
  style.Colors[ImPlotCol_TitleText] = im_color4(body_text(t));
  style.Colors[ImPlotCol_InlayText] = im_color4(body_text(t));
  style.Colors[ImPlotCol_LegendText] = im_color4(body_text(t));
}

}  // namespace sim::gui::display
