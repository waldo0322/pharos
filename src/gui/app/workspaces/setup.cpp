// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/app/navigation_ui.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/file_dialogs.hpp"
#include "core/utf8_path.hpp"
#include "gui/panels/runctl/run_folder.hpp"
#include "imgui_internal.h"
#include "gui/editor/setup_pages.hpp"
#include "gui/editor/output_path.hpp"
#include "gui/model/run_info.hpp"
#include "gui/model/display_text.hpp"
#include "gui/display/number_text.hpp"
#include <algorithm>
#if defined(PHAROS_SETUP_EDITORS)
#include "core/config/values.hpp"
#include "gui/panels/editor/setup_inspector.hpp"
#include "gui/panels/editor/recording_files.hpp"
#include "gui/panels/editor/panel_common.hpp"
#include "gui/panels/editor/policy_view.hpp"
#include "gui/panels/editor/scenario_model.hpp"
#include "gui/panels/editor/ui_util.hpp"
#endif

namespace sim::gui {
using I = ScreenId;
using S = GuiState;
using P = editor::SetupPage;
namespace {
void tip(const char* text) { widget_tip(text); }

bool pause_checkbox(bool& paused) {
  const bool changed = sim::gui::ui::checkbox("Start paused",&paused);
  tip("Stop at time 0 so you can step or resume.");
  return changed;
}

std::string folder_leaf(std::string_view value) {
  auto path = core::path_from_utf8(value).lexically_normal();
  if (!path.has_filename() && path.has_relative_path()) path = path.parent_path();
  const auto leaf = (path.has_filename() ? path.filename() : path.root_path()).u8string();
  return {leaf.begin(),leaf.end()};
}
const char* page_tip(P page) {
  switch (page) {
    case P::Overview: return "Review the effective inputs and the workload planned for this experiment.";
    case P::Audit: return "Find effective values and their sources across all Setup editors.";
    case P::Flights: return "Edit individually authored targets and groups that generate targets.";
    case P::Search: return "Configure search jobs and the cues that initiate tracks.";
    case P::Details: return "Edit scenario identity, source details and constraints.";
    case P::Presets: return "Inspect and order input presets. Later presets take precedence.";
    case P::Policy: return "Choose scheduling components and inspect their parameters and permissions.";
    case P::Site: return "Edit the radar site and the geometry that determines coverage.";
    case P::AircraftModels: return "Edit the models shared by simulated targets.";
    case P::Radar: return "Inspect the beam, signal and measurement model choices.";
    case P::Tracking: return "Edit association, filtering and track creation or deletion rules.";
    case P::Classes: return "Inspect settings shared by a named class of tracks.";
    case P::Evaluation: return "Configure how PHAROS evaluates a completed experiment.";
    case P::Run: return "Review the duration, random inputs, output destination and starting pace.";
    case P::Recording: return "Choose the level of evidence retained after the run.";
    case P::Repair: return "Review unrecognized fields and their input checks.";
    default: return "";
  }
}
struct CompletedRunList final : Panel {
  struct Row { std::string path, label, saved; bool matched; };
  std::vector<Row> rows;
  std::string problem;
  void draw(PanelContext&) override {}
};

struct SetupSurface final : Panel {
  P upper = P::Overview, lower = P::Run, scenario = P::Overview, experiment = P::Site;
  bool audit = false, preferences_open = false, was_protected = false;
  std::string root;
  int active_editor = 1;
  std::optional<std::int64_t> speed;
  bool paused = false;
  std::string copy_parameter, copy_id, copy_error;
  std::function<void()> restore_split;
  std::function<Restore()> field_bookmark;
  struct Position {
    ImGuiID window = 0, widget = 0;
    bool text = false;
  } editor_position;
  struct Scroll { ImGuiID window; ImVec2 position; };
  ImGuiID editor_root = 0;
  int restore_after = -1;
  std::optional<Position> pending_position;
  std::vector<Scroll> pending_scroll;
  void remember_editor_focus() {
    auto* content = ImGui::GetCurrentWindow();
    editor_root = content->RootWindow->ID;
    auto* nav = GImGui->NavWindow;
    if (nav && GImGui->NavId && (nav == content || ImGui::IsWindowChildOf(nav,content,false,false))) {
      editor_position = {nav->ID, GImGui->NavId, GImGui->InputTextState.ID == GImGui->NavId};
    }
  }
  void draw(PanelContext&) override {}
  Restore bookmark() override {
    auto pages = remember(upper, lower, scenario, experiment, audit);
    auto field = field_bookmark ? field_bookmark() : Restore{};
    std::vector<Scroll> scroll;
    const auto* nav = GImGui->NavWindow;
    const auto focus = nav && nav->RootWindow->ID == editor_root ? editor_position : Position{};
    for (auto* w : GImGui->Windows)
      if (w->RootWindow->ID == editor_root && (w->Active || w->WasActive)) scroll.push_back({w->ID,w->Scroll});
    return [this,pages,field,scroll,focus] {
      pages();
      if (field) field();
      pending_scroll = scroll;
      pending_position = focus;
      restore_after = ImGui::GetFrameCount();
    };
  }
};

std::string surface_name(const WorkspaceSource& source) {
  return "Setup/surfaces/" + std::to_string(static_cast<int>(source.kind)) + "/" + std::to_string(source.serial);
}

bool page_tab(const char* label, bool selected, bool first, const char* help, ui::TabLevel level = ui::TabLevel::Page) {
  const bool clicked = ui::tab(label, selected, first, level);
  tip(help);
  return clicked && !selected;
}

// At larger text sizes a chooser keeps both pages accessible on one line.
bool paired_page_switch(const char* id, const char* first, const char* second, bool second_active,
                        const char* first_help, const char* second_help) {
  const auto& style = ImGui::GetStyle();
  const float required = ImGui::CalcTextSize(first).x + ImGui::CalcTextSize(second).x +
                         4 * style.FramePadding.x + style.ItemSpacing.x;
  if (required <= ImGui::GetContentRegionAvail().x) {
    const bool a = page_tab(first, !second_active, true, first_help);
    const bool b = page_tab(second, second_active, false, second_help);
    return a || b;
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  bool change = false;
  if (ImGui::BeginCombo(id, second_active ? second : first)) {
    if (ImGui::Selectable(first, !second_active)) change = second_active;
    tip(first_help);
    if (ImGui::Selectable(second, second_active)) change = !second_active;
    tip(second_help);
    ImGui::EndCombo();
  }
  return change;
}

bool pace_choice(std::optional<std::int64_t>& selected, std::optional<std::int64_t> effective = {}) {
  const auto name = [](std::int64_t speed) { return speed ? speed_factor_text(speed) : std::string("Maximum"); };
  const auto current = selected ? name(*selected) : effective ? name(*effective) : "Use scenario speed";
  bool changed = false;
  const bool table = effective && ImGui::BeginTable("starting-pace", 3, ImGuiTableFlags_SizingStretchProp);
  if (table) {
#if defined(PHAROS_SETUP_EDITORS)
    editor_panels::run_form_columns();
#else
    ImGui::TableSetupColumn("Setting");
    ImGui::TableSetupColumn("Value");
    ImGui::TableSetupColumn("Source");
#endif
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::TextWrapped("Starting speed");
    ImGui::TableSetColumnIndex(1);
    ImGui::SetNextItemWidth(-FLT_MIN);
  } else {
    ui::label_control("Starting speed");
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize()*12));
  }
  if (ImGui::BeginCombo("##starting-speed", current.c_str())) {
    if (ImGui::Selectable("Use scenario speed", !selected)) { selected.reset(); changed = true; }
    for (auto pm : kSpeedSteps) if (ImGui::Selectable(name(pm).c_str(), selected == pm)) {
      selected = pm; changed = true;
    }
    ImGui::EndCombo();
  }
  tip("Initial simulated time per second of wall time. An explicit choice applies to the next successful run.");
  if (table) {
    ImGui::TableSetColumnIndex(2);
    ImGui::TextWrapped("%s", selected ? "Run preferences" : "Scenario");
    ImGui::EndTable();
  }
  return changed;
}
}  // namespace

void ShellUi::primary_hit() {
  if (script_mode_ && ImGui::IsItemVisible()) {
    ImRect box(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    box.ClipWith(ImGui::GetCurrentWindow()->ClipRect);
    report_.setup_button_center = std::array{box.GetCenter().x, box.GetCenter().y};
  }
}

void ShellUi::start_action() {
  auto gate = command(FrameCommand::Start).availability;
  const bool candidate = core_.choosing_policy();
  const auto& typed = core_.typed_edit;
  const bool invalid = typed && !typed->apply;
  const auto& issue = core_.trial_issue();
  const bool missing_baseline = issue.starts_with("Baseline A moved") || issue.starts_with("Baseline A's folder");
  const bool source_problem = candidate && (!core_.preparing_candidate() || missing_baseline ||
        issue.starts_with("Locate") || issue.starts_with("This source") || issue.starts_with("Baseline A's source"));
  const bool rejected_destination = gate.reason == "Choose another output destination to protect Baseline A.";
  const bool strip = layout().expanded >= 0;
  ImGui::BeginDisabled(!gate.enabled);
  if (ui::primary_action(candidate ? "Start run B" : "Start run", {strip ? ImGui::GetFontSize()*10 : -FLT_MIN, 0.f})) invoke(FrameCommand::Start);
  primary_hit();
  ImGui::EndDisabled();
  const auto protected_tip = rejected_destination ? "Run B cannot be written here. This destination holds Baseline A.\n" + core_.baseline_folder() : std::string{};
  const char* blocked_tip = gate.reason.c_str();
  if (candidate && !core_.random_inputs_match()) blocked_tip = "B's random inputs differ from A's.";
  else if (gate.reason == "Choose a different policy") blocked_tip = core_.modified_trial() ?
      core_.strings().tr("editor_trial.same_parameters") : "B has the same policy as Baseline A.";
  tip(gate.enabled ? "Start the validated run (F5)." : rejected_destination ? protected_tip.c_str() : blocked_tip);
  if (strip) ImGui::SameLine();
  if (pause_checkbox(core_.session_file().start_paused)) session_changed_ = true;
  if (strip) ImGui::SameLine();
  if (!replay_exit_message_.empty() && core_.status_message().text == replay_exit_message_) {
    record_text(replay_exit_message_);
    ui::words_wrapped(replay_exit_message_);
    ImGui::SetItemTooltip("%s", replay_exit_path_.c_str());
  }
#if defined(PHAROS_SETUP_EDITORS)
  if (auto* e = core_.editor_screens().editor; e && !e->save_error().empty()) {
    record_text(e->save_error());
    ui::warning_text(e->save_error().c_str());
  }
#endif
  if (gate.enabled) {
    const auto id = core_.identity();
    const auto folder = runctl::run_folder(editor::full_output_path(core_.view().out_root), core_.config_hash(), id.scenario_id, id.master_seed, id.run_index);
    std::error_code ec;
    if (folder && std::filesystem::is_directory(core::path_from_utf8(*folder), ec)) {
      const auto& saved = folder_facts(*folder);
      scene_line("Run folder holds " + (saved.status == "OK" ? "a completed run" : std::string("an existing run")) +
          (saved.policy.empty() ? "" : " (" + saved.policy + ")") + ". " +
          (candidate ? "Start run B" : "Start run") + " will ask before replacing it.");
    } else scene_line("Ready to run");
    return;
  }
  if (!invalid && core_.validating() && !source_problem) { ui::status_slot("Checking inputs…"); return; }
  std::string label = gate.reason;
  std::string reason;
  Destination to{I::EVENTS};
  bool save = false, locate = false, random = false, choose_root = false;
  if (invalid) {
    to = typed->owner;
    label = to.path == "run.master_seed" || to.path == "###runctl_seed" ? "Correct seed" : "Correct active value";
  } else if (source_problem) {
    label = missing_baseline ? "Locate Baseline A's run folder..." : "Locate source scenario...";
    locate = true;
#if defined(PHAROS_SETUP_EDITORS)
  } else if (auto* e = core_.editor_screens().editor; e && !e->unknown_keys().empty()) {
    reason = "Unrecognized input."; label = "Review input";
    to = {I::SCENARIO, DestinationKind::FIELD, e->unknown_keys().front()};
#endif
  } else if (core_.setup_status() == "scene.save") {
    save = true;
    label = "Save scenario";
#if defined(PHAROS_SETUP_EDITORS)
    if (core_.needs_new_id()) {
      auto* editor = core_.editor_screens().editor;
      const auto& changes = editor->example_changes();
      reason = count_text(changes.size(), "setting", "settings");
      if (changes.size() == 1) {
        const auto& path = changes.front();
        const auto loc = editor->form().locate(path, *editor->doc());
        if (loc && loc->field) {
          editor_panels::KeyRow row;
          row.field = loc->field;
          row.path = path;
          reason = editor_panels::field_label(row, core_.strings());
        } else if (path == "target_group") reason = "Target groups";
        else if (path == "target") reason = "Individual targets";
      }
      reason += " changed on a read-only example. Save a copy to start with the changes, or restore the saved settings.";
      label = "Save scenario copy...";
    } else if (auto* draft = core_.editor_screens().editor; draft && draft->doc() && draft->doc()->file().empty()) {
      reason = "New scenario not saved."; label = "Save scenario as...";
    } else reason = "Unsaved changes.";
#endif
  } else if (core_.preparing_candidate() && !core_.random_inputs_match()) {
    reason = "Different random inputs would mix chance with the policy effect."; label = "Use A’s random inputs"; random = true;
  } else if (label == "Choose a different policy") {
    to = {I::POLICY,DestinationKind::FIELD,"policy.plugins"};
    to.subfield = "choose-layer";
    reason = core_.modified_trial() ? core_.strings().tr("editor_trial.same_parameters") : "B has the same policy as Baseline A.";
  } else if (rejected_destination) {
    reason = "Run B cannot be written here. This destination holds Baseline A.";
    label = "Choose another output destination..."; choose_root = true;
  } else if (const auto* o = core_.session().outcome(); label == "Check output destination" || (o && o->result.reject == RejectRule::PATH)) {
    label = "Check output destination"; to = {I::RUN_CONTROL, DestinationKind::FIELD, "###runctl_out_root"};
  } else {
    reason = gate.reason;
    label = "Reopen scenario";
#if defined(PHAROS_SETUP_EDITORS)
    if (auto* active_editor = core_.editor_screens().editor) {
      if (core_.setup_status() == "scene.changed") {
        const auto changed = active_editor->changed_file().filename().u8string();
        if (!changed.empty()) reason = std::string(changed.begin(), changed.end()) + " changed. Reopen the scenario to reload its inputs.";
      }
      const auto* result = active_editor->last_validation();
      if (result) {
        const auto first = std::find_if(result->messages.begin(),result->messages.end(),[](const auto& m){return m.error();});
        const auto count = std::count_if(result->messages.begin(),result->messages.end(),[](const auto& m){return m.error();});
        if (count) { reason = count_text(count, "error", "errors") + "."; label = "Review input checks"; }
        if (first != result->messages.end() && (first->path == "run.master_seed" || first->path == "meta.id")) {
          label = first->path == "run.master_seed" ? "Correct seed" : "Correct scenario ID";
          to = {editor::destination(editor::field_owner(first->path).page).screen,DestinationKind::FIELD,first->path};
        }
      }
    }
#endif
  }
  if (!reason.empty()) record_text(reason);
  record_text(label);
  const bool repair = ui::blocked_reason(reason.c_str(), label.c_str(), !(save && core_.needs_new_id()));
#if defined(PHAROS_SETUP_EDITORS)
  if (save && core_.needs_new_id()) {
    auto* editor = core_.editor_screens().editor;
    if (ui::link("Revert to saved") && core_.commit_typed()) {
      editor->queue_edit([](editor::ScenarioDoc& doc) { return doc.restore_saved(); });
      raise(GuiEvent::EDIT_VALUE);
    }
    tip("Restore the example's saved settings. Run-only choices are kept.");
  }
#endif
  if (locate && missing_baseline) completed_run_picker(repair, true);
  if (repair) {
    if (save) save_scenario(label == "Save scenario as...");
    else if (locate) {
      if (!missing_baseline && !script_mode_) {
        if (auto path = pick_shell_path(hwnd_, core_, ShellPicker::LocateSource)) core_.locate_trial_source(*path);
      }
    } else if (choose_root) {
      if (!script_mode_) if (auto path = pick_shell_path(hwnd_, core_, ShellPicker::OutputFolder))
        core_.set_out_root(*path);
    } else if (random) core_.restore_random_inputs();
    else if (invalid) core_.commit_typed();
    else if (label == "Reopen scenario") {
#if defined(PHAROS_SETUP_EDITORS)
      const auto* editor = core_.editor_screens().editor;
      if (editor && editor->doc() && !editor->doc()->file().empty()) {
        const auto file = editor->doc()->file().u8string();
        UserEventArgs args; args.path.assign(file.begin(), file.end()); raise(GuiEvent::OPEN_SCENARIO, args);
      } else
#endif
      pick_scenario();
    }
    else { if (to.screen == I::POLICY) core_.select_run_policy(); core_.reveal(to); }
  }
  tip(gate.reason.c_str());
  if (random) {
    constexpr auto independent = "Leave comparison and keep B's settings";
    ui::same_line_if_fits(independent);
    if (ui::link(independent)) core_.run_independently();
    tip("End this trial and keep B's inputs in Setup. Start run then runs B independently.");
  }
}

void ShellUi::run_preferences() {
#if defined(PHAROS_SETUP_EDITORS)
  if (!next_settings_) return;
  auto& storage = panels_["Setup/run-preferences"];
  if (!storage) storage = std::make_unique<SetupSurface>();
  auto& ui = static_cast<SetupSurface&>(*storage);
  constexpr auto preferences = "Run preferences";
  if (next_settings_ && !ui.preferences_open) {
    ui.root = core_.session_file().out_root;
    ui.speed = core_.starting_speed();
    ui.paused = core_.session_file().start_paused;
    ui.preferences_open = true;
    ImGui::OpenPopup(preferences);
  }
  ImGui::SetNextWindowSize({std::min(ImGui::GetMainViewport()->WorkSize.x * .85f,43 * ImGui::GetFontSize()),0},ImGuiCond_Appearing);
  if (sim::gui::ui::begin_dialog(preferences, true)) {
    sim::gui::ui::label_control("Output destination");
    tip("PHAROS saves this folder in the session file.");
    const float browse_width = ImGui::CalcTextSize("Browse...").x + 2 * ImGui::GetStyle().FramePadding.x;
    ImGui::SetNextItemWidth(-browse_width - ImGui::GetStyle().ItemSpacing.x);
    editor_panels::input_text("##root","Output destination",ui.root);
    tip(editor::full_output_path(ui.root).c_str());
    ImGui::SameLine();
    if (ImGui::Button("Browse...") && !script_mode_)
      if (auto p = pick_shell_path(hwnd_, core_, ShellPicker::OutputFolder, core::path_from_utf8(editor::full_output_path(ui.root)))) ui.root = *p;
    pace_choice(ui.speed);
    ImGui::TextWrapped("Starting speed applies to the next successful run. PHAROS saves Output destination and Start paused for future sessions.");
    pause_checkbox(ui.paused);
    const int action = sim::gui::ui::dialog_actions({{"Apply", !ui.root.empty(), ui.root.empty() ? "Enter an output destination." : "Apply these preferences."}, {"Cancel"}});
    if (action == 0 && core_.set_out_root(ui.root)) {
      core_.set_starting_speed(ui.speed);
      core_.session_file().start_paused = ui.paused;
      session_changed_ = true;
      ImGui::CloseCurrentPopup();
    }
    if (action == 1 || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  next_settings_ = ui.preferences_open = ImGui::IsPopupOpen(preferences);
#endif
}

void ShellUi::template_dialog() {
  constexpr auto title = "Create scenario from template";
#if defined(PHAROS_SETUP_EDITORS)
  if (template_requested_) {
    template_requested_ = false;
    if (core_.commit_typed()) ImGui::OpenPopup(title);
  }
  if (!ImGui::IsPopupOpen(title)) return;
  auto& chooser = panels_["Setup/template"];
  if (!chooser) chooser = editor_panels::make_template_chooser();
  PanelContext ctx{core_.view(),core_.strings(),core_,I::SCENARIO,scale_};
  ctx.navigation = this;
  chooser->draw(ctx);
#else
  (void)title;
  template_requested_ = false;
#endif
}

std::string ShellUi::configured_run_identity(std::string_view status) const {
  const auto id = core_.identity();
  std::optional<std::int64_t> duration;
  std::string recording;
#if defined(PHAROS_SETUP_EDITORS)
  if (auto* editor = core_.editor_screens().editor) {
    const auto* validation = editor->displayed_validation();
    if (validation && validation->config) {
      const auto& config = validation->config->tree;
      if (const auto* end = config.find_path("run.end_us"); end && end->is_int()) duration = end->as_int();
      if (const auto* level = config.find_path("logging.level"); level && level->is_string()) recording = level->as_string();
    }
  }
#endif
  return run_identity(id.scenario_id, id.policy_name, id.master_seed < 0 ? "" : std::to_string(id.master_seed),
                      std::to_string(id.run_index), duration, recording, status);
}

void ShellUi::completed_run_picker(bool trigger, bool baseline) {
  const auto* a = core_.baseline();
  if (!a) return;
  const char* picker = baseline ? "Locate Baseline A's run folder" : "Use a completed run as B";
  if (trigger || ImGui::IsPopupOpen(picker)) {
    auto& panel = panels_["Setup/completed-runs"];
    if (!panel) panel = std::make_unique<CompletedRunList>();
    auto& list = static_cast<CompletedRunList&>(*panel);
    if (trigger) {
      list.rows.clear();
      list.problem.clear();
      namespace fs = std::filesystem;
      const auto root = core::path_from_utf8(editor::full_output_path(core_.view().out_root));
      const fs::directory_iterator end;
      auto add_scenario_runs = [&](const fs::path& scenario) {
        std::error_code entry;
        for (fs::directory_iterator runs(scenario,entry); !entry && runs != end; runs.increment(entry)) {
          const auto& dir = runs->path();
          std::error_code check;
          if (!fs::is_regular_file(dir/"DONE",check) || (!baseline && fs::equivalent(dir,core::path_from_utf8(a->folder),check))) continue;
          const auto bytes = dir.u8string();
          const std::string path(bytes.begin(),bytes.end());
          folder_facts_.erase(path);
          const auto& saved = folder_facts(path);
          if (saved.status != "OK" || saved.result_hash.empty()) continue;
          list.rows.push_back({path,saved.scenario + " · " + saved.policy + " · Seed " + saved.seed +
              " · Run number " + saved.number + " · " + saved.saved,saved.saved,
              saved.scenario == a->identity.scenario_id && saved.seed == std::to_string(a->identity.master_seed) &&
              saved.number == std::to_string(a->identity.run_index)});
        }
      };
      // GUI output nests scenarios under a configuration hash. CLI output can put them directly under root.
      std::error_code ec;
      for (fs::directory_iterator top(root,ec); !ec && top != end; top.increment(ec)) {
        std::error_code check;
        if (!top->is_directory(check)) continue;
        const auto name = top->path().filename().u8string();
        if (name.size() != 13 || name.front() != u8'h') {
          add_scenario_runs(top->path());
          continue;
        }
        std::error_code sub;
        for (fs::directory_iterator scns(top->path(),sub); !sub && scns != end; scns.increment(sub)) {
          if (scns->is_directory(check)) add_scenario_runs(scns->path());
        }
      }
      if (ec && ec != std::errc::no_such_file_or_directory)
        list.problem = "The output destination could not be read.";
      std::sort(list.rows.begin(),list.rows.end(),[](const auto& l,const auto& r){
        if (l.matched != r.matched) return l.matched > r.matched;
        return l.saved != r.saved ? l.saved > r.saved : l.path < r.path;
      });
      ImGui::OpenPopup(picker);
    }
    if (ImGui::BeginPopupModal(picker,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
      const auto choose = [&](const std::string& path) {
        if (baseline) {
          if (!core_.locate_trial_source(path)) {
            list.problem = "Choose the folder that matches the original Baseline A.";
            return;
          }
          ImGui::CloseCurrentPopup();
          visit({Workspace::Setup});
          return;
        }
        std::error_code ec;
        if (std::filesystem::equivalent(core::path_from_utf8(path), core::path_from_utf8(a->folder), ec)) {
          list.problem = "Choose a candidate folder different from Baseline A.";
          return;
        }
        folder_facts_.erase(path);
        const auto& selected = folder_facts(path);
        if (selected.status != "OK" || selected.result_hash.empty()) {
          list.problem = "Choose a completed run folder.";
          return;
        }
        if (selected.scenario != a->identity.scenario_id || selected.seed != std::to_string(a->identity.master_seed) ||
            selected.number != std::to_string(a->identity.run_index)) {
          list.problem = "Choose a completed run with Baseline A's scenario, seed and run number.";
          return;
        }
        UserEventArgs pair; pair.path = a->folder; pair.path2 = path;
        ImGui::CloseCurrentPopup();
        raise(GuiEvent::OPEN_PAIR,pair);
      };
      if (!list.problem.empty()) ui::warning_text(list.problem.c_str());
      if (list.rows.empty() && list.problem.empty()) {
        const auto root = editor::full_output_path(core_.view().out_root);
        const auto directory = core::path_from_utf8(root);
        const auto abbreviated = (directory.root_path() / core::path_from_utf8("…") / directory.filename()).u8string();
        const std::string display(abbreviated.begin(), abbreviated.end());
        ImGui::TextWrapped("%s in the output folder %s.",
            baseline ? "No completed run was found" : "No completed run other than Baseline A was found", display.c_str());
        tip(root.c_str());
        if (!baseline) ImGui::TextWrapped("Runs matching %s, Seed %lld and Run number %lld are listed first.",
            a->identity.scenario_id.c_str(), static_cast<long long>(a->identity.master_seed),
            static_cast<long long>(a->identity.run_index));
      }
      if (!list.rows.empty()) {
        const float h = std::min(ImGui::GetMainViewport()->WorkSize.y * .5f,
            (list.rows.size()+1)*ImGui::GetFrameHeightWithSpacing());
        ImGui::BeginChild("Completed candidates",{std::min(ImGui::GetMainViewport()->WorkSize.x*.85f,
            ImGui::GetFontSize()*55),h});
        std::string selected_path;
        for (const auto& row : list.rows) {
          ImGui::PushID(row.path.c_str());
          if (ImGui::Selectable((row.label + "###select-run").c_str())) selected_path = row.path;
          tip(row.path.c_str());
          ImGui::PopID();
        }
        ImGui::EndChild();
        if (!selected_path.empty()) choose(selected_path);
      }
      const int choice = ui::dialog_actions({{"Browse for another run folder...", true}, {"Cancel", true}}, 0);
      if (choice == 0) {
        auto path = results_picker ? results_picker() : script_mode_ ? std::nullopt :
            pick_shell_path(hwnd_, core_, baseline ? ShellPicker::LocateBaseline : ShellPicker::Candidate);
        if (path) choose(*path);
      }
      if (choice == 1 || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
  }
}

void ShellUi::setup_scene() {
  const auto id = core_.identity();
  const bool candidate = core_.choosing_policy();
  const auto* a = candidate ? core_.baseline() : nullptr;
  const bool can_start = can_edit_scenario(core_.state()) || (candidate && !core_.preparing_candidate());
  if (can_start) {
    ImGui::PushID("##setup-launch");
    start_action();
    ImGui::PopID();
  }
  auto comparison = [&] {
    if (!a) return;
    const std::string candidate_heading = "Candidate B · " + id.policy_name +
        (id.scenario_id != a->identity.scenario_id ? " · " + id.scenario_id : "");
    const std::string baseline_heading = "vs Baseline A · " + a->identity.policy_name +
        (id.scenario_id != a->identity.scenario_id ? " · " + a->identity.scenario_id : "");
    record_text(candidate_heading + " " + baseline_heading);
    const bool intact = core_.baseline_intact();
    if (id.scenario_id != a->identity.scenario_id) {
      ui::identity_line(candidate_heading);
      ui::identity_line(baseline_heading);
    } else ui::identity_line(candidate_heading + "  " + baseline_heading);

    ImGui::BeginDisabled(!intact);
    const bool choose_b = ui::link("Use a completed run as B...");
    ImGui::EndDisabled();
    tip(intact ? "Choose a completed run to compare with Baseline A." : "Locate Baseline A's recorded folder first.");
    ui::same_line_if_fits("View A results");
    ImGui::BeginDisabled(!intact);
    if (ui::link("View A results")) open_results(a->folder);
    ImGui::EndDisabled();
    tip(intact ? "Open the recorded report for Baseline A." : "Locate Baseline A's recorded folder first.");
    completed_run_picker(choose_b, false);
    ImGui::Separator();
    std::vector<std::string> differences;
#if defined(PHAROS_SETUP_EDITORS)
    if (auto* e = core_.editor_screens().editor; e && e->doc()) {
      auto base = e->policy(), next = e->policy();
      base.load(a->components);
      next.load(core_.candidate_components());
      for (auto slot : {editor::Slot::L1,editor::Slot::L2,editor::Slot::L3}) {
        const auto* old = base.chosen(slot), *now = next.chosen(slot);
        if ((old ? old->alg_id : "") != (now ? now->alg_id : ""))
          differences.push_back(slot == editor::Slot::L1 ? "Observation requests (L1)" :
            slot == editor::Slot::L2 ? "Job dispatch (L2)" : "Admission and resources (L3)");
      }
      const auto* saved_doc = e->doc()->saved_document();
      const auto* saved_alg = saved_doc ? saved_doc->find("alg") : nullptr;
      const auto* draft_alg = e->doc()->find("alg");
      const bool edited_parameters = draft_alg && saved_alg ? !sim::core::config::same_value(*draft_alg,*saved_alg) :
                                                             draft_alg != saved_alg;
      const auto* checked = e->last_validation();
      const auto* parameters = checked && checked->config ? checked->config->tree.find_path("alg") : nullptr;
      const bool differs = e->copied_policy_parameters && parameters &&
                           !sim::core::config::same_value(*parameters,*e->copied_policy_parameters);
      if (core_.modified_trial() && e->has_unsaved_edits() && edited_parameters && (!parameters || differs)) {
        differences.push_back(core_.strings().tr("editor_panels.status.unsaved_policy"));
      } else if (core_.modified_trial() && core_.policy_changed()) {
        if (differs)
          differences.push_back("Policy parameters (scenario copy " + folder_leaf(e->file_path()) + ")");
        else if (differences.empty()) differences.push_back("Settings in scenario copy " + folder_leaf(e->file_path()));
      }
    }
#endif
    if (id.master_seed != a->identity.master_seed) differences.push_back("Seed " + std::to_string(id.master_seed));
    if (id.run_index != a->identity.run_index) differences.push_back("Run number " + std::to_string(id.run_index));
    std::vector<std::string> shared;
    auto share = [&](std::string field) { shared.push_back(std::move(field)); };
    if (id.scenario_id == a->identity.scenario_id) share(id.scenario_id);
    if (id.master_seed == a->identity.master_seed) share("Seed " + std::to_string(id.master_seed));
    if (id.run_index == a->identity.run_index) share("Run number " + std::to_string(id.run_index));
#if defined(PHAROS_SETUP_EDITORS)
    if (auto* e = core_.editor_screens().editor) {
      const auto& baseline = folder_facts(a->folder);
      const auto* result = e->displayed_validation();
      if (result && result->config) {
        const auto& config = result->config->tree;
        if (const auto* end = config.find_path("run.end_us"); end && end->is_int() && baseline.duration_us) {
          auto duration = plain_number(end->as_int() / 1e6) + " s";
          if (*baseline.duration_us == end->as_int()) share(duration);
          else differences.push_back("Duration " + duration);
        }
        if (const auto* level = config.find_path("logging.level"); level && level->is_string() && !baseline.level.empty()) {
          auto recording = "Recording level " + level->as_string();
          if (level->as_string() == baseline.level) share(recording);
          else differences.push_back(recording);
        }
      }
    }
#endif
    std::string changed = baseline_line(true, differences);
    if (core_.modified_trial() && differences.empty() && !core_.validating() && !core_.has_unsaved_edits())
      changed = "Differs from A: nothing yet · scenario copy " + folder_leaf(core_.file_path());
    ui::identity_line(changed);
    record_text(changed);
    if (core_.modified_trial())
      ImGui::TextWrapped("Compare will check that both runs saw the same target trajectories.");
    if (!shared.empty()) {
      const auto same = baseline_line(false, shared);
      ui::identity_line(same);
      record_text(same);
    }
  };
  const bool stacked_identity = ImGui::GetContentRegionAvail().x < 13.f * ImGui::GetFontSize();
  auto row = [&](const char* label, const std::string& value) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0); ImGui::TextWrapped("%s",label);
    if (stacked_identity) ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(stacked_identity ? 0 : 1);
    if (std::string_view(label) == "Search") {
      auto search = value;
      const std::string_view separator = " · ";
      const auto split = search.find(separator);
      if (split != search.npos && ImGui::CalcTextSize(search.c_str()).x > ImGui::GetContentRegionAvail().x)
        search.replace(split, separator.size(), "\n");
      ui::words_wrapped(search);
    } else scene_line(value);
    record_text(std::string(label) + "   " + value);
  };
  if (ImGui::BeginTable("##identity",stacked_identity ? 1 : 2,ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("Setting",ImGuiTableColumnFlags_WidthStretch,.75f);
    if (!stacked_identity) ImGui::TableSetupColumn("Value",ImGuiTableColumnFlags_WidthStretch,1.8f);
#if defined(PHAROS_SETUP_EDITORS)
    if (auto* e = core_.editor_screens().editor; e && e->doc()) {
      const auto& doc = *e->doc();
      if (const auto* title = doc.find("meta.title"); title && title->is_string()) {
        const char* supplied = doc.from_run() ? nullptr : supplied_example_title(core_.strings(), id.scenario_id);
        if (!supplied && !doc.from_run()) supplied = supplied_template_text(id.scenario_id);
        row("Scenario", supplied ? supplied : title->as_string());
        if (supplied) {
          tip(title->as_string().c_str());
          const char* description = id.scenario_id == "SCN-LOAD-BASE" ? core_.strings().tr("scene.busy_description") :
                id.scenario_id == "SCN-ARC-SINGLE" ? core_.strings().tr("scene.arc_description") : supplied_template_text(id.scenario_id, true);
          if (description) ImGui::TextWrapped("%s", description);
        }
      } else {
        row("Scenario",id.scenario_id);
      }
      row("ID",id.scenario_id);
      const auto file = doc.base_path().filename();
      const auto name = file.u8string();
      std::string source(name.begin(),name.end());
      if (doc.file().empty()) source = "Not saved yet · from the template “" + std::string(editor_panels::template_name(file)) + "”";
      else if (e->save_requires_copy()) {
        source += doc.from_run() ? " · file of a run, read-only" : " · supplied example, read-only";
        if (e->has_unsaved_edits()) source += " (changes need Save scenario copy...)";
      } else source += e->has_unsaved_edits() ? " · unsaved changes" : " · saved";
      row("Source file",source);
      const auto path = doc.base_path().u8string();
      tip(std::string(path.begin(),path.end()).c_str());
      row("Scheduling policy",id.policy_name);
      if (ImGui::IsItemHovered()) {
        auto active = editor_panels::loaded_policy(e->policy(),editor_panels::make_view(*e,core_.state()));
        if (e->policy_override()) active.load(*e->policy_override());
        std::string roles;
        for (const auto& role : editor_panels::slot_views(active)) {
          if (role.locked && !role.owner) continue;
          const auto n = static_cast<unsigned>(role.slot) + 1;
          std::string label = role.chosen ? editor_panels::item_label(*role.chosen) :
              n == 2 ? "Non-preemptive EDF (built-in)" : n == 3 ? "No admission component" : "No observation request component";
          if (!role.locked) label += " (L" + std::to_string(n) + ")";
          if (!roles.empty()) roles += " · ";
          roles += label;
        }
        tip(roles.c_str());
      }
      row("Seed",id.master_seed < 0 ? "Not set" : std::to_string(id.master_seed));
      row("Run number",std::to_string(id.run_index));
      auto setting = [&](const char* path) {
        const auto* value = doc.find(path);
        const auto* validation = e->displayed_validation();
        if (!value && validation && validation->config) value = validation->config->tree.find_path(path);
        return value;
      };
      const auto* duration = setting("run.end_us");
      row("Duration", duration && duration->is_int() ? plain_number(duration->as_int()/1e6) + " s" : "Pending");
      const auto* field = e->form().find("logging.level");
      const auto level_row = field ? editor_panels::key_row(editor_panels::make_view(*e,core_.state()),*field) : editor_panels::KeyRow{};
      const auto* level = editor_panels::effective_value(level_row);
      row("Recording level", level && level->is_string() ? editor_panels::recording_description(level->as_string()) : "Unavailable");
    }
#else
    row("Scenario",id.scenario_id);
    row("Scheduling policy",id.policy_name);
#endif
    ImGui::EndTable();
  }
  comparison();
#if defined(PHAROS_SETUP_EDITORS)
  auto* editor = core_.editor_screens().editor;
  const auto lines = editor ? editor_panels::overview_lines(*editor) : std::vector<editor_panels::OverviewLine>{};
  auto workload = [&] {
    if (lines.empty()) return;
    ImGui::SeparatorText("Workload");
    if (ImGui::BeginTable("##workload",stacked_identity ? 1 : 2,ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("Quantity",ImGuiTableColumnFlags_WidthStretch,.75f);
      if (!stacked_identity) ImGui::TableSetupColumn("Value",ImGuiTableColumnFlags_WidthStretch,1.8f);
      for (const auto& line : lines) {
        if (line.label == "Recording") continue;
        row(line.label.c_str(),line.text);
        tip(line.tip);
      }
      ImGui::EndTable();
    }
  };
  workload();
#endif
  const auto path = runctl::folder_text(editor::full_output_path(core_.view().out_root),core_.config_hash(),
                                        id.scenario_id,id.master_seed,id.run_index);
  if (core_.validating()) scene_line("Run folder · Checking…");
  else ui::subheading("Run folder");
  if (path.second.empty()) { if (!core_.validating()) scene_line("Shown when the input checks pass."); }
  else {
    const auto short_path = folder_leaf(core_.view().out_root) + "\\…\\" + folder_leaf(path.second);
    record_text(short_path);
    const bool show_full = ui::disclosure((short_path + "###derived-folder").c_str());
    tip(path.second.c_str());
    if (ImGui::GetContentRegionAvail().x > ImGui::GetItemRectSize().x + ImGui::CalcTextSize("Copy folder path").x + 4 * ImGui::GetStyle().ItemSpacing.x)
      ImGui::SameLine();
    if (ImGui::Button("Copy folder path")) core_.copy_text(path.second);
    tip("Copy the full path of this run folder.");
    if (show_full) {
      ui::path_text(path.second);
    }
  }


}

void ShellUi::setup_actions() {
  if (can_edit_scenario(core_.state())) start_action();
}

void ShellUi::setup_workspace() {
  const auto owner = frame().source;
  if (owner.kind == SourceKind::SavedFolder || owner.kind == SourceKind::Recording || owner.kind == SourceKind::PairSide) {
    if (owner.side == Evidence::Baseline || owner.side == Evidence::Candidate) {
      if (begin_pane(0,"Recorded inputs"))
        ImGui::TextWrapped("%s · %s", owner.side == Evidence::Baseline ? "Baseline A" : "Candidate B",
                           folder_facts(owner.folder).policy.c_str());
      end_pane();
    }
    panel(0,I::MANIFEST,"Recorded inputs");
    return;
  }
  const std::string surface_key = surface_name(owner);
  auto& storage = panels_[surface_key];
  if (!storage) {
    storage = std::make_unique<SetupSurface>();
    if (core_.choosing_policy()) static_cast<SetupSurface&>(*storage).upper = P::Policy;
  }
  auto& ui = static_cast<SetupSurface&>(*storage);
  frame_panels_.push_back(&ui);
  if (owner.kind == SourceKind::Landing && core_.choosing_policy()) {
    if (begin_pane(1,"Candidate B")) setup_scene();
    end_pane();
    return;
  }
  if (owner.kind == SourceKind::Landing) {
    // The launcher is one surface, including at increased text sizes.
    if (auto* node = ImGui::DockBuilderGetNode(root_); node && node->IsSplitNode()) {
      ImGui::DockBuilderRemoveNodeChildNodes(root_);
      ImGui::DockBuilderDockWindow(pane_id(1).c_str(),root_);
      ImGui::DockBuilderFinish(root_);
    }
    if (auto* node = ImGui::DockBuilderGetNode(root_)) node->LocalFlags |= ImGuiDockNodeFlags_NoTabBar;
    if (begin_pane(1,"Choose a scenario")) {
      ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.55f);
      ImGui::TextUnformatted("Choose a scenario");
      ImGui::PopFont();
      ImGui::TextWrapped("A scenario defines the targets, radar and scheduling policy. Open one, choose a policy under Setup › Scheduling policy, then press Start run.");
      ImGui::Spacing();
      const float width = ImGui::GetContentRegionAvail().x;
      const bool columns = width > 38.f * ImGui::GetFontSize();
      if (ImGui::BeginTable("##launch",columns ? 2 : 1,ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("##files",columns ? ImGuiTableColumnFlags_WidthFixed : ImGuiTableColumnFlags_WidthStretch,
                                columns ? std::max(320.f * scale_, width * .20f) : 0.f);
        if (columns) ImGui::TableSetupColumn("##examples",ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextColumn();
        ImGui::SeparatorText("Scenario files");
        if (ImGui::Button("Open scenario...")) invoke(FrameCommand::OpenScenario);
        tip("Open an existing scenario file.");
#if defined(PHAROS_SETUP_EDITORS)
        if (core_.editor_screens().editor) {
          if (ImGui::Button("New from template...")) invoke(FrameCommand::NewScenario);
          tip("Create an unsaved scenario from a supplied template.");
        }
#endif
        if (columns) recent_scenarios(false);
        ImGui::TableNextColumn();
        ImGui::SeparatorText("Examples");
        for (bool busy : {true,false}) {
          const char* name = supplied_example_title(core_.strings(), busy ? "SCN-LOAD-BASE" : "SCN-ARC-SINGLE");
          record_text(name);
          if (busy && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
          if (ui::link(name)) core_.open_example(busy);
          if (busy) ImGui::SetItemDefaultFocus();
          primary_hit();
          if (busy) report_.busy_button_center = report_.setup_button_center;
          ImGui::TextWrapped("%s", core_.strings().tr(busy ? "scene.busy_description" : "scene.arc_description"));
          ImGui::Spacing();
        }
        if (!columns) recent_scenarios(false);
        ImGui::EndTable();
      }
    }
    end_pane();
    return;
  }

  const bool editable = can_edit_scenario(core_.state());
#if defined(PHAROS_SETUP_EDITORS)
  auto* e = core_.editor_screens().editor;
  if (e) {
    e->visible_preview_subject.reset();
    if (editable && e->doc() && e->doc()->standard_origin()) core_.select_run_policy();
  }
  if (e && !ui.field_bookmark) {
    ui.field_bookmark = [this]() -> Panel::Restore {
      auto* editor = core_.editor_screens().editor;
      if (!editor) return {};
      return [this,cell=editor->selected_cell,path=editor->inspected_path] {
        if (auto* current = core_.editor_screens().editor) {
          current->selected_cell = cell;
          current->inspected_path = path;
        }
      };
    };
  }
  if (e && !ui.copy_parameter.empty() && core_.modified_trial() && !core_.protected_inputs()) {
    const auto path = std::exchange(ui.copy_parameter,{});
    core_.reveal({I::POLICY,DestinationKind::FIELD,path});
  }
  const auto& nav = core_.navigation;
  if (e && nav && nav->pending) {
    const auto before_upper = ui.upper, before_lower = ui.lower;
    const auto page = e->page_for(nav->to.screen,nav);
    if (nav->to.screen == I::EVENTS) ui.audit = false;
    else if (page == P::Audit) ui.audit = true;
    else if (page == P::Run || page == P::Recording) ui.lower = page;
    else if (page != P::None) ui.upper = page;
    if (before_upper != ui.upper || before_lower != ui.lower || nav->to.screen == I::EVENTS) {
      e->inspected_path.clear();
      e->selected_cell.reset();
    }
    if (nav->to.path == "policy.plugins" && nav->to.subfield == "run-only") core_.select_run_policy();
    if (nav->to.path == "###runctl_seed" || nav->to.path == "###runctl_run_index") e->random_run_only = true;
  }
  if (core_.protected_inputs() && !ui.was_protected) ui.upper = P::Policy;
  ui.was_protected = core_.protected_inputs();
  if (e && ui.upper == P::Repair && e->unknown_keys().empty()) {
    ui.upper = ui.scenario = P::Overview;
    ui.audit = false;
    e->inspected_path.clear();
    core_.reveal({I::EVENTS});
  }
  if (e) {
    e->setup_page = ui.upper;
    if (auto* a = core_.baseline(); a && core_.preparing_candidate()) {
      e->baseline_components = a->components;
      e->baseline_random_inputs = {a->identity.master_seed,a->identity.run_index};
    } else {
      e->baseline_components.reset();
      e->baseline_random_inputs.reset();
    }
  }
#endif
  const int expanded = layout().expanded;
  auto expand = [&](int region) {
    const char* action = expanded >= 0 ? "Restore split" : region == 3 ? "Expand run settings" : "Expand scenario editor";
    const float width = ImGui::GetFrameHeight();
    if (ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x - ImGui::GetItemRectMax().x >
        width + ImGui::GetStyle().ItemSpacing.x) ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f,ImGui::GetContentRegionAvail().x-width));
    const bool pressed = ImGui::Button("###expand",{width,width});
    const auto center = ImRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax()).GetCenter();
    const auto color = ImGui::GetColorU32(ImGuiCol_Text);
    const float extent = width * .24f;
    for (float direction : {-1.f,1.f}) {
      const float outer = direction * extent;
      const float inner = direction * extent * .3f;
      const float head = expanded >= 0 ? inner : outer;
      const float tail = expanded >= 0 ? outer : inner;
      auto* draw = ImGui::GetWindowDrawList();
      draw->AddLine({center.x+inner,center.y-inner},{center.x+outer,center.y-outer},color,1.5f);
      draw->AddLine({center.x+head,center.y-head},{center.x+tail,center.y-head},color,1.5f);
      draw->AddLine({center.x+head,center.y-head},{center.x+head,center.y-tail},color,1.5f);
    }
    if (pressed && core_.commit_typed()) {
      if (expanded < 0) {
        auto before = bookmark();
        ui.restore_split = [this,before] { restore(before); };
        remember_location();
        layout().expanded = region;
        focus_slot_ = 1;
      } else if (ui.restore_split) ui.restore_split();
      else layout().expanded = -1;
    }
    tip(action);
  };
  auto local = [&](int slot,I id,P page,PanelContext::Portion portion,Panel* custom = nullptr) {
    auto& w = *ImGui::GetCurrentWindow();
    const auto index = static_cast<std::size_t>(id);
    report_.submitted[index] = true;
    const bool local_focus = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    if (report_.windows[index].empty() || local_focus) report_.windows[index] = w.Name;
    report_.visible[index] = !w.Hidden;
    report_.docked[index] = w.RootWindow->DockId != 0;
    report_.dock_node[index] = w.RootWindow->DockId;
    std::string key;
    auto& adapter = panel_adapter(slot,id,&key);
    Panel* active = custom ? custom : &adapter;
    frame_panels_.push_back(active);
    if (local_focus) {
      if (slot == 1 || slot == 3) ui.active_editor = slot;
      focused_ = id; focused_instance_ = custom ? surface_key + "/checks" : key;
    }
    const auto token = "###" + std::string(screen_info(id).token);
    ImGui::PushOverrideID(ImHashStr(slot == 1 ? token.c_str() : key.c_str()));
    const auto vm = panel_view();
    PanelContext ctx{vm,core_.strings(),core_,id,scale_,false,core_.session_file().theme,true};
    ctx.navigation = this;
    ctx.portion = portion;
#if defined(PHAROS_SETUP_EDITORS)
    if (e) e->rendered_page = page;
#endif
    active->draw(ctx);
#if defined(PHAROS_SETUP_EDITORS)
    if (e) e->rendered_page.reset();
    if (core_.navigation && core_.navigation->to.screen == id && core_.navigation->to.kind == DestinationKind::SCREEN &&
        (!e || e->page_for(id,core_.navigation) == page || id == I::EVENTS)) core_.navigation->pending = false;
#endif
    ImGui::PopID();
  };

  if (expanded < 0) {
    if (begin_pane(0,editable ? "Experiment overview" : "Inputs used for this run")) {
      auto* pane = ImGui::GetCurrentWindow();
      if (!pane->ScrollbarY) pane->WorkRect.Max.x -= ImGui::GetStyle().ScrollbarSize;
      ui::subheading(editable ? "Experiment overview" : "Inputs used for this run");
      if (!editable) ImGui::TextWrapped("%s", core_.strings().tr("editor_panels.status.read_only"));
      setup_scene();
    }
    end_pane();
  }
#if defined(PHAROS_SETUP_EDITORS)
  if (e) e->duration_visible = e->seed_visible = e->index_visible = false;
#endif
  if (begin_pane(1, "Scenario editor")) {
    if (expanded >= 0 && editable) start_action();
    const bool upper_visible = expanded != 3;
    const float room = ImGui::GetContentRegionAvail().y;
    if (upper_visible) {
      // Anchor the default split to the viewport and retain scrolling in each form.
      const float lower = (core_.choosing_policy() ? 7.35f : 10.f) * ImGui::GetFrameHeightWithSpacing() + 2 * ImGui::GetStyle().WindowPadding.y;
      const float split = scale_ >= 2.f ? room - 3.f * ImGui::GetFrameHeightWithSpacing() :
                          scale_ >= 1.5f ? room * .75f : std::clamp(room - lower, room * .43f, room * .80f);
      if (expanded < 0) {
        const auto row = ImGui::GetFrameHeightWithSpacing();
        ImGui::SetNextWindowSizeConstraints({0, std::min(3 * row, room * .4f)}, {FLT_MAX, std::max(0.f, room - 2 * row)});
      }
      ImGui::BeginChild("upper",{0,expanded >= 0 ? 0 : split}, expanded < 0 ? ImGuiChildFlags_ResizeY : ImGuiChildFlags_None);
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(ui.upper == P::Overview ? "Scenario preview" : editor::destination(ui.upper).name);
      expand(expanded >= 0 ? 1 : ui.active_editor);
      bool models = ui.upper >= P::Site && ui.upper <= P::Evaluation;
      auto go = [&](P page) {
        if (!core_.commit_typed()) return;
        remember_location();
        ui.upper = page;
#if defined(PHAROS_SETUP_EDITORS)
        if (e) { e->inspected_path.clear(); e->selected_cell.reset(); }
#endif
        core_.navigation.reset();
        if (page >= P::Site && page <= P::Evaluation) ui.experiment = page;
        else if (page != P::Policy) ui.scenario = page;
      };
      struct SectionTab { P page; const char* label; bool selected; };
      bool owner_is_combo = false;
      auto tab_row = [&](const char* row_id,const std::vector<SectionTab>& tabs,ui::TabLevel level) {
        if (tabs.empty()) return;
        ImGui::PushID(row_id);
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        auto width = [&](const char* label) {
          return ImGui::CalcTextSize(label).x + 2 * ImGui::GetStyle().FramePadding.x + gap;
        };
        float remaining = ImGui::GetContentRegionAvail().x, total = 0;
        auto help = [&](const SectionTab& tab) {
          if (level == ui::TabLevel::Page && std::string_view(tab.label) == "Experiment settings")
            return "Edit the simulated radar and world: site, target models, radar, tracking, track classes and evaluation rules.";
          return page_tip(tab.page);
        };
        for (const auto& tab : tabs) total += width(tab.label);
        if (total > remaining) {
          const auto current = std::find_if(tabs.begin(), tabs.end(), [](const auto& t) { return t.selected; });
          const auto* label = current == tabs.end() ? tabs.front().label : current->label;
          const float combo_width = std::min(remaining, width(label) + ImGui::GetFrameHeight());
          if (scale_ >= 1.5f && level == ui::TabLevel::Nested && owner_is_combo)
            ui::same_line_if_fits(combo_width);
          if (level == ui::TabLevel::Page) owner_is_combo = true;
          ImGui::SetNextItemWidth(combo_width);
          if (ui::value_combo("##pages", label)) {
            for (const auto& tab : tabs) {
              if (ImGui::Selectable(tab.label, tab.selected)) go(tab.page);
              tip(help(tab));
            }
            ImGui::EndCombo();
          }
        } else {
          for (const auto& tab : tabs)
            if (page_tab(tab.label, tab.selected, &tab == &tabs.front(), help(tab), level)) go(tab.page);
        }
        ImGui::PopID();
      };
      tab_row("Owner tabs",{{ui.scenario,"Scenario",!models && ui.upper != P::Policy},
                            {ui.experiment,"Experiment settings",models},
                            {P::Policy,"Scheduling policy",ui.upper == P::Policy}},ui::TabLevel::Page);
      models = ui.upper >= P::Site && ui.upper <= P::Evaluation;
      std::vector<SectionTab> sections;
      if (ui.upper != P::Policy) for (const auto& d : editor::setup_destinations) {
        bool include = models ? d.page >= P::Site && d.page <= P::Evaluation :
            d.page == P::Overview || (d.page >= P::Flights && d.page <= P::Presets);
#if defined(PHAROS_SETUP_EDITORS)
        if (!models && d.page == P::Repair && e && !e->unknown_keys().empty()) include = true;
#endif
        static constexpr const char* titles[] = {"Preview", "Audit", "Targets", "Search", "Details", "Presets", "Policy",
            "Site", "Target models", "Radar", "Tracking", "Classes", "Evaluation", "Run", "Recording", "Inputs"};
        if (include) sections.push_back({d.page,titles[static_cast<unsigned>(d.page)],ui.upper == d.page});
      }
      tab_row("Section tabs",sections,ui::TabLevel::Nested);
      const auto content_id = "upper-content-" + std::to_string(static_cast<int>(ui.upper));
      ImGui::BeginChild(content_id.c_str());
      if (ui.upper == P::Policy && editable) {
        if (!core_.protected_inputs()) {
          ImGui::AlignTextToFramePadding();
          ImGui::TextUnformatted("Policy changes apply to");
          ui::begin_radio_options({"Scenario file", "This run only"});
          bool supplied = false;
#if defined(PHAROS_SETUP_EDITORS)
          supplied = e && e->doc() && e->doc()->standard_origin();
#endif
          ImGui::BeginDisabled(supplied);
          if (ImGui::RadioButton("Scenario file",!core_.selecting_run_policy()) && core_.commit_typed())
            core_.reveal({I::POLICY,DestinationKind::SECTION,"policy"});
          ImGui::EndDisabled();
          tip(supplied ? "Supplied examples are read-only. Use Save scenario copy... to keep changes in a file." : "Save changes to the policy components in this scenario.");
          if (ui::wrapping_radio("This run only",core_.selecting_run_policy()) && core_.commit_typed()) core_.select_run_policy();
        } else scene_line("Candidate B’s components apply to this run only.");
#if defined(PHAROS_SETUP_EDITORS)
        if (core_.selecting_run_policy() && e && e->doc()) {
          const auto saved = editor_panels::loaded_policy(e->policy(),editor_panels::make_view(*e,core_.state()));
          const auto* a = core_.preparing_candidate() ? core_.baseline() : nullptr;
          auto baseline = e->policy(), current = saved;
          if (a) baseline.load(a->components);
          if (e->policy_override()) current.load(*e->policy_override());
          auto restore = [&](const char* row,const std::string& name,bool applied,bool from_a) {
            ImGui::PushID(row);
            scene_line(std::string(row) + "   " + name);
            const char* action = core_.strings().tr(from_a ? "editor_trial.copy_to_b" : "editor_trial.saved_policy");
            ui::same_line_if_fits(action);
            ImGui::BeginDisabled(applied);
            if (ImGui::Button(action) && core_.commit_typed()) {
              if (from_a) core_.reset_candidate();
              else { UserEventArgs args; args.field = UserEventArgs::RunField::POLICY; raise(GuiEvent::EDIT_VALUE,args); }
            }
            if (!from_a && !applied && script_mode_) {
              const auto c = ImRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax()).GetCenter();
              report_.clear_override_center = std::array{c.x,c.y};
            }
            ImGui::EndDisabled();
            const auto help = applied ? "These components are already selected." : from_a ?
                "Set Candidate B’s components to Baseline A’s (" + name + ")." : "Use the components saved in the scenario.";
            tip(help.c_str());
            ImGui::PopID();
          };
          if (!a || saved.plugins() != baseline.plugins())
            restore("Saved in scenario",saved.policy_name(),!e->policy_override(),false);
          if (a) restore("Baseline A",baseline.policy_name(),current.plugins() == baseline.plugins() && !core_.policy_changed(),true);
        }
#endif
      }
#if defined(PHAROS_SETUP_EDITORS)
      const bool copy_requested = e && e->requested_parameter_copy.has_value();
      const bool protected_page = editable && e && core_.protected_inputs() && ui.upper != P::Policy;
      if (protected_page) scene_line("Same as Baseline A in this comparison.");
      const bool other_page_copy = protected_page && ImGui::Button("Edit parameters in a scenario copy...");
      if (protected_page) tip("Create an editable scenario copy for Candidate B.");
      if ((copy_requested || other_page_copy) && core_.commit_typed()) {
        ui.copy_parameter = copy_requested ? *e->requested_parameter_copy : "policy.plugins";
        if (core_.protected_inputs()) save_scenario(true);
        else {
          ui.copy_id = e->doc()->meta_id() + "-COPY";
          if (!core_.id_error(ui.copy_id).empty()) ui.copy_id = "SCN-COPY";
          ui.copy_error.clear();
          ImGui::OpenPopup("Edit parameters in a scenario copy");
        }
      }
      if (e) e->requested_parameter_copy.reset();
      if (e && sim::gui::ui::begin_dialog("Edit parameters in a scenario copy")) {
        sim::gui::ui::label_control("New scenario ID");
        editor_panels::input_text("##copy-id","Scenario ID",ui.copy_id);
        const auto problem = core_.id_error(ui.copy_id);
        const bool usable = problem.empty() && e->doc() && e->doc()->meta_id() != ui.copy_id;
        if (!usable) ImGui::TextWrapped("%s",ui.copy_id.empty() ? "Enter a new scenario ID" :
            !problem.empty() ? core_.strings().tr(problem) : "Enter an ID different from the current scenario.");
        if (!ui.copy_error.empty()) ImGui::TextWrapped("%s",ui.copy_error.c_str());
        const int choice = sim::gui::ui::dialog_actions({{"Save as...", usable, "Enter a distinct scenario ID."}, {"Cancel"}}, -1, false, 0);
        if (choice == 0) {
          if (auto file = pick_scenario_save(ui.copy_id)) {
            UserEventArgs args;
            args.path = *file;
            args.text = ui.copy_id;
            ui.copy_error = e->copy_scenario(args);
            if (ui.copy_error.empty()) {
              last_save_directory_ = core::path_from_utf8(*file).parent_path();
              core_.reveal({I::POLICY,DestinationKind::FIELD,std::exchange(ui.copy_parameter,{})});
              ImGui::CloseCurrentPopup();
            }
          }
        }
        if (choice == 1 || ImGui::IsKeyPressed(ImGuiKey_Escape)) { ui.copy_parameter.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
      }
#endif
      const auto page = ui.upper;
      local(1,editor::destination(page).screen,page,page == P::Overview ? PanelContext::Portion::Preview : PanelContext::Portion::ScenarioEditor);
      ui.remember_editor_focus();
      ImGui::EndChild();
      ImGui::EndChild();
    }
    if (expanded < 0 || expanded == 3) {
      ImGui::BeginChild("lower",{0,0},ImGuiChildFlags_Borders);
      if (paired_page_switch("##run_pages", editor::destination(P::Run).name, editor::destination(P::Recording).name,
                            ui.lower == P::Recording, page_tip(P::Run), page_tip(P::Recording)) && core_.commit_typed()) {
          remember_location(); ui.lower = ui.lower == P::Run ? P::Recording : P::Run; core_.navigation.reset();
#if defined(PHAROS_SETUP_EDITORS)
          if (e) { e->inspected_path.clear(); e->selected_cell.reset(); }
#endif
        }
      if (expanded == 3) expand(3);
      ImGui::BeginChild(ui.lower == P::Run ? "lower-content-run" : "lower-content-recording");
      auto* form = ImGui::GetCurrentWindow();
      if (!form->ScrollbarY) form->WorkRect.Max.x -= ImGui::GetStyle().ScrollbarSize;
      local(3,I::SETTINGS,ui.lower,PanelContext::Portion::RunSettings);
#if defined(PHAROS_SETUP_EDITORS)
      if (ui.lower == P::Run && e && editable) {
        auto& options = panels_[surface_key + "/options"];
        if (!options) options = editor_panels::make_launch_options();
        const auto vm = panel_view();
        PanelContext ctx{vm,core_.strings(),core_,I::RUN_CONTROL,scale_};
        ctx.navigation = this;
        options->draw(ctx);
        if (e->random_run_only && (e->inspected_path == "run.master_seed" || e->inspected_path == "run.index") &&
            ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))
          focused_instance_ = surface_key + "/options";
        auto speed = core_.starting_speed();
        if (pace_choice(speed,core_.display().speed_pm)) core_.set_starting_speed(speed);
        ctx.portion = PanelContext::Portion::RunSettings;
        e->destination_protects_baseline = core_.baseline() && command(FrameCommand::Start).availability.reason == "Choose another output destination to protect Baseline A.";
        options->draw(ctx);
        ImGui::SameLine();
        if (ImGui::Button("Browse...") && !script_mode_ && core_.commit_typed())
          if (auto p = pick_shell_path(hwnd_, core_, ShellPicker::OutputFolder, core::path_from_utf8(editor::full_output_path(vm.out_root))))
            core_.set_out_root(*p);
        sim::gui::ui::same_line_if_fits("Copy path");
        if (ImGui::Button("Copy path")) core_.copy_text(editor::full_output_path(vm.out_root));
        tip("Copy the output destination path.");
      }
#endif
      ui.remember_editor_focus();
      ImGui::EndChild();
      ImGui::EndChild();
    }
  }
  end_pane();
  if (ui.pending_position && ImGui::GetFrameCount() > ui.restore_after) {
    const auto pos = *ui.pending_position;
    if (auto* w = ImGui::FindWindowByID(pos.window); w && w->Active && !w->Hidden && pos.widget) {
      // Apply to the restored child after the split has laid out its controls.
      if (pending_focus_) {
        pending_focus_->window = w->Name;
        pending_focus_->widget = pos.widget;
        for (const auto& scroll : ui.pending_scroll) if (scroll.window == pos.window) {
          pending_focus_->scroll_x = scroll.position.x;
          pending_focus_->scroll_y = scroll.position.y;
        }
      }
      ImGui::FocusWindow(w);
      ImGui::SetFocusID(pos.widget,w);
      if (pos.text) {
        ImGui::ActivateItemByID(pos.widget);
        GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput | ImGuiActivateFlags_TryToPreserveState;
      }
    }
    for (const auto& scroll : ui.pending_scroll) {
      auto* w = ImGui::FindWindowByID(scroll.window);
      if (w && w->Active) { ImGui::SetScrollX(w,scroll.position.x); ImGui::SetScrollY(w,scroll.position.y); }
    }
    ui.pending_position.reset();
    ui.pending_scroll.clear();
  }
  if (expanded >= 0) return;
  if (begin_pane(2,"Checks and details")) {
    if (paired_page_switch("##check_pages", "Input checks", "Input audit", ui.audit,
                          "Problems found in the scenario and run settings.", page_tip(P::Audit)) && core_.commit_typed()) {
      remember_location(); ui.audit = !ui.audit;
    }
#if defined(PHAROS_SETUP_EDITORS)
    auto& checks = panels_[surface_key + "/checks"];
    if (!checks) checks = editor_panels::make_setup_inspector();
    const bool details = e && !e->inspected_path.empty();
    const float available = ImGui::GetContentRegionAvail().y;
    const float controls = 4 * ImGui::GetFrameHeightWithSpacing();
    const float three_findings = controls + 4 * ui::row_height() + ImGui::GetStyle().WindowPadding.y;
    const float findings_height = editor_panels::findings_height_limit(available,scale_);
    const bool size_to_findings = details && !ui.audit;
    if (size_to_findings)
      ImGui::SetNextWindowSizeConstraints({0, std::min(three_findings, findings_height)}, {FLT_MAX, findings_height});
    ImGui::BeginChild("findings",{0,details && !size_to_findings ? findings_height : 0},
                      size_to_findings ? ImGuiChildFlags_AutoResizeY : 0);
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F) &&
        !ImGui::IsPopupOpen("",ImGuiPopupFlags_AnyPopupId) && !core_.dialog()) {
      const auto screen = ui.audit ? I::SETTINGS : I::EVENTS;
      const auto vm = panel_view();
      PanelContext ctx{vm,core_.strings(),core_,screen,scale_};
      ctx.navigation = this;
      auto& inspector = ui.audit ? panel_adapter(2,screen) : *checks;
      if (core_.commit_typed() && inspector.on_shortcut(PanelShortcut::FILTER,ctx))
        ImGui::FocusWindow(ImGui::GetCurrentWindow());
    }
    if (ui.audit) local(2,I::SETTINGS,P::Audit,PanelContext::Portion::Whole);
    else local(2,I::EVENTS,P::Audit,PanelContext::Portion::Whole,checks.get());
    ImGui::EndChild();
    if (details) {
      ImGui::BeginChild("details");

      const auto vm = panel_view();
      PanelContext ctx{vm,core_.strings(),core_,I::SETTINGS,scale_};
      ctx.navigation = this;
      checks->draw(ctx);
      ImGui::EndChild();
    }
#endif
  }
  end_pane();
}
}  // namespace sim::gui
