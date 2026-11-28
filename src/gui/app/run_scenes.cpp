// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/app/shell_ui.hpp"

#include "imgui.h"
#include "imgui_internal.h"

#include "gui/app/file_dialogs.hpp"

namespace sim::gui {
void ShellUi::record_text(std::string_view line) {
  if (!script_mode_) return;
  report_.scene_text.append(line);
  report_.scene_text.push_back('\n');
}

void ShellUi::scene_line(std::string_view line) {
  record_text(line);
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(line.data(), line.data() + line.size());
  ImGui::PopTextWrapPos();
}

void ShellUi::pick_scenario() {
  if (auto path = pick_shell_path(hwnd_, core_, ShellPicker::OpenScenario)) {
    UserEventArgs args;
    args.path = *path;
    raise(GuiEvent::OPEN_SCENARIO, args);
  }
}

std::optional<std::string> ShellUi::pick_scenario_save(std::string id) {
  if (save_picker) return save_picker();
  if (script_mode_) return {};
  return pick_shell_path(hwnd_, core_, core_.save_requires_copy() ? ShellPicker::SaveCopy : ShellPicker::SaveScenario,
                         last_save_directory_, std::move(id));
}

void ShellUi::save_scenario(bool save_as) {
  if (!core_.commit_typed()) { core_.cancel_discard_save(); return; }
  if (core_.save_requires_copy()) {
    auto suggestion = core_.identity().scenario_id + (core_.protected_inputs() ? "-B" : "-COPY");
    if (!core_.id_error(suggestion).empty() || suggestion.size() >= copy_id_.size()) suggestion = "SCN-COPY";
    copy_id_.fill(0);
    std::copy(suggestion.begin(), suggestion.end(), copy_id_.begin());
    save_copy_requested_ = true;
    return;
  }
  if (!save_as && !core_.file_path().empty()) {
    raise(GuiEvent::SAVE);
    return;
  }
  const auto path = pick_scenario_save(core_.identity().scenario_id);
  if (path) {
    UserEventArgs args;
    args.path = *path;
    raise(GuiEvent::SAVE, args);
    pending_save_path_ = *path;
  } else core_.cancel_discard_save();
}

void ShellUi::save_copy_dialog() {
  const auto& s = core_.strings();
  const std::string title = std::string("Save scenario copy###save_copy");
  if (save_copy_requested_) {
    ImGui::OpenPopup(title.c_str());
    save_copy_requested_ = false;
    center_save_copy_ = true;
  }
  if (!ui::begin_dialog(title.c_str(), false, center_save_copy_ ? ImGuiCond_Always : ImGuiCond_Appearing)) return;
  if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    center_save_copy_ = false;
  ImGui::TextWrapped("%s", core_.protected_inputs() ? "Choose a new ID and file for the candidate scenario." :
                                                       s.tr("editor.save.standard_file"));
  if (core_.protected_inputs() && !core_.trial_issue().empty()) ImGui::TextWrapped("%s", core_.trial_issue().c_str());
  if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
  ui::label_control(s.tr("editor_panels.template.id_hint"));
  ImGui::InputText("##scenario-copy-id", copy_id_.data(), copy_id_.size(), ImGuiInputTextFlags_AutoSelectAll);
  const auto error = core_.id_error(copy_id_.data());
  const char* reason = error.empty() ? "" : copy_id_[0] ? s.tr(error) : "Enter a new scenario ID.";
  ui::status_slot(reason);
  const auto choice = ui::dialog_actions({{"Save as...", error.empty(), reason}, {s.tr("button.cancel")}},
                                          -1, false, 0);
  if (choice == 0) {
    if (auto path = pick_scenario_save(copy_id_.data())) {
      pending_save_path_ = *path;
      UserEventArgs args;
      args.text = copy_id_.data();
      args.path = *path;
      if (core_.protected_inputs()) {
        if (core_.make_candidate_copy(args)) { core_.finish_discard_save(); ImGui::CloseCurrentPopup(); }
      } else {
        raise(GuiEvent::SAVE, args);
        ImGui::CloseCurrentPopup();
      }
    }
  }
  if (choice == 1 || ImGui::IsKeyPressed(ImGuiKey_Escape)) { core_.cancel_discard_save(); ImGui::CloseCurrentPopup(); }
  ImGui::EndPopup();
}

}  // namespace sim::gui
