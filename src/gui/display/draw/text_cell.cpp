// SPDX-License-Identifier: MIT
#include "gui/display/draw/text_cell.hpp"

#include <string>

#include "gui/display/number_text.hpp"

namespace sim::gui::display {

bool fitted_text(std::string_view text, ImU32 col) {
  return fitted_text(text, ImGui::GetContentRegionAvail().x, col);
}

bool fitted_text(std::string_view text, float width_px, ImU32 col) {
  const FittedText f = fit_text(text, width_px, [](std::string_view s) {
    return ImGui::CalcTextSize(s.data(), s.data() + s.size()).x;
  });
  if (col != 0) ImGui::PushStyleColor(ImGuiCol_Text, col);
  ImGui::TextUnformatted(f.text.data(), f.text.data() + f.text.size());
  if (col != 0) ImGui::PopStyleColor();
  if (f.truncated && ImGui::IsItemHovered()) {
    const std::string full(text);
    ImGui::SetTooltip("%s", full.c_str());
  }
  return f.truncated;
}

}  // namespace sim::gui::display
