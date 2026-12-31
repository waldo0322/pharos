// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/panels/runctl/disclosure_button.hpp"
#include "gui/panels/gantt/gantt_layout.hpp"
#include "gui/display/policy_identity.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/navigation_ui.hpp"
#include "gui/app/file_dialogs.hpp"
#include "imgui_internal.h"
#include <chrono>
#include <ctime>
#include <format>
#include "gui/panels/results/results_panel.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <filesystem>
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/runctl/run_folder.hpp"
#include "gui/model/display_text.hpp"
#include "gui/replay/run_files.hpp"

namespace sim::gui {
using I = ScreenId;
using W = Workspace;
using S = GuiState;

void ShellUi::open_results(std::string path) {
  if (path.empty() || engine_alive(core_.state())) return;
  if (core_.state() == S::COMPARE && (path == side_folder(Evidence::Baseline) || path == side_folder(Evidence::Candidate))) {
    open_side(path == side_folder(selected_side_) ? selected_side_ :
              path == side_folder(Evidence::Baseline) ? Evidence::Baseline : Evidence::Candidate, W::Results, false);
    return;
  }
  if (core_.state() == S::REPLAY && path == core_.view().run_folder) {
    visit({W::Results, Evidence::Current, {}, I::RESULTS});
    return;
  }
  std::error_code ec;
  if (!std::filesystem::is_directory(replay::path_from_utf8(path), ec)) {
    core_.notice("Run folder unavailable: " + path, path);
    return;
  }
  if (!results::has_report_files(replay::path_from_utf8(path))) {
    core_.notice("No PHAROS run record or report files found in " + path, path);
    return;
  }
  folder_facts_.erase(path);
  visit({W::Results,Evidence::Saved,path,I::RESULTS});
  if (location_.folder != path) return;
  add_recent_result(core_.session_file(),path);
  session_changed_ = true;
  focus_slot_ = 0;
}
bool ShellUi::comparable_result() {
  auto* report = dynamic_cast<results::ReportWorkspace*>(&panel_adapter(0, I::RESULTS));
  return report && report->comparable();
}

void ShellUi::pick_results() {
  auto path = results_picker ? results_picker() : script_mode_ ? std::nullopt :
      pick_shell_path(hwnd_, core_, ShellPicker::Results);
  if (path) open_results(*path);
}
void ShellUi::recent_results() {
  auto& recent = core_.session_file().recent_results;
  if (recent.empty() || !ImGui::BeginMenu("Recent results")) return;
  std::string selected;
  for (const auto& path : recent) {
    ImGui::PushID(path.c_str());
    const auto label = folder_facts(path).label + " · " + saved_time(path);
    if (ImGui::MenuItem(label.c_str())) selected = path;
    widget_tip(path.c_str());
    ImGui::PopID();
  }
  ImGui::Separator();
  if (ImGui::MenuItem("Clear recent results")) { recent.clear(); session_changed_ = true; }
  ImGui::EndMenu();
  if (!selected.empty()) open_results(std::move(selected));
}
void ShellUi::begin_trial() {
  auto origin = bookmark();
  core_.change_policy_for_comparison(location_.evidence == Evidence::Saved ? folder() : std::string{});
  if (!core_.choosing_policy()) return;
  trial_places_.push_back({std::move(origin), back_, forward_});
}

void ShellUi::trial_actions() {
  const auto* a = core_.baseline();
  if (!a) return;
  ImGui::TextWrapped("Baseline A   %s", a->identity.policy_name.c_str());
  ImGui::SetItemTooltip("%s", a->folder.c_str());
  if (core_.preparing_candidate()) {
    ImGui::SameLine();
    ImGui::TextUnformatted(core_.modified_trial() ? "Modified setup" : "Candidate B");
    const auto ids = core_.candidate_components();
    auto components = [](const auto& list) {
      std::string text;
      for (const auto& id : list) { if (!text.empty()) text += " + "; text += id; }
      return text;
    };
    ImGui::TextWrapped("A   %s\nB   %s", components(a->components).c_str(), components(ids).c_str());
    if (can_edit_scenario(core_.state())) {
      if (ImGui::Button("Restore A’s policy")) core_.reset_candidate();
      ImGui::SetItemTooltip("Restore the policy components that Baseline A actually used.");
      if (!core_.random_inputs_match()) {
        if (ImGui::Button("Restore A’s random inputs")) core_.restore_random_inputs();
        ImGui::SetItemTooltip("Restore the recorded seed and run number.");
        if (ImGui::Button("Run independently")) { core_.run_independently(); return; }
        ImGui::SetItemTooltip("Keep the current inputs and end pairing with Baseline A.");
      }
    }
  }
  if (!core_.trial_issue().empty()) ImGui::TextWrapped("%s", core_.trial_issue().c_str());
  if (!core_.preparing_candidate() || !core_.trial_issue().empty()) {
    const bool moved = core_.trial_issue().starts_with("Baseline A moved") || core_.trial_issue().starts_with("Baseline A's folder");
    const bool locate = ui::ordinary_action(moved ? "Locate baseline folder..." : "Locate source scenario...");
    if (moved) completed_run_picker(locate, true);
    else if (locate && !script_mode_) {
      if (auto path = pick_shell_path(hwnd_, core_, ShellPicker::LocateSource))
        if (core_.locate_trial_source(*path)) visit({W::Setup});
    }
    ImGui::SetItemTooltip("%s", moved ? "Verify the selected folder against the original Baseline A digest." :
        "Verify the selected file and its presets against the recorded inputs.");
  }
  if (core_.preparing_candidate() && (default_workspace(core_.state()) == W::Results || !core_.trial_issue().empty())) {
    if (ImGui::Button("Retry B against A")) {
      core_.retry_candidate();
      if (core_.trial_issue().empty()) visit({W::Setup});
    }
    ImGui::SetItemTooltip("Return to the candidate setup with Baseline A retained.");
  }
  const bool choose_b = ui::link("Use a completed run as B...");
  ImGui::SetItemTooltip("Compare a completed candidate folder with this baseline.");
  completed_run_picker(choose_b, false);
  if (location_.folder != a->folder && ImGui::Button("View A results") && core_.baseline_intact()) open_results(a->folder);
  ImGui::SetItemTooltip("Inspect the recorded baseline report.");
  if (ImGui::Button("Leave comparison setup")) core_.leave_trial();
  ImGui::SetItemTooltip("Return to the report where this trial began.");
}

void ShellUi::results_actions() {
  const auto owner = source();
  const bool current = owner.kind == SourceKind::RetainedRun;
  const bool guided = current && core_.choosing_policy();
  const auto path = folder();
  const auto* terminal = current ? core_.session().outcome() : nullptr;
  const bool save_failed = terminal && terminal->result.status == RunStatus::ABORT_IO;
  const bool saved = !save_failed && !path.empty() && results::has_report_files(replay::path_from_utf8(path));
  const bool verified = saved && comparable_result();
  const bool success = core_.state() == S::FINISHED;
  bool first = true;
  float group_gap = 0.f;
  auto place = [&](const char* label) {
    const auto& style = ImGui::GetStyle();
    const auto width = style.ItemSpacing.x + ImGui::CalcTextSize(label).x + 2 * style.FramePadding.x;
    if (!first && (ImGui::GetItemRectMax().x + width + group_gap <=
        ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x)) ImGui::SameLine(0, style.ItemSpacing.x + group_gap);
    group_gap = 0.f;
    first = false;
  };
  auto button = [&](const char* label, const char* help, bool enabled = true) {
    place(label);
    ImGui::BeginDisabled(!enabled);
    const bool clicked = (std::string_view(label) == "Open comparison" || std::string_view(label) == "Open temporary run folder") ? ui::primary_action(label) : ui::ordinary_action(label);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) || (ImGui::GetIO().NavVisible && ImGui::IsItemFocused()))
      ImGui::SetTooltip("%s", help);
    return clicked;
  };
  if (current && !saved) {
    const auto* outcome = core_.session().outcome();
    const auto destination = outcome && !outcome->diagnosis.destination.empty() ? outcome->diagnosis.destination : path;
    auto temporary = replay::path_from_utf8(destination);
    temporary += ".tmp";
    std::error_code ec;
    if (save_failed) ui::words_wrapped(save_failure_reason().retained);
    if ((!outcome || outcome->result.output_error.empty()) && !destination.empty() &&
        std::filesystem::is_directory(temporary, ec)) {
      const auto absolute = std::filesystem::absolute(temporary, ec);
      if (!ec) temporary = absolute;
      if (!save_failed) ImGui::TextUnformatted("Temporary run folder");
      first = true;
      if (button("Open temporary run folder", "Open the files retained from this attempt in Explorer.")) {
        auto* report = dynamic_cast<results::ReportWorkspace*>(&panel_adapter(0, I::RESULTS));
        const bool opened = report && report->folder_opener && report->folder_opener(replay::path_to_utf8(temporary));
        if (opened) core_.set_status("Opened temporary run folder.");
        else core_.notice("Explorer could not open the temporary run folder.");
      }
    } else if (!save_failed) ImGui::TextUnformatted("No run folder was saved.");
  }
  if (guided && success && verified) {
    if (button("Open comparison", "Compare the original baseline A with this candidate B.")) {
      UserEventArgs pair;
      pair.path = core_.baseline_folder();
      pair.path2 = path;
      raise(GuiEvent::OPEN_PAIR, pair);
      return;
    }
    if (button("View A results", "Inspect the recorded baseline report.")) { open_results(core_.baseline_folder()); return; }
  } else if (guided && !success) {
    if (button("Retry B against A", "Recheck the baseline and restore the candidate inputs.")) {
      core_.retry_candidate();
      if (core_.trial_issue().empty()) visit({W::Setup});
      return;
    }
    const bool choose_b = button("Use a completed run as B...", "Choose a completed candidate to compare with the original baseline.");
    completed_run_picker(choose_b, false);
    if (button("View A results", "Inspect the recorded baseline report.")) { open_results(core_.baseline_folder()); return; }
    if (button("Leave comparison setup", "Return to the report where the trial began.")) { core_.leave_trial(); return; }
  } else if (!core_.choosing_policy() && verified && (current || (owner.kind == SourceKind::SavedFolder &&
             core_.state() != S::REPLAY && core_.state() != S::COMPARE))) {
    if (button(core_.strings().tr("scene.change_policy"), "Keep this verified result as baseline A and prepare candidate B.")) {
      begin_trial(); return;
    }
    if (script_mode_ && ImGui::IsItemVisible()) {
      const auto center = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()).GetCenter();
      report_.change_policy_center = std::array{center.x, center.y};
    }
    if (button(core_.strings().tr("panel.results.button.compare"), "Use this result as baseline A and choose a saved B.")) { pick_pair(); return; }
  }
  if (current && !guided) {
    if (success && saved) {
      place("Repeat run    ");
      if (disclosure_button("Repeat run###repeat_run_menu")) ImGui::OpenPopup("##repeat_run");
      const ImVec2 anchor{ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y};
      ImGui::SetItemTooltip("Repeat the effective settings or prepare the next experiment.");
      if (ImGui::IsPopupOpen("##repeat_run")) ImGui::SetNextWindowPos(anchor, ImGuiCond_Appearing);
      if (ImGui::BeginPopup("##repeat_run")) {
        if (ImGui::MenuItem(core_.strings().tr("panel.results.button.rerun"))) raise(GuiEvent::RERUN_SAME);
        const auto effective = core_.identity();
        const auto next_seed = core_.can_next_seed() ? std::format("Set up seed {} in Setup", effective.master_seed + 1) : "Set up next seed in Setup";
        const auto next_run = core_.can_next_run() ? std::format("Set up run number {} in Setup", std::uint64_t(effective.run_index) + 1) : "Set up next run number in Setup";
        if (ImGui::MenuItem(next_seed.c_str(), nullptr, false, core_.can_next_seed())) raise(GuiEvent::NEXT_SEED);
        if (!core_.can_next_seed() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
          ImGui::SetTooltip("The seed is missing or has reached its maximum.");
        if (ImGui::MenuItem(next_run.c_str(), nullptr, false, core_.can_next_run())) raise(GuiEvent::NEXT_RUN);
        if (!core_.can_next_run() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
          ImGui::SetTooltip("The run number has reached its maximum.");
        ImGui::EndPopup();
      }
    }
  }
  const bool retained = current && core_.view().head;
  if (saved) {
    if (current) first = true;
    else group_gap = ImGui::GetStyle().ItemSpacing.x * 2;
    place("Run files");
    if (ui::link("Run files")) {
      focus_screen(I::MANIFEST);
      if (auto* files = dynamic_cast<results::FilesWorkspace*>(&panel_adapter(0, I::MANIFEST)))
        files->page = results::FilePage::Contents;
      return;
    }
    ui::hover_reason("Inspect the files belonging to this run.");
    const auto& gate = folder_facts(path, true).replay;
    if (owner.kind != SourceKind::Recording &&
        button("Replay this run", gate.enabled ? "Open this recording for playback." : gate.reason.c_str(), gate.enabled)) {
      UserEventArgs args;
      args.path = path;
      raise(current ? GuiEvent::REPLAY_THIS : GuiEvent::OPEN_RUN, args);
      return;
    }
    if (owner.kind != SourceKind::Recording && !gate.enabled) {
      ui::same_line_if_fits(gate.reason.c_str());
      ImGui::TextDisabled("%s", gate.reason.c_str());
    }
  }

  if (retained && button("Inspect final view", "Restore the last observation view and its selection.")) {
    browse(W::Run); return;
  }
  if (retained) {
    const auto& view = core_.view();
    const auto fade = view.gui ? view.gui->track_ended_fade_us : GuiParams{}.track_ended_fade_us;
    const auto last = last_update(view);
    const auto at = last ? last_update_text(*last, core_.strings()) :
        time_readout(view.t_disp_us) + (view.head->boundary == Boundary::END ? " (end of run)" : "");
    const auto caption = std::format("Final view at {} · {} live, {} ended · Ended tracks stay listed for {}",
        at, grouped_integer(view.tracks.size()), grouped_integer(view.ended.size()), duration_readout(fade));
    auto* report = saved ? dynamic_cast<results::ResultsPanel*>(&panel_adapter(0, I::RESULTS)) : nullptr;
    const bool has_tracks = report && report->model().tracks();
    ui::same_line_if_fits((caption + (has_tracks ? " · Recorded tracks" : "")).c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextWrapped("%s", caption.c_str());
    if (has_tracks) {
      ui::same_line_if_fits("· Recorded tracks");
      ImGui::TextUnformatted("·");
      ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
      if (ui::link("Recorded tracks###final_recorded_tracks")) {
        remember_location();
        report->show_tab(results::ResultsTab::TRACKS);
      }
      ui::hover_reason("Show the tracks recorded over the whole run.");
    }
  }
}

bool ShellUi::open_directory(std::string_view directory) {
  const auto path = replay::path_from_utf8(directory);
  std::error_code ec;
  if (!std::filesystem::is_directory(path, ec)) return false;
  if (script_mode_) {
    record_text("Explorer folder   " + std::string(directory));
    if (!script_explorer) return true;
  }
  return reinterpret_cast<std::intptr_t>(ShellExecuteW(hwnd_, L"explore", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

void ShellUi::results_workspace() {
  const auto opener = [this](std::string_view path) { return open_directory(path); };
  const auto owner = source();
  const auto path = folder();
  const bool current = owner.kind == SourceKind::RetainedRun;
  if (path.empty() && !current) {
    if (begin_pane(0, "Saved results")) {
      ui::subheading("Saved results");
      if (ImGui::Button(core_.strings().tr("menu.file.open_results"))) pick_results();
      ImGui::SetItemTooltip("Read the reports in a saved run folder.");
      const auto& recent = core_.session_file().recent_results;
      std::string selected;
      if (!recent.empty()) ImGui::SeparatorText("Recent results");
      for (const auto& previous : recent) {
        ImGui::PushID(previous.c_str());
        if (ui::link(folder_facts(previous).label.c_str())) selected = previous;
        widget_tip(previous.c_str());
        ui::saved_timestamp(saved_time(previous));
        ImGui::PopID();
      }
      if (!selected.empty()) open_results(std::move(selected));
    }
    end_pane();
    return;
  }
  const char* role = owner.side == Evidence::Baseline ? "Baseline A" : owner.side == Evidence::Candidate ? "Candidate B" :
                     current ? "Current run" : "Saved run";
  auto* report = dynamic_cast<results::ReportWorkspace*>(&panel_adapter(0, I::RESULTS));
  const auto* terminal = current ? core_.session().outcome() : nullptr;
  const bool save_failed = terminal && terminal->result.status == RunStatus::ABORT_IO;
  const bool saved = !save_failed && !path.empty() && results::has_report_files(replay::path_from_utf8(path));
  if (report) {
    report->folder_opener = opener;
    report->open_exports = [this] {
      focus_screen(I::MANIFEST);
      if (auto* files = dynamic_cast<results::FilesWorkspace*>(&panel_adapter(0, I::MANIFEST)))
        files->page = results::FilePage::Exports;
    };
    report->open_start_checks = [this] {
      focus_screen(I::MANIFEST);
      if (auto* files = dynamic_cast<results::FilesWorkspace*>(&panel_adapter(0, I::MANIFEST)))
        files->open_start_checks();
    };
    report->source_label = role;
    report->has_saved_folder = saved;
    if (saved) {
      const auto vm = panel_view();
      PanelContext ctx{vm, core_.strings(), core_, I::RESULTS, scale_, false, core_.session_file().theme, true};
      ctx.navigation = this;
      ctx.read_only_report = !current;
      report->prepare_source(ctx);
    }
  }
  if (location_.files) {
    auto* files = dynamic_cast<results::FilesWorkspace*>(&panel_adapter(0, I::MANIFEST));
    if (!files) return;
    files->folder_opener = opener;
    files->in_files = true;
    files->last_export_recovery = report ? report->last_export_recovery : std::string{};
    files->earlier_export_unchanged = report && report->earlier_export_unchanged;
    if (begin_pane(0, "Run files")) {
      ui::subheading("Run files");
      if (report) { auto identity = report->identity_text(); record_text(identity);
        if (current) ui::identity_line(identity); else ui::saved_identity(identity, folder_facts(path).saved, path); }
      else ImGui::TextWrapped("%s · %s", role, path.c_str());
      auto tab = [&](const char* label, results::FilePage page, const char* help) {
        const bool card = page == results::FilePage::Card;
        const bool selected = card ? location_.page == I::MODEL_CARD : location_.page != I::MODEL_CARD && files->page == page;
        if (ui::tab(label, selected, page == results::FilePage::Contents) && !selected) {
          const auto next = card ? I::MODEL_CARD : I::MANIFEST;
          if (location_.page == next) remember_location();
          else focus_screen(next);
          files->page = page;
        }
        ImGui::SetItemTooltip("%s", help);
      };
      tab("Folder contents", results::FilePage::Contents, "Inspect the files stored in this run folder.");
      tab("Run record", results::FilePage::Record, "Read the inputs, checks and provenance for this run.");
      tab("Model card", results::FilePage::Card, "Read the model choices and limitations recorded for this run.");
      tab("Exports", results::FilePage::Exports, "Inspect exported series attributed to this run.");
    }
    end_pane();
    panel(0, location_.page == I::MODEL_CARD ? I::MODEL_CARD : I::MANIFEST, "Run files");
    return;
  }
  if (begin_pane(0, "Results")) {
    if (!saved && current) {
      const auto* end = core_.session().outcome();
      const char* state = !end ? "Run outcome unavailable" : end->result.status == RunStatus::ABORT_USER ?
          "Stopped by user" : end->result.status == RunStatus::OK ? "Completed" : end->result.status == RunStatus::ABORT_IO ? "Not saved" : "Failed";
      const auto id = core_.identity();
      const auto& vm = core_.view();
      const auto* attempted = end && !end->diagnosis.scenario.empty() ? &end->diagnosis : nullptr;
      const auto seed = attempted ? attempted->seed : vm.rs ? vm.rs->master_seed : id.master_seed;
      const auto number = attempted ? attempted->run_index : vm.rs ? vm.rs->run_index : id.run_index;
      const auto& scenario = attempted ? attempted->scenario : vm.rs ? vm.rs->scenario_id : id.scenario_id;
      const auto policy = attempted ? attempted->policy : vm.rs ? display::policy_identity(*vm.rs) : id.policy_name;
      ui::identity_line(std::string(role) + " · " + run_identity(scenario, policy, seed < 0 ? "" : std::to_string(seed), std::to_string(number),
          vm.rs ? std::optional(vm.rs->t_end_us) : std::nullopt, vm.rs ? vm.rs->log_level : "", state));
      const auto* stop = end && end->diagnosis.stop ? &*end->diagnosis.stop : vm.head && vm.head->stop ? &*vm.head->stop : nullptr;
      const Time last = stop ? stop->t_us : vm.head ? vm.head->t_us : -1;
      const bool io_failure = end && end->result.status == RunStatus::ABORT_IO;
      std::string headline = state;
      if (!io_failure && last >= 0) headline += " at " + time_readout(last);
      if (io_failure) {
        const auto& cause = save_failure_reason().message;
        constexpr std::string_view prefix = "Not saved:";
        if (cause.starts_with(prefix)) {
          ImGui::TextColored(ui::text_color(ui::Tone::Error), "%s", prefix.data());
          ImGui::SameLine(0, 0);
          ImGui::TextWrapped("%s", cause.c_str() + prefix.size());
        } else ui::warning_text(cause.c_str());
      } else ui::subheading(headline.c_str());
      if (!io_failure && end && end->result.reject == RejectRule::OUTPUT_EXISTS)
        ImGui::TextWrapped("The destination already contains a run.");
      else if (!io_failure && end && end->result.status != RunStatus::ABORT_USER) {
        const auto why = stop_reason(to_token(end->result.status), stop ? stop->message : "", stop ? stop->rule : "");
        if (!why.empty()) ImGui::TextWrapped("%s", why.c_str());
      }
    } else if (report) {
      { auto identity = report->identity_text(); record_text(identity);
        if (current) ui::identity_line(identity); else ui::saved_identity(identity, folder_facts(path).saved, path); }
      if (current && core_.choosing_policy() && !path.empty()) {
        ImGui::TextUnformatted("Run folder");
        ui::path_text(path);
      }
    }
    results_actions();
    if (!saved && current && core_.session().outcome() && core_.session().outcome()->result.status == RunStatus::ABORT_IO)
      ImGui::TextWrapped("%s", core_.strings().tr("recovery.no_report"));
    if (!saved && current) ui::status_slot(core_.status_message().text);
    if (!saved && current && workspace() == W::Results) {
      const auto* end = core_.session().outcome();
      const auto* stop = end && end->diagnosis.stop ? &*end->diagnosis.stop :
                         core_.view().head && core_.view().head->stop ? &*core_.view().head->stop : nullptr;
      const auto destination = end && !end->diagnosis.destination.empty() ? end->diagnosis.destination : path;
      if (end) {
        const char* details = end->result.status == RunStatus::ABORT_IO ? "Exact values" : "Stop details";
        ui::same_line_if_fits(details);
        if (ui::disclosure(details)) {
          ImGui::Text("Recorded status   %s", std::string(to_token(end->result.status)).c_str());
          if (!destination.empty()) {
            ImGui::TextUnformatted("Attempted run folder"); ui::path_text(destination);
            auto temporary = replay::path_from_utf8(destination);
            temporary += ".tmp";
            std::error_code ec;
            if (end->result.output_error.empty() && std::filesystem::is_directory(temporary, ec)) {
              ImGui::TextUnformatted("Temporary run folder"); ui::path_text(replay::path_to_utf8(temporary));
            }
          }
          else if (!core_.view().out_root.empty()) { ImGui::TextUnformatted("Output destination"); ui::path_text(std::string(core_.view().out_root)); }
          const auto& operation = end->diagnosis.operation;
          // A stop message begins with its rule, unless the output folder could not be created.
          const auto told = [stop](const std::string& s) { return stop && stop->message.starts_with(s); };
          if (!operation.empty() && !told(operation)) ImGui::TextWrapped("Operation   %s", operation.c_str());
          if (stop) {
            if (stop->rule != operation && !told(stop->rule)) ImGui::TextWrapped("Rule   %s", stop->rule.c_str());
            ImGui::TextWrapped("Recorded message   %s", stop->message.c_str());
            if (stop->code) ImGui::TextWrapped("Code   %s", stop->code->c_str());
          }
        }
      }
    }
    if (report && saved && workspace() == W::Results && !location_.files) {
      const float left = ImGui::GetCursorScreenPos().x;
      const float right = left + ImGui::GetContentRegionAvail().x;
      report->draw_tabs(core_.strings(), core_.display().truth_shown, this);
      ui::align_viewpoint(scale_);
      bool analyst = core_.display().truth_shown;
      const char* reason = report->viewpoint_reason();
      viewpoint_visible_ = !reason;
      if (ui::viewpoint(analyst, reason, core_.strings().tr("viewpoint.results_tip"))) set_viewpoint(source(), analyst);
      ui::tab_underline(left, right, ImGui::GetItemRectMax().y);
    }
  }
  end_pane();
  if (workspace() != W::Results || location_.files) return;
  if (report) { report->retained_evidence = {}; report->timeline_height = 0; }
  if (report && current && core_.view().head && begin_pane(0, "Results")) {
    // Slot zero has the same Gantt renderer and source-specific investigation binding as Run.
    run_view_menu(0);
    auto* observed = dynamic_cast<RunObservation*>(&panel_adapter(0, I::GANTT));
    if (observed && observed->investigation) {
      if (report->fitted_terminal != owner.serial) {
        auto& investigation = *observed->investigation;
        const auto& view = core_.view();
        const auto* end = core_.session().outcome();
        const auto finish = end && end->diagnosis.stop ? end->diagnosis.stop->t_us :
            core_.state() == S::FINISHED && view.rs ? view.rs->t_end_us : view.head->t_us;
        investigation.zoom_interval = std::pair<Time, Time>{0, std::max<Time>(finish, 1)};
        investigation.zoom_slot = observed->run_slot;
        report->fitted_terminal = owner.serial;
      }
      const auto& selected = *observed->investigation;
      if (selected.selected || selected.pinned || selected.history_selection)
        report->retained_evidence = [this, observed](bool) {
        const auto& state = *observed->investigation;
        ui::subheading("Selected on Beam timeline");
        if (state.selected || state.pinned || state.history_selection) {
          run_view_menu(3);
          if (state.history_selection) {
            auto history_view = panel_view();
            history_view.selection = &*state.history_selection;
            PanelContext ctx{history_view, core_.strings(), core_, I::TARGET_DETAIL, scale_, false, core_.session_file().theme, true};
            ctx.navigation = this;
            panel_adapter(3, I::TARGET_DETAIL).draw(ctx);
          }
        }
      };
    }
    end_pane();
  } else if (report && current && core_.view().head) end_pane();
  if (report) report->timeline_height = current && core_.view().head ?
      ui::timeline_height(scale_, false) : 0.f;
  panel(0, I::RESULTS, "Results");
  if (report && report->timeline_height > 0 && begin_pane(0, "Results")) {
    ImGui::SeparatorText("Beam timeline");
    const auto vm = panel_view();
    PanelContext ctx{vm, core_.strings(), core_, I::GANTT, scale_, false, core_.session_file().theme, true};
    ctx.navigation = this;
    ctx.final_timeline = true;
    std::string instance;
    auto& timeline = panel_adapter(0, I::GANTT, &instance);
    frame_panels_.push_back(&timeline);
    if (ImGui::BeginChild("##retained_timeline")) {
      const auto index = static_cast<std::size_t>(I::GANTT);
      report_.windows[index] = ImGui::GetCurrentWindow()->Name;
      report_.visible[index] = report_.submitted[index] = true;
      if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) {
        focused_ = I::GANTT;
        focused_instance_ = instance;
      } else {
        // The Gantt renderer also supports a standalone root window. Here its shortcuts
        // must remain local to this child even when focus is elsewhere in the report.
        for (auto key : {ImGuiKey_LeftBracket, ImGuiKey_RightBracket})
          ImGui::SetKeyOwner(key, ImGui::GetID("##inactive_timeline"), ImGuiInputFlags_LockThisFrame);
      }
      timeline.draw(ctx);
    }
    ImGui::EndChild();
    end_pane();
  } else if (report && report->timeline_height > 0) end_pane();
}
}  // namespace sim::gui
