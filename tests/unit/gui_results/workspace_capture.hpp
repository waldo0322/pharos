// SPDX-License-Identifier: MIT
// Draw the production workspace, including docking, file navigation and bookmarked reports.
#pragma once

#include <fstream>
#include <sstream>

#include "gui/display/draw/theme_style.hpp"
#include "gui/display/symbol_style.hpp"

#include "unit/gui_results/headless_ui.hpp"
#include "unit/gui_results/archived_terminal.hpp"
#include "unit/gui_results/archived_trial.hpp"
#include "gui/wall_clock.hpp"
#include "gui/app/window.hpp"
#include "gui/app/widgets.hpp"
#include "gui/model/demo_services.hpp"
#include "gui/panels/compare/compare_service.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/png_writer.hpp"
#include "gui/app/d3d_host.hpp"
#include "imgui_impl_dx11.h"
#include "imgui_internal.h"
#include "gui/replay/run_files.hpp"

namespace grt {

// Inject the two output failures at the same launcher boundary as the production worker.
class CaptureFailure final : public sim::gui::IRunLauncher {
 public:
  std::filesystem::path destination;
  std::string complete_source;
  bool staging = false;
  sim::gui::EngineSession::RunFn make_run(const sim::gui::StartRequest& request) override {
    return [this, request](sim::gui::EngineChannels& channels) {
      sim::gui::RunOutcome outcome;
      if (!complete_source.empty()) {
        outcome = ArchivedTerminal(complete_source, true).make_run(request)(channels);
        outcome.run_folder = sim::gui::replay::path_to_utf8(destination);
      } else if (staging) {
        sim::gui::FakeRunConfig sample;
        sample.master_seed = request.master_seed;
        sample.run_index = request.run_index;
        sample.gui = request.gui;
        sample.observer.speed_pm = 0;
        sample.t_end_us = 2'000'000;
        outcome = sim::gui::run_fake(channels, sample);
        outcome.run_folder = sim::gui::replay::path_to_utf8(destination);
      }
      outcome.result.status = sim::gui::RunStatus::ABORT_IO;
      return outcome;
    };
  }
};

inline int capture_workspace(sim::gui::MainWindow& window, sim::gui::D3dHost& host,
                             const std::filesystem::path& output, const std::string& folder,
                             float width, float height, const std::string& single_headline = {}, bool terminal = false,
                             sim::gui::Theme theme = sim::gui::Theme::DARK, double font_scale = 1.0) {
  using namespace sim::gui;
  Session session;
  session.theme = theme;
  session.font_scale = font_scale;
  session.out_root = replay::path_to_utf8(output);
  if (!terminal && single_headline.empty())
    session.out_root = replay::path_to_utf8(replay::path_from_utf8(folder).parent_path() /
                                          ("exports-" + std::to_string(GetCurrentProcessId())));
  SteadyWallClock clock;
  DemoServices services(session.validate_debounce_us, session.out_root);
  Strings strings;
  compare::CompareService recordings(strings);
  CaptureFailure failure;
  const bool retained_report = terminal && single_headline == "retained";
  const bool completed = terminal && (single_headline == "completed" || retained_report);
  const bool guided_ok = terminal && single_headline == "guided-ok";
  const bool guided = guided_ok || (terminal && single_headline == "guided-fail");
  const auto candidate = replay::path_to_utf8(replay::path_from_utf8(folder).parent_path() / "L1-DM");
  std::optional<ArchivedInputs> trial_inputs;
  std::vector<std::string> candidate_components;
  if (guided) {
    auto a = recordings.read_baseline(folder);
    auto b = recordings.read_baseline(candidate);
    if (!a || !b) return 4;
    candidate_components = b->components;
    trial_inputs.emplace(*a, *b, session.out_root);
  }
  ArchivedTerminal archive(guided_ok ? candidate : folder, guided_ok);
  const bool complete_staging = terminal && single_headline == "failed-save-complete";
  const bool blocked_manifest = terminal && single_headline == "failed-save";
  failure.staging = terminal && (single_headline == "staging" || single_headline == "failed-save" || complete_staging);
  failure.destination = output / "attempt";
  if (complete_staging) {
    failure.complete_source = folder;
    const auto temporary = output / "attempt.tmp";
    std::filesystem::create_directories(temporary);
    for (const auto& file : std::filesystem::directory_iterator(replay::path_from_utf8(folder))) {
      if (!file.is_regular_file()) continue;
      const auto name = file.path().filename();
      std::filesystem::copy_file(file.path(), temporary / (name == "DONE" ? "DONE.part" : name),
                                 std::filesystem::copy_options::overwrite_existing);
    }
  }
  if (terminal) {
    services.demo_editor().set_debounce(0);
    session.start_paused = failure.staging && !complete_staging;
    if (failure.staging) {
      const auto temp = output / "attempt.tmp";
      std::filesystem::create_directories(temp / (blocked_manifest ? "manifest.json" : "DONE"));
      if (blocked_manifest) std::ofstream(temp / "events.csv") << "time,event\n";
    }
  }
  ShellCore core(clock, guided ? static_cast<IEditorService&>(*trial_inputs) : services.editor(),
                 completed || guided_ok ? static_cast<IRunLauncher&>(archive) :
                 terminal ? static_cast<IRunLauncher&>(failure) : services.launcher(),
                 recordings, session);
  ShellUi shell(core, window.hwnd(), true, false);
  auto& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
  struct Scene { const char* file; const char* action; const char* expected; };
  std::vector<Scene> scenes = {
      {"00_results_landing", "@landing", "Recent results"},
      {"01_saved_summary", "", "Tracking failed for"},
      {"01_warning_counts", "!Show in Metrics", "Show 5 more matching metrics (switch to Analyst view)"},
      {"01_return_to_summary", "@back", "Warnings during the run"},
      {"01_open_start_checks", "!Show checks at start", "Targets closer than the minimum separation (34)"},
      {"01_return_from_checks", "@back", "Warnings at start"},
      {"01_identity", "!Run identity and limitations", "Result hash"},
      {"01_identity_copy", "!Copy result hash", "Copied"},
      {"02_failed_population", "!Open in Target outcomes", "Show all targets"},
      {"02_outcomes_open", "!##outcome", "All targets"},
      {"02_outcomes_closed", "@escape", "Show all targets"},
      {"02_causes_open", "!##failure_cause", "Never confirmed"},
      {"02_causes_closed", "@escape", "Show all targets"},
      {"03_selected_failure", "@row", "Target ac-8 (65544)"},
      {"03_evaluation", "!Evaluation record", "Matches the evaluator's decision in eval_events.csv at 2.301 s."},
      {"03_events", "!Recorded events near this time", "No recorded event links this target"},
      {"03_outcome_fields", "!Exact values", "target_id"},
      {"04_recorded_tracks", "Recorded tracks", "Track ID"},
      {"05_lower_track", "@lower-track", "ended at"},
      {"05_selected_track", "@track", "Last state"},
      {"06_metrics", "Metrics", "Find metric or group"},
      {"06_selected_metric", "@metric", "Group"},
      {"06_sort", "@sort", "Find metric or group"},
      {"06_lateness", "@quantiles", "P99"},
      {"06_analyst_reason", "@disabled", "Needs Analyst view"},
      {"07_lifetimes", "Target lifetimes", "Time (s)"},
      {"07_selected_target", "@band-key", "Selected target ac-29 (65565)"},
      {"07_hover", "@band-hover", "Outcome decided at"},
      {"07_export_preview", "@export", "(filter: Failures)"},
      {"07_export_written", "@write", "Exported 4 files"},
      {"07_written_files", "Run files", "Folder contents"},
      {"07_written_exports", "Exports", "Complete"},
      {"07_open_export_location", "%Show export folder in Explorer", "Opened export location in Explorer."},
      {"07_back_files", "@back", "Folder contents"},
      {"07_back_lifetimes", "@back", "Exported 4 files"},
      {"07_existing_preview", "@existing", "Replace existing files"},
      {"07_keep_files", "@cancel", "Export canceled"},
      {"07_replace_preview", "@existing", "Replace existing files"},
      {"07_failed_replace", "@locked-write", "then export again with Export displayed series..."},
      {"07_export_error_details", "!Details", "Last export attempt"},
      {"07_return_to_failure", "@back", "Export displayed series"},
      {"07_all_lifetimes", "!Show all targets", "All targets"},
      {"08_files", "Run files", "Copy folder path"},
      {"08_folder_copy", "%Copy folder path", "Run folder path copied."},
      {"08_folder_open", "%Show run folder in Explorer", "Opened run folder in Explorer."},
      {"08_targets", "@targets", "Columns"},
      {"08_file_copy", "%Copy file path", "File path copied."},
      {"08_columns", "@file-action", "Meaning"},
      {"08_readme_selected", "@readme-file", "Read folder guide"},
      {"08_readme", "Read folder guide", "Back to folder contents"},
      {"08_readme_return", "Back to folder contents", "Read folder guide"},
      {"08_inputs_selected", "@config-file", "Open recorded inputs"},
      {"08_inputs", "Open recorded inputs", "Recorded inputs"},
      {"08_group", "@input-group", "Group Targets and flights"},
      {"08_search", "@record-search", "matching setting"},
      {"08_search_hit", "@hit", "Copy exact value"},
      {"08_copy_value", "%###copy_value", "Recorded value copied."},
      {"08_copy_path", "%###copy_path", "Setting path copied."},
      {"08_all_fields", "%All recorded information", "All recorded information"},
      {"08_inputs_return", "Folder contents", "Open recorded inputs"},
      {"08_manifest", "@manifest", "Open run record"},
      {"09_record", "@file-action", "Recorded inputs"},
      {"09_start_checks", "Input checks at start (34)", "Targets closer than the minimum separation (34)"},
      {"09_start_expanded", "@group", "comes closer than the minimum separation"},
      {"09_warning", "@warning", "ac-7 (65543)"},
      {"10_model_card", "Model card", "Model limitations"},
      {"10_model_detail", "@model", "Copy exact value"},
      {"10_model_exact", "@model-exact", "Approximation bound"},
      {"10_model_field", "@model-field", "Copy exact value"},
      {"10_model_copy", "^Copy exact value", "copied"},
      {"10_infrastructure", "@last-model", "Infrastructure"},
      {"11_exports", "Exports", "Your earlier files are unchanged."},
      {"11_retry_source", "%Target lifetimes > Export displayed series...", "Time (s)"}};
  if (replay::path_from_utf8(folder).filename() == "capture-run" &&
      !std::filesystem::exists(replay::path_from_utf8(folder) / "model_card.tex"))
    scenes.insert(scenes.end() - 2, {"10_model_card_created", "@tex", "Created model_card.tex"});
  if (!single_headline.empty()) scenes = {{"report", "", single_headline.c_str()}};
  if (single_headline == "Stopped by user")
    scenes.push_back({"stop_details", "Stop details", "STOP_USER: step=-1"});
  if (single_headline == "damaged") {
    scenes = {{"damaged_report", "", "Unverified run record"}, {"damaged_files", "@damaged-files", "Copy folder path"}};
  }
  if (single_headline == "Unverified run record") {
    scenes.push_back({"damaged_files", "@damaged-files", "Copy folder path"});
    scenes.push_back({"unknown_file", "@unknown", "Unrecognized file."});
    scenes.push_back({"unreadable_file", "@unreadable", "Unreadable CSV header"});
    scenes.push_back({"recovered_inputs", "Run record", "Read from config.resolved.toml"});
  }
  if (single_headline == "recording") {
    scenes = {{"single_summary", "", "No scored tracking failure among 1 evaluated target."},
              {"single_outcomes", "Target outcomes", "Outcome decided at (s)"},
              {"single_outcome", "@single-target", "Inspect this time"},
              {"outcome_analyst", "@analyst", "Target history"},
              {"outcome_evaluation", "!Evaluation record", "Evaluation record"},
              {"single_tracks", "Recorded tracks", "Track ID"},
              {"single_track", "@single-track", "Track history"},
              {"single_files", "Run files", "Copy folder path"},
              {"empty_exports", "Exports", "Open target lifetimes"},
              {"from_exports", "%Open target lifetimes", "Time (s)"},
              {"track_selected_again", "Recorded tracks", "Track history"},
              {"track_history", "!Track history", "Back to results"},
              {"replay_files", "@replay-files", "Folder contents"},
              {"replay_inputs", "@replay-inputs", "Recorded inputs"}};
  }
  if (single_headline == "side" || single_headline == "candidate-side") {
    scenes = {{"side_results", "@side", "Back to comparison"},
              {"side_files", "Run files", "Back to results"},
              {"side_inputs", "Run record", "Recorded inputs"},
              {"side_recorded_setup", "@side-inputs", "Recorded inputs"}};
  }
  if (single_headline == "file-details") {
    scenes = {{"summary", "", "Run summary"}, {"files", "Run files", "Folder contents"},
              {"inputs_file", "@config-file", "Open recorded inputs"}, {"08_inputs", "Open recorded inputs", "Find setting or value"},
              {"08_group", "@input-group", "Group Targets and flights"}, {"10_model_card", "Model card", "Model limitations"},
              {"10_model_detail", "@model", "Copy exact value"}, {"10_model_exact", "@model-exact", "Approximation bound"},
              {"10_model_field", "@model-field", "Copy exact value"}, {"10_model_copy", "^Copy exact value", "copied"}};
  }
  if (single_headline == "inventory") {
    scenes = {{"summary", "", "Run summary"}, {"metrics", "@metrics-page", "Find metric or group"},
              {"inventory", "Run files", "A guide to the files and columns in this folder."}};
  }
  if (single_headline == "column-help") {
    scenes = {{"summary", "", "Run summary"}, {"checks", "!Show checks at start", "Too close at (s)"},
              {"time_help", "@time-help", "The check runs before the run starts."}, {"summary_again", "@back", "Run summary"},
              {"tracks", "Recorded tracks", "Last state"}, {"state_help", "@state-help", "Acquiring includes tracks still being confirmed."}};
  }
  if (single_headline == "run-review") {
    scenes = {{"summary", "", "evaluated target"}, {"outcomes", "Target outcomes", "Outcome"},
              {"tracks", "Recorded tracks", "Track ID"}, {"metrics", "Metrics", "Find metric or group"},
              {"lifetimes", "Target lifetimes", "Coverage interval"}, {"files", "Run files", "Folder contents"},
              {"selected-file", "@targets", "Columns"}, {"columns", "@file-action", "target_id"},
              {"recorded-input-file", "@config-file", "Open recorded inputs"},
              {"inputs", "Open recorded inputs", "Recorded inputs"}};
  }
  if (single_headline == "warning-views") {
    scenes = {{"radar_warnings", "", "71 more in Analyst view"},
              {"analyst_warnings", "!hidden-warnings", "93 ("},
              {"start_checks", "!Show checks at start", "Targets closer than the minimum separation"}};
  }
  if (single_headline == "analyst-outcome") {
    scenes = {{"summary", "", "Tracking failed for"}, {"analyst", "@analyst", "Run summary"},
              {"outcomes", "!Open in Target outcomes", "Show all targets"},
              {"selected", "@row", "Target ac-8 (65544)"},
              {"evaluation", "!Evaluation record", "Matches the evaluator's decision in eval_events.csv"}};
  }
  if (single_headline == "acquiring") {
    scenes = {{"summary", "", "Tracking failed for"},
              {"recorded-tracks", "Recorded tracks", "Acquiring"}};
  }
  if (single_headline == "report-details") {
    scenes = {{"summary", "", "Tracking failed for"}, {"tracks", "Recorded tracks", "Track ID"},
              {"lower-track", "@lower-track", "ended at"}, {"analyst", "@analyst", "Recorded tracks"},
              {"metrics", "Metrics", "Find metric or group"}, {"rmse", "@rmse", "threshold 1:"},
              {"lifetimes", "Target lifetimes", "End of run"}};
  }
  if (single_headline == "population") {
    scenes = {{"summary", "", "Open in Target outcomes"},
              {"failures", "!Open in Target outcomes", "Show all targets"},
              {"all_outcomes", "!Show all targets", "All targets"}};
  }
  if (single_headline == "indexed") {
    scenes = {{"summary", "", "Run summary"}, {"analyst", "@analyst", "Run summary"},
              {"metrics", "Metrics", "Find metric or group"},
              {"indexed_statistics", "@indexed", "Never confirmed at"}};
  }
  if (terminal) {
    if (single_headline != "absent" && !failure.staging && !completed && !guided) return 2;
    UserEventArgs scenario;
    scenario.path = replay::path_to_utf8(output / "capture.toml");
    if (guided) {
      core.change_policy_for_comparison(folder);
      if (!core.preparing_candidate())
        core.locate_trial_source(replay::path_to_utf8(std::filesystem::absolute("scenarios/scn_load_base.toml")));
    } else core.raise(GuiEvent::OPEN_SCENARIO, scenario);
    const auto limit = clock.now_us() + 30'000'000;
    const auto expected_state = completed || guided_ok ? GuiState::FINISHED : GuiState::ABORTED;
    while (core.state() != expected_state && clock.now_us() < limit) {
      io.DisplaySize = {width, height};
      io.DeltaTime = 1.f / 60;
      ImGui_ImplDX11_NewFrame();
      ImGui::NewFrame();
      core.begin_frame(clock.now_us());
      shell.draw(96);
      if (core.state() == GuiState::COMPARE && guided) core.raise(GuiEvent::CLOSE, {});
      if (core.state() == GuiState::READY && !core.validating()) {
        if (guided && !core.policy_changed()) {
          UserEventArgs edit;
          edit.field = UserEventArgs::RunField::POLICY;
          edit.policy_plugins = candidate_components;
          core.raise(GuiEvent::EDIT_VALUE, edit);
        } else core.raise(GuiEvent::START, {});
      }
      if (core.state() == GuiState::PAUSED) {
        if (shell.screen_open(ScreenId::C_SCOPE)) core.raise(GuiEvent::RESUME, {});
        else shell.show_run_view(1, ScreenId::C_SCOPE);
      }
      core.end_frame();
      ImGui::Render();
      window.pump();
    }
    if (core.state() != expected_state) {
      std::fprintf(stderr, "Terminal fixture timed out in %s: %s\n", std::string(to_token(core.state())).c_str(),
                   core.trial_issue().c_str());
      return 4;
    }
    shell.browse(Workspace::Results);
    scenes = {{"report", "", failure.staging ? "Open temporary run folder" : "No run folder was saved"},
              {"stop_details", "@terminal-stop", "Recorded status"}};
    if (blocked_manifest || complete_staging) {
      scenes.push_back({"rail", "@failed-rail", "Open temporary run folder"});
      scenes.push_back({"information", "@failed-info", "Copy temporary"});
    }
    if (failure.staging && single_headline == "staging") {
      scenes.push_back({"interval", "@interval", "Interval "});
      scenes.push_back({"job", "@next-job", "Job details"});
      scenes.push_back({"following_job", "@next-job", "Job details"});
      scenes.push_back({"previous_job", "@previous-job", "Job details"});
      scenes.push_back({"final_scope", "Inspect final view", "Back to results"});
      scenes.push_back({"returned_report", "Back to results", "Open temporary run folder"});
    }
    if (completed) scenes = {{"current_summary", "", "No scored tracking failure among 1 evaluated target."},
                             {"repeat_menu", "@repeat-menu", "Set up seed"},
                             {"repeat_verification", "@repeat", "Matching results"}};
    if (retained_report) scenes = {{"summary", "", "Run summary"}, {"interval", "@interval", "Interval "},
                                  {"job", "@next-job", "Selected on Beam timeline"},
                                  {"earlier_interval", "@interval", "Interval "},
                                  {"actions", "@record-menu", "Back to end of run"},
                                  {"recorded_tracks", "Recorded tracks###final_recorded_tracks", "Last state"}};
    if (guided) scenes = {{"guided_report", "", guided_ok ? "Open comparison" : "Retry B against A"}};
  }
  // Domain actions use their folder-bound widget IDs. Mouse and keyboard events exercise
  // the shell tabs, the file inventory, cell selection, disabled reasons and modal decisions.
  auto panel_id = [&](ScreenId screen) {
    const auto& owner = shell.source();
    const auto token = std::string(screen_info(screen).token);
    const auto key = "Results/0/" + token + "/" + std::to_string(static_cast<int>(owner.kind)) + "/" +
        std::to_string(owner.serial) + "/" + std::to_string(static_cast<int>(owner.side)) + "/" + owner.folder;
    return ImHashStr(key.c_str());
  };
  auto activate = [&](std::string_view name, ScreenId screen) {
    ImGui::ActivateItemByID(ImHashStr(name.data(), name.size(), panel_id(screen)));
  };
  int failures = 0;
  std::optional<std::string> first_job;
  for (const auto& scene : scenes) {
    std::string text;
    std::optional<std::string> copied;
    std::optional<ImVec2> tab_center;
    const std::string_view action = scene.action;
    const bool column_help = action == "@time-help" || action == "@state-help";
    const bool panel_action = action.starts_with("!") || action.starts_with("%") || action.starts_with("^");
    const bool traverse = action == "@next-job" || action == "@previous-job";
    const bool timeline_pick = action == "@interval" || traverse;
    HANDLE locked = INVALID_HANDLE_VALUE;
    if (action == "@locked-write") {
      const auto exports = replay::path_from_utf8(session.out_root) / "gui_export";
      std::error_code error;
      for (std::filesystem::recursive_directory_iterator it(exports, error), end; !error && it != end; it.increment(error)) {
        if (it->path().filename().wstring().ends_with(L"_RESULTS_TRACKED_TARGETS.json")) {
          locked = CreateFileW(it->path().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
          break;
        }
      }
      if (locked == INVALID_HANDLE_VALUE) ++failures;
    }
    bool repeat_started = false;
    const auto repeat_limit = clock.now_us() + 30'000'000;
    for (int frame = 0; frame < 9; ++frame) {
      io.DisplaySize = {width, height};
      io.DeltaTime = action == "@disabled" || column_help ? .1f : 1.f / 60;
      const bool row = action == "@row" || action == "@track" || action == "@metric" ||
                       action == "@single-target" || action == "@single-track";
      // Exercise the same visible controls with Win32 client coordinates at 96 dpi.
      // Table children are positioned by the workspace and have independent scroll origins.
      ImVec2 point{width - 8, height - 8};
      if (action == "@interval" && retained_report) {
        // A sparse recording can have no search bars. Every time bin still has interval totals.
        for (auto* lane : GImGui->Windows)
          if (lane->Active && std::strstr(lane->Name, "##gantt_lanes")) {
            point = {lane->InnerRect.Min.x + lane->InnerRect.GetWidth() * .4f,
                     lane->InnerRect.Min.y + ImGui::GetTextLineHeight() * .65f};
            break;
          }
      } else if (action == "@interval") {
        for (auto* child : GImGui->Windows) {
          if (!child->Active || !std::strstr(child->Name, "##retained_timeline")) continue;
          const auto tint = ImGui::ColorConvertFloat4ToU32(display::im_color4(display::timeline_style(display::TimelineMark::SEARCH).color));
          const auto& vertices = child->DrawList->VtxBuffer;
          for (int i = 0; i + 2 < vertices.Size; ++i) {
            const auto& a = vertices[i];
            const auto& b = vertices[i + 2];
            const ImVec2 center{(a.pos.x + b.pos.x) / 2, (a.pos.y + b.pos.y) / 2};
            if (a.col == tint && b.col == tint && b.pos.x > a.pos.x && b.pos.y > a.pos.y && child->ClipRect.Contains(center)) {
              point = center;
              break;
            }
          }
        }
      } else if (traverse) {
        if (frame == 1 || frame == 2)
          io.AddKeyEvent(action == "@next-job" ? ImGuiKey_RightBracket : ImGuiKey_LeftBracket, frame == 1);
      } else if (action == "@band-hover") {
        if (auto pos = child_window_pos("##bands")) point = {pos->x + 160, pos->y + ImGui::GetFrameHeightWithSpacing() + 5};
      } else if (action == "@band-key") {
        if (auto pos = child_window_pos("##bands")) point = {pos->x + 36, pos->y + 8};
        if (frame == 4 || frame == 5) io.AddKeyEvent(ImGuiKey_DownArrow, frame == 4);
        if (frame == 6 || frame == 7) io.AddKeyEvent(ImGuiKey_Enter, frame == 6);
      } else if (row) {
        if (auto pos = child_window_pos(action == "@row" || action == "@single-target" ? "##targets" :
                                        action == "@track" || action == "@single-track" ? "##tracks" : "##summary"))
          point = {pos->x + 30, pos->y + 1.65f * ImGui::GetTextLineHeightWithSpacing()};
      }
      if (action == "@lower-track") {
        for (auto* list : GImGui->Windows) {
          if (list->Active && std::strstr(list->Name, "##tracks"))
            point = {list->InnerRect.Min.x + 30.f, list->InnerRect.Max.y - ui::row_height()};
        }
      }
      if (action == "@input-group" || action == "@hit" || action == "@sort" || action == "@model") {
        const char* name = action == "@input-group" ? "##tree" : action == "@hit" ? "##tree" :
                           action == "@sort" ? "##summary" : "##model_list";
        if (auto pos = child_window_pos(name))
          point = {pos->x + (action == "@input-group" ? 11.f : 30.f),
                   pos->y + (action == "@sort" ? .5f : 1.65f) * ImGui::GetTextLineHeightWithSpacing()};
      }
      if (action == "@last-model" && frame == 0)
        for (auto* w : GImGui->Windows) if (w->Active && std::strstr(w->Name, "##model_list")) ImGui::SetScrollY(w, w->ScrollMax.y);
      const bool header = action == "Run record" || action == "Folder contents" || action == "Model card" || action == "Exports" ||
                          action == "Target outcomes" || action == "Recorded tracks" || action == "Metrics" || action == "Target lifetimes" ||
                          action == "Run files" || action == "Recorded tracks###final_recorded_tracks" || action == "@metrics-page" ||
                          action == "@repeat-menu" || action == "@terminal-stop" ||
                          action == "@damaged-files" || action == "Inspect final view";
      if (frame == 1 && action == "@failed-rail") shell.browse(Workspace::Run);
      if (frame == 1 && action == "@failed-info") {
        for (auto* pane : GImGui->Windows)
          if (pane->Active && std::string_view(pane->Name).ends_with("/4"))
            ImGui::ActivateItemByID(pane->GetID("Run information"));
      }
      if (frame >= 3 && action == "@failed-info") {
        for (auto* pane : GImGui->Windows)
          if (pane->Active && std::string_view(pane->Name).ends_with("/4") && pane->ScrollMax.y > 0)
            ImGui::SetScrollY(pane, std::min(pane->ScrollMax.y, pane->Size.y * .68f));
      }
      if (frame == 1 && action == "Back to results") {
        if (auto* bar = ImGui::FindWindowByName("##workspaces")) ImGui::ActivateItemByID(bar->GetID(scene.action));
      }
      const bool modal = action == "@write" || action == "@locked-write";
      if (frame == 1 && header) {
        for (auto screen : {ScreenId::RESULTS, ScreenId::MANIFEST, ScreenId::MODEL_CARD}) {
          const auto& name = shell.report().windows[static_cast<std::size_t>(screen)];
          auto* pane = name.empty() ? nullptr : ImGui::FindWindowByName(name.c_str());
          if (!pane || !pane->Active || pane->Hidden) continue;
          const char* label = action == "@damaged-files" ? "Run files" : action == "@repeat-menu" ? "###repeat_run_menu" :
                            action == "@terminal-stop" ? "Exact values" : action == "@metrics-page" ? "##report_pages" : scene.action;
          ImGui::ActivateItemByID(pane->GetID(label));
          break;
        }
      }
      if (frame == 3 && action == "@metrics-page") {
        // The page selector becomes a combo when the tabs no longer fit.
        auto* pane = ImGui::FindWindowByName(shell.window_name(ScreenId::RESULTS).c_str());
        if (!GImGui->OpenPopupStack.empty() && GImGui->OpenPopupStack.back().Window)
          pane = GImGui->OpenPopupStack.back().Window;
        if (pane) ImGui::ActivateItemByID(pane->GetID("Metrics"));
      }
      if (frame == 1 && modal) {
        for (auto* w : GImGui->Windows)
          if (w->Active && (w->Flags & ImGuiWindowFlags_Modal))
            ImGui::ActivateItemByID(w->GetID(action == "@locked-write" ? "Replace existing files" : "Export"));
      }
      if (action == "@disabled" && tab_center) point = *tab_center;
      if ((action == "@quantiles" || action == "@indexed" || action == "@rmse" || action == "@record-search") && (frame == 1 || frame == 2)) {
        io.AddKeyEvent(ImGuiMod_Ctrl, frame == 1);
        io.AddKeyEvent(ImGuiKey_F, frame == 1);
      }
      if (frame == 1 && action == "@record-menu") {
        for (auto* child : GImGui->Windows) {
          const auto name = std::string_view(child->Name);
          if (child->Active && name.substr(name.find_last_of('/') + 1).starts_with("##retained_evidence")) {
            const auto selected = ImHashStr("selected", 0, child->ID);
            ImGui::ActivateItemByID(ImHashStr("###record_menu", 0, selected));
            break;
          }
        }
      }
      if (frame == 1 && action == "!Copy result hash") {
        const auto table = ImHashStr("##fingerprints", 0, panel_id(ScreenId::RESULTS));
        ImGui::ActivateItemByID(ImHashStr("Copy###Copy result hash", 0, ImHashStr("Result hash", 0, table)));
      } else if (frame == 1 && (action == "!Show in Metrics" || action == "!hidden-warnings" || action == "!Show checks at start")) {
        const auto table = ImHashStr("##warning_counts", 0, panel_id(ScreenId::RESULTS));
        ImGui::ActivateItemByID(ImHashStr(action == "!hidden-warnings" ? "· 71 more in Analyst view" : scene.action + 1, 0, table));
      } else if (frame == 1 && action == "^Copy exact value") {
        for (auto* child : GImGui->Windows)
          if (child->Active && std::strstr(child->Name, "##model_detail"))
            ImGui::ActivateItemByID(child->GetID("Copy exact value"));
      } else if (frame == 1 && (action == "!Recorded events near this time" || action == "!Exact values" ||
                 action == "!Evaluation record" || action == "!Track history")) {
        const auto name = action == "!Track history" ? "##track_details" : "##outcome_details";
        for (auto* child : GImGui->Windows)
          if (child->Active && std::strstr(child->Name, name)) ImGui::ActivateItemByID(child->GetID(scene.action + 1));
      } else if (frame == 1 && panel_action)
        activate(action.substr(1), action.front() == '%' ? ScreenId::MANIFEST : action.front() == '^' ? ScreenId::MODEL_CARD : ScreenId::RESULTS);
      if (frame == 1 && (action == "@model-exact" || action == "@model-field")) {
        for (auto* child : GImGui->Windows) {
          if (!child->Active || !std::strstr(child->Name, "##model_detail")) continue;
          if (action == "@model-exact") ImGui::ActivateItemByID(child->GetID("Exact values"));
          else {
            const auto table = child->GetID("##model_fields");
            const int role_index = 2;
            ImGui::ActivateItemByID(ImHashStr("Role", 0, ImHashData(&role_index, sizeof(role_index), table)));
          }
        }
      }
      if ((action == "@warning" || action == "@group") && frame == 1) {
        const auto owner = shell.source();
        const auto key = "Results/0/" + std::string(screen_info(ScreenId::MANIFEST).token) + "/" +
            std::to_string(static_cast<int>(owner.kind)) + "/" + std::to_string(owner.serial) + "/" +
            std::to_string(static_cast<int>(owner.side)) + "/" + owner.folder;
        const int row_index = 0;
        const auto table = ImHashStr("##messages", 0, ImHashStr(key.c_str()));
        ImGui::ActivateItemByID(action == "@group" ? ImHashStr("###SCN_MINSEP", 0, table) :
                               ImHashStr("Warning", 0, ImHashData(&row_index, sizeof(row_index), table)));
      }
      if (action == "@targets" || action == "@manifest" || action == "@readme-file" || action == "@config-file" ||
          action == "@unknown" || action == "@unreadable") {
        if (auto pos = child_window_pos("##inventory")) {
          std::vector<std::filesystem::path> entries;
          for (const auto& entry : std::filesystem::directory_iterator(replay::path_from_utf8(folder)))
            if (entry.is_regular_file()) entries.push_back(entry.path().filename());
          std::sort(entries.begin(), entries.end());
          const auto name = action == "@targets" ? "targets.csv" : action == "@readme-file" ? "README.txt" :
                            action == "@config-file" ? "config.resolved.toml" : action == "@unknown" ? "notes.bin" :
                            action == "@unreadable" ? "unavailable.csv" : "manifest.json";
          const auto index = std::find(entries.begin(), entries.end(), name) - entries.begin();
          const auto table_id = ImHashStr("##inventory", 0, panel_id(ScreenId::MANIFEST));
          if (frame == 0) {
            for (auto* list : GImGui->Windows) {
              if (!list->Active || !std::strstr(list->Name, "##inventory")) continue;
              const auto row_height = ImGui::GetTextLineHeight() + 2 * ImGui::GetStyle().CellPadding.y;
              ImGui::SetScrollY(list, std::max(0.f, (index + 1) * row_height - list->Size.y * .5f));
            }
          }
          if (frame == 2) ImGui::ActivateItemByID(ImHashStr(name, 0, table_id));
        }
      }
      const bool report_control = action == "Stop details" || action == "@export" || action == "@existing";
      const bool file_control = action.starts_with("Input checks at start") || action == "@file-action" || action == "@tex" ||
          action == "Read folder guide" || action == "Open recorded inputs" || action == "Back to folder contents";
      if (frame == 1 && (report_control || file_control)) {
        std::string_view label = action;
        if (action == "@export" || action == "@existing") label = "###export";
        if (action == "@file-action") label = (std::string_view(scene.file).starts_with("08_columns") || std::string_view(scene.file) == "columns") ? "Columns" : "Open run record";
        if (action == "@tex") label = "Create model_card.tex";
        activate(label, action == "@tex" ? ScreenId::MODEL_CARD : file_control ? ScreenId::MANIFEST : ScreenId::RESULTS);
      }
      if (action != "@disabled" && action != "@band-hover" && (action.empty() || frame < 1 || frame > 3)) point = {width - 8, height - 8};
      if (frame == 7 && action != "@disabled" && action != "@band-hover")
        point = {width - 12, height - 12};
      if (column_help) {
        const bool tracks = action == "@state-help";
        const auto table_id = ImHashStr(tracks ? "##tracks" : "##messages", 0, panel_id(tracks ? ScreenId::RESULTS : ScreenId::MANIFEST));
        if (const auto* table = ImGui::TableFindByID(table_id); table && table->ColumnsCount > 2)
          point = {table->Columns[tracks ? 1 : 2].WorkMinX + ImGui::GetFontSize(), table->InnerRect.Min.y + ui::row_height() * .5f};
      }
      io.AddMousePosEvent(point.x, point.y);
      if ((action == "@cancel" || action == "@escape") && (frame == 2 || frame == 3)) io.AddKeyEvent(ImGuiKey_Escape, frame == 2);
      else if (!header && !modal && !panel_action && !report_control && !file_control && !column_help && !action.empty() &&
               !traverse && action != "Back to results" && action != "@warning" && action != "@group" &&
               action != "@targets" && action != "@manifest" && action != "@readme-file" && action != "@config-file" &&
               action != "@unknown" && action != "@unreadable" && action != "@model-field" && action != "@model-exact" && action != "@record-search" && action != "@band-hover" &&
               action != "@record-menu" && action != "@landing" && action != "@quantiles" && action != "@indexed" && action != "@rmse" && action != "@disabled" && (frame == 2 || frame == 3))
        io.AddMouseButtonEvent(0, frame == 2);
      if ((row || timeline_pick) && (frame == 5 || frame == 6)) {
        io.AddKeyEvent(ImGuiMod_Ctrl, frame == 5);
        io.AddKeyEvent(ImGuiKey_C, frame == 5);
      }
      if (action == "@quantiles" && frame == 5) io.AddInputCharactersUTF8("lateness");
      if (action == "@indexed" && frame == 5) io.AddInputCharactersUTF8("incidence");
      if (action == "@rmse" && frame == 5) io.AddInputCharactersUTF8("threshold");
      if (action == "@record-search" && frame == 5) io.AddInputCharactersUTF8("seed");
      ImGui_ImplDX11_NewFrame();
      ImGui::NewFrame();
      core.begin_frame(clock.now_us());
      if (action == "@repeat") {
        if (!repeat_started) {
          core.raise(GuiEvent::RERUN_SAME, {});
          ImGui::ClosePopupToLevel(0, true);
          repeat_started = true;
        } else if (core.dialog() && core.dialog()->kind == DialogKind::OVERWRITE) {
          core.answer_dialog(true, UserEventArgs::StartChoice::OTHER_ROOT, session.out_root);
        }
        if ((!core.rerun() || !core.rerun()->finished) && frame == 2 && clock.now_us() < repeat_limit) --frame;
        if (frame >= 3 && core.rerun() && core.rerun()->finished) {
          for (auto* w : GImGui->Windows) {
            if (!w->WasActive || !std::strstr(w->Name, "##report_page_")) continue;
            w->StateStorage.SetInt(w->GetID("Run identity and limitations"), 1);
            if (frame == 6) ImGui::SetScrollY(w, w->ScrollMax.y);
          }
        }
      }
      if (frame == 0 && action == "@landing") {
        const auto recent = replay::path_from_utf8(folder).parent_path() / "earlier-run";
        core.session_file().recent_results = {folder};
        if (std::filesystem::is_directory(recent)) core.session_file().recent_results.push_back(replay::path_to_utf8(recent));
        shell.browse(Workspace::Results);
      }
      if (!terminal && frame == 0 && action.empty()) shell.open_results(folder);
      if (action == "@analyst" && frame == 0) shell.set_viewpoint(shell.source(), true);
      if (action == "!Track history" && core.state() == GuiState::REPLAY) recordings.replay().wait_ready();
      if (action == "@replay-files" && frame == 0) shell.open_results(folder);
      if (action == "@replay-files" && frame == 1) core.open_screen(ScreenId::MANIFEST);
      if (action == "@back" && frame == 0) shell.history_move(false);
      const auto side = single_headline == "candidate-side" ? Evidence::Candidate : Evidence::Baseline;
      if (frame == 0 && action == "@side-inputs") shell.open_side(side, Workspace::Setup, false);
      if (frame == 0 && action == "@replay-inputs") shell.browse(Workspace::Setup);
      if (action == "@side") {
        if (frame == 0) { UserEventArgs pair; pair.path = folder; pair.path2 = folder; core.raise(GuiEvent::OPEN_PAIR, pair); }
        if (core.state() == GuiState::COMPARE && shell.workspace() != Workspace::Results)
          shell.open_side(side, Workspace::Results, false);
      }
      if (frame == 0 && action == "Target lifetimes") shell.set_viewpoint(shell.source(), true);
      // Resolve the tab's actual frame before hovering it, including wrapped rows and text scaling.
      auto* overlay = ImGui::GetForegroundDrawList();
      int first_vertex = overlay->VtxBuffer.Size;
      if (frame == 0 && action == "@disabled") {
        const auto name = shell.window_name(ScreenId::RESULTS);
        if (auto* pane = ImGui::FindWindowByName(name.c_str())) ImGui::DebugLocateItem(pane->GetID("Target lifetimes"));
      }
      if (frame == 8) ImGui::LogToBuffer(0);
      shell.draw(96);
      if (frame == 0 && action == "@disabled" && overlay->VtxBuffer.Size >= first_vertex + 8) {
        ImRect rect(overlay->VtxBuffer[first_vertex].pos, overlay->VtxBuffer[first_vertex].pos);
        for (int i = 1; i < 8; ++i) rect.Add(overlay->VtxBuffer[first_vertex + i].pos);
        tab_center = rect.GetCenter();
      }
      if (row || timeline_pick) {
        if (auto value = core.take_clipboard()) copied = std::move(value);
      }
      core.end_frame();
      if (frame == 8) {
        text = GImGui->LogBuffer.c_str();
        ImGui::LogFinish();
        if ((blocked_manifest || complete_staging) &&
            (action.empty() || action == "@failed-rail" || action == "@failed-info")) {
          // The same diagnosis wraps at different words in the rail and report.
          std::istringstream lines(text);
          text.clear();
          for (std::string word; lines >> word;) {
            if (!text.empty()) text += ' ';
            text += word;
          }
        }
      }
      ImGui::Render();
      const float clear[4] = {.06f,.06f,.07f,1};
      host.begin_frame(clear);
      ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
      if (frame == 8) {
        std::vector<std::uint8_t> pixels;
        unsigned x = 0, y = 0;
        if (!host.read_back(&pixels, &x, &y) ||
            !write_png_bgra(replay::path_to_utf8(output / (std::string(scene.file) + ".png")), pixels, x, y).empty() ||
            text.find(scene.expected) == std::string::npos) {
          ++failures;
          std::fprintf(stderr, "%s: expected %s\n", scene.file, scene.expected);
          std::ofstream(output / (std::string(scene.file) + "-visible.txt")) << text;
        }
      }
      if (frame == 8 && timeline_pick && (!copied || copied->empty() ||
          (action == "@interval" && !copied->starts_with("[")))) {
        ++failures;
        std::fprintf(stderr, "%s: retained selection did not supply its exact clipboard text\n", scene.file);
      }
      if (frame == 8 && traverse) {
        if (std::string_view(scene.file) == "job") first_job = copied;
        else if (!first_job || (action == "@previous-job") != (copied == first_job)) {
          ++failures;
          std::fprintf(stderr, "%s: bracket traversal did not select the expected retained job\n", scene.file);
        }
      }
      if (frame == 8 && action == "@lower-track") {
        for (auto* list : GImGui->Windows)
          if (list->Active && std::strstr(list->Name, "##tracks") && list->Scroll.y == 0) {
            ++failures;
            std::fprintf(stderr, "The lower track row was not revealed after the list shrank.\n");
          }
      }
      if (frame == 8 && action == "Inspect final view" && !shell.screen_open(ScreenId::C_SCOPE)) {
        ++failures;
        std::fprintf(stderr, "The retained final projection was not restored.\n");
      }
      if (frame == 8 && action == "!Track history" &&
          (core.state() != GuiState::REPLAY || !shell.screen_open(ScreenId::TARGET_DETAIL))) {
        ++failures;
        std::fprintf(stderr, "Track history did not open for the selected recorded track.\n");
      }
      bool metric_copy_matches = false;
      if (frame == 8 && action == "@metric" && copied) {
        auto key = *copied;
        for (char& c : key) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        const auto* description = strings.find("compare.metric_tip." + key);
        metric_copy_matches = description && text.find(description->en) != text.npos;
      }
      if (frame == 8 && row && (!copied || copied->empty() ||
                                (action == "@metric" ? !metric_copy_matches : text.find(*copied) == text.npos) ||
                                (action == "@row" && *copied != "65544"))) {
        ++failures;
        std::fprintf(stderr, "%s: exact copy away from the selected cell failed (%s)\n", scene.file, copied.value_or("empty").c_str());
      }
      if (frame == 8 && action == "@warning" && text.find("ac-0 (65536)") == text.npos) {
        ++failures;
        std::fprintf(stderr, "Selected finding is missing its final words.\n");
      }
      if (frame == 8 && action == "@quantiles" && text.find("more matching metric") != text.npos) {
        ++failures;
        std::fprintf(stderr, "Lateness has no additional matching metrics in Analyst view.\n");
      }
      if (frame == 8 && terminal && !completed && !guided && action.empty()) {
        const char* operation = blocked_manifest ? "a folder named manifest.json" : failure.staging ? "a folder named DONE stands where the completion file is written" : "No cause was recorded";
        for (auto expected : {"Not saved", complete_staging ? "SCN-LOAD-BASE" : "SCN-FAKE-DEMO", "EDF",
                             complete_staging ? "Seed 20270202" : "Seed 20261023", "Run number 0", operation}) {
          if (text.find(expected) == text.npos) {
            ++failures;
            std::fprintf(stderr, "Terminal report is missing %s\n", expected);
          }
        }
        const auto preservation = complete_staging ? "All records of this run" : "may be incomplete";
        if (failure.staging && (text.find(preservation) == text.npos ||
            text.find(blocked_manifest ? "remove the folder named manifest.json" : "remove the folder named DONE") == text.npos)) {
          ++failures;
          std::fprintf(stderr, "Failed save is missing the extent of preserved records or the recovery step.\n");
        }
      }
      if (frame == 8 && (blocked_manifest || complete_staging) &&
          (action.empty() || action == "@failed-rail" || action == "@failed-info")) {
        for (const char* part : {blocked_manifest ? "a folder named manifest.json" : "a folder named DONE",
                                 blocked_manifest ? "events.csv" : "All records of this run",
                                 blocked_manifest ? "remove the folder named manifest.json" : "remove the folder named DONE"})
          if (text.find(part) == text.npos) {
            ++failures;
            std::fprintf(stderr, "%s: missing shared diagnosis: %s\n", scene.file, part);
          }
      }
      if (frame == 8 && action.empty() && single_headline.empty()) {
        for (auto evidence : {"2 of 100 evaluated targets", "65544", "65565", "2.301", "3.101", "Never confirmed",
                              "0 of 13,561 jobs", "45.14 %"}) {
          if (text.find(evidence) == text.npos) {
            ++failures;
            std::fprintf(stderr, "%s: missing %s\n", scene.file, evidence);
          }
        }
      }
      host.present(0);
    }
    if (locked != INVALID_HANDLE_VALUE) CloseHandle(locked);
  }
  return failures ? 4 : 0;
}
}  // namespace grt
