// SPDX-License-Identifier: MIT
#include "gui/panels/results/panel_widgets.hpp"
#include "gui/app/widgets.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include <cstdint>

#include "gui/panels/results/run_folder_source.hpp"
#include "gui/replay/run_files.hpp"

namespace sim::gui::results {

bool draw_no_folder(const PanelContext& ctx, bool have_folder) {
  if (!ctx.read_only_report && !shows_run_files(ctx.vm.state)) {
    ImGui::TextDisabled("%s", ctx.str.tr("panel.results.info.no_run"));
    return true;
  }
  if (!have_folder) {
    ImGui::TextDisabled("%s", ctx.str.tr("panel.results.info.no_folder"));
    return true;
  }
  return false;
}

void draw_file_note(const Strings& str, std::string_view key, std::string_view file, std::string_view detail) {
  const std::string line = str.fmt(key, {{"file", file}, {"detail", detail}});
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("%s", line.c_str());
  ImGui::PopTextWrapPos();
}

bool reveal_selection(int selected_row) {
  auto* state = ImGui::GetStateStorage();
  const auto row_key = ImGui::GetID("##previous_report_row");
  const auto height_key = ImGui::GetID("##previous_list_height");
  const float height = ImGui::GetWindowHeight();
  const bool reveal = selected_row >= 0 && (state->GetInt(row_key, -1) != selected_row ||
                                            height < state->GetFloat(height_key, height));
  state->SetInt(row_key, selected_row);
  state->SetFloat(height_key, height);
  return reveal;
}

void draw_qualifications(const Qualifications& rows) {
  if (!ImGui::BeginTable("##qualifications", 2)) return;
  const auto longest = std::max_element(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
    return ImGui::CalcTextSize(a.first.c_str()).x < ImGui::CalcTextSize(b.first.c_str()).x;
  });
  ui::table_column("Qualification", false, longest != rows.end() ? longest->first.c_str() : "Qualification");
  ui::table_column("Value", true);
  for (const auto& [label, value] : rows) {
    ui::detail_identity(label.c_str(), value);
    if (label == "Policy components with access to target class")
      ui::hover_reason("These components could use the target class when making scheduling decisions.");
    else if (label == "Targets outside the validated range of the source model")
      ui::hover_reason("These target coordinates fall outside the range of positions used to validate the source model.");
    else if (value == "Unavailable") ui::hover_reason("This run did not record this information.");
  }
  ImGui::EndTable();
}

bool open_in_explorer(std::string_view folder_utf8) {
  const std::wstring dir = replay::path_from_utf8(folder_utf8).wstring();
  const HINSTANCE r = ShellExecuteW(nullptr, L"explore", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  return reinterpret_cast<std::intptr_t>(r) > 32;
}

}  // namespace sim::gui::results
