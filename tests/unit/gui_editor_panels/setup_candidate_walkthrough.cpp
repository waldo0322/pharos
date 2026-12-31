// SPDX-License-Identifier: MIT
// Native Setup acceptance on production engine services. Pass a completed standard EDF folder,
// an empty evidence directory and the client width (1280 or 1600).
#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include "gui/editor/setup_pages.hpp"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>
#include <thread>

#include "capture_environment.hpp"
#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "app/run_launcher.hpp"
#include "core/config/schema.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "core/utf8_path.hpp"
#include "generated/build_info.hpp"
#include "gui/app/gui_main.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/window.hpp"
#include "gui/editor/editor_service.hpp"
#include "gui/panels/runctl/run_folder.hpp"
#include "imgui_internal.h"

namespace {
namespace fs = std::filesystem;
using namespace sim::gui;

class CandidateWalkthrough final : public IGuiScript {
 public:
  CandidateWalkthrough(std::string baseline, fs::path output, bool different)
      : baseline_(std::move(baseline)), dir_(std::move(output)), different_(different) {}
  void before_draw(ShellCore& core) override {
    if (repairs_) {
      if (!frames_++) {
        if (step_ == 0) core.change_policy_for_comparison(baseline_);
        if (step_ == 1) {
          if (!relocate_fixture(sim::core::path_from_utf8(baseline_),dir_ / "relocated-a")) return;
          core.retry_candidate();
        }
        if (step_ == 2 && !core.locate_trial_source(utf8_from_wide((dir_ / "relocated-a").wstring()))) fail("Unable to restore the private baseline.");
        if (step_ == 3) {
          auto* editor = core.editor_screens().editor;
          if (!editor || !editor->doc()) { fail("Missing candidate editor."); return; }
          source_ = editor->doc()->file();
          fs::copy_file(source_,dir_ / "source.toml");
          if (!core.locate_trial_source(utf8_from_wide((dir_ / "source.toml").wstring()))) { fail("The private source did not reproduce A."); return; }
          if (!relocate_fixture(dir_ / "source.toml",dir_ / "relocated-source.toml")) return;
          core.retry_candidate();
        }
        if (step_ == 4 && !core.locate_trial_source(utf8_from_wide((dir_ / "relocated-source.toml").wstring()))) fail("Unable to restore the private source.");
      }
      ImGui::LogToBuffer(0);
      return;
    }
    if (intro()) {
      ++frames_;
      if (frames_ == 3) {
        if (intro_ == 0) activate_in("##workspaces","Results");
        if (intro_ == 1) activate_in("Saved results###","Open saved results...");
        if (intro_ == 2 && start_position_) {
          ImGui::GetIO().AddMousePosEvent((*start_position_)[0],(*start_position_)[1]);
          ImGui::GetIO().AddMouseButtonEvent(0,true);
        }
      }
      if (intro_ == 2 && frames_ == 5) ImGui::GetIO().AddMouseButtonEvent(0,false);
      ImGui::LogToBuffer(0);
      return;
    }
    if (!frames_++) {
      UserEventArgs args;
      if (review_candidate()) {
        static constexpr editor::SetupPage pages[]{editor::SetupPage::Overview,editor::SetupPage::Site,editor::SetupPage::Policy};
        if (review_ < 3) {
          const auto dest = editor::destination(pages[review_]);
          core.reveal({dest.screen,DestinationKind::SCREEN,dest.name});
        } else if (review_ == 3 && start_position_) ImGui::GetIO().AddMousePosEvent((*start_position_)[0],(*start_position_)[1]);
        else if (review_ == 4) activate_in("Experiment overview###","View A results");
        else if (review_ == 5) activate_in("##workspaces","Setup");
        else if (review_ == 6) activate_in("##workspaces","Back to comparison setup");
        else if (review_ == 7) {
          if (const auto run = setup_capture::environment(L"PHAROS_CANDIDATE_PICKER_RUN")) {
            picker_run_ = fs::absolute(*run).lexically_normal();
            auto root = picker_run_.parent_path().parent_path();
            const auto name = root.filename().wstring();
            if (name.size() == 13 && name.front() == L'h') root = root.parent_path();
            if (!core.set_out_root(utf8_from_wide(root.wstring()))) fail("Could not open the recorded-run fixture.");
          }
          activate_in("Experiment overview###","Use a completed run as B...");
        } else if (review_ == 8 && picker_run_.empty()) activate_in("Use a completed run as B","Cancel");
        else if (review_ == 8) {
          for (auto* window : GImGui->Windows)
            if (window->WasActive && std::string_view(window->Name).find("Completed candidates") != std::string_view::npos) {
              const auto path = utf8_from_wide(picker_run_.wstring());
              ImGui::ActivateItemByID(ImHashStr("###select-run",0,window->GetID(path.c_str())));
            }
        }
      } else if (different_) apply_distinct_baseline_step(core,args);
      else switch (step_) {
        case 0: if (!core.choosing_policy()) core.change_policy_for_comparison(baseline_); break;
        case 1:
          args.field = UserEventArgs::RunField::POLICY;
          args.policy_plugins = std::vector<std::string>{"ALG-EDF-v1","ALG-DM-v1"};
          core.raise(GuiEvent::EDIT_VALUE,args);
          break;
        case 3: core.reset_candidate(); break;
        case 4:
          args.field = UserEventArgs::RunField::SEED;
          args.value = core.identity().master_seed + 1;
          core.raise(GuiEvent::EDIT_VALUE,args);
          args.field = UserEventArgs::RunField::RUN_INDEX;
          args.value = core.identity().run_index + 1;
          core.raise(GuiEvent::EDIT_VALUE,args);
          break;
        case 5: core.restore_random_inputs(); break;
        case 6:
          core.reveal({ScreenId::POLICY,DestinationKind::FIELD,parameter_});
          break;
        case 7:
          ImGui::ActivateItemByID(ImHashStr("Edit parameters in a scenario copy...",0,
              ImHashStr("Policy parameters · edf / aircraft",0,ImHashStr("policy",0,
              ImHashStr(("###"+std::string(screen_info(ScreenId::POLICY).token)).c_str())))));
          break;
        case 8:
          ImGui::GetIO().AddInputCharactersUTF8("SCN-CANDIDATE-PARAMETERS");
          break;
        case 9: {
          auto* editor = core.editor_screens().editor;
          const auto* checked = editor->last_validation();
          const auto* current = checked && checked->config ? checked->config->tree.find_path(parameter_) : nullptr;
          if (!current || !current->is_array() || current->as_array().empty() || !current->as_array()[0].is_int()) {
            fail("The copied scenario has no editable revisit band.");
            break;
          }
          new_period_ = current->as_array()[0].as_int() + 1;
          Destination band{ScreenId::POLICY,DestinationKind::FIELD,parameter_};
          band.subfield = "[0]";
          core.reveal(std::move(band));
          break;
        }
        case 10:
          args.path = utf8_from_wide((dir_ / "candidate.toml").wstring());
          core.raise(GuiEvent::SAVE,args);
          break;
        case 11: {
          auto* editor = core.editor_screens().editor;
          if (!editor || !editor->doc() || editor->doc()->meta_id() != "SCN-CANDIDATE-PARAMETERS") {
            fail("The short run requires the private modified scenario copy.");
            break;
          }
          editor->queue_edit([](editor::ScenarioDoc& doc){ return doc.set("run.end_us",sim::gui::editor::TomlValue::integer(20'000'000)); });
          core.raise(GuiEvent::EDIT_VALUE,{});
          break;
        }
        case 12:
          args.path = utf8_from_wide((dir_ / "candidate.toml").wstring());
          core.raise(GuiEvent::SAVE,args);
          break;
        case 13: {
          const auto id = core.identity();
          const auto root = dir_ / "short-run";
          if (!core.modified_trial() || id.scenario_id != "SCN-CANDIDATE-PARAMETERS" || !core.set_out_root(utf8_from_wide(root.wstring()))) {
            fail("Refused to stage a run outside the private scenario-copy trial."); break;
          }
          const auto folder = runctl::run_folder(utf8_from_wide(root.wstring()),core.config_hash(),id.scenario_id,id.master_seed,id.run_index);
          if (!folder) { fail("No destination for the shortened copy."); break; }
          collision_ = sim::core::path_from_utf8(*folder);
          if (fs::exists(collision_)) { fail("The capture requires a fresh trial directory."); break; }
          fs::create_directories(collision_.parent_path());
          fs::copy(sim::core::path_from_utf8(baseline_),collision_,fs::copy_options::recursive);
          core.session_file().start_paused = true;
          core.set_speed(0);
          core.raise(GuiEvent::START,{});
          break;
        }
        case 14: {
          auto* modal = GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
          if (!modal) {fail("Missing confirmation for the private occupied folder."); break;}
          ImGui::ActivateItemByID(modal->GetID("Replace existing run"));
          break;
        }
        case 15: core.raise(GuiEvent::RESUME,{}); break;
        default: break;
      }
    }
    if (hover_phase_ == 1 && start_position_)
      ImGui::GetIO().AddMousePosEvent((*start_position_)[0],(*start_position_)[1]);
    if (hover_phase_ == 2 && frames_ == hover_frame_ + 1) {
      ImGui::GetIO().AddMousePosEvent(-FLT_MAX,-FLT_MAX);
      core.reveal({ScreenId::RUN_CONTROL,DestinationKind::FIELD,"###runctl_out_root"});
    }
    if (!different_ && step_ == 9 && frames_ > 1 && core.navigation && !core.navigation->pending) {
      auto& io = ImGui::GetIO();
      if (edit_stage_ == 0 && GImGui->NavId) {
        band_widget_ = GImGui->NavId;
        ImGui::ActivateItemByID(band_widget_);
        ++edit_stage_;
      } else if (edit_stage_ == 1 && ImGui::GetActiveID() == band_widget_) {
        if (auto* text = ImGui::GetInputTextState(band_widget_)) {
          text->SelectAll();
          io.AddInputCharactersUTF8(std::to_string(static_cast<double>(new_period_) / 1000000.0).c_str());
          ++edit_stage_;
        }
      } else if (edit_stage_ == 2 && core.typed_edit) {
        io.AddKeyEvent(ImGuiKey_Enter,true);
        ++edit_stage_;
      } else if (edit_stage_ == 3) {
        io.AddKeyEvent(ImGuiKey_Enter,false);
        ++edit_stage_;
      }
    }
    if (!different_ && step_ == 8 && frames_ > 2 && !GImGui->OpenPopupStack.empty()) {
      if (auto* modal = GImGui->OpenPopupStack.back().Window)
        ImGui::ActivateItemByID(modal->GetID("Save as..."));
    }
    if ((different_ && step_ == 13) || (!different_ && step_ == 15)) {
      if (core.state() == GuiState::COMPARE && core.guided_pair()) {
        if (auto* bar = ImGui::FindWindowByName("##workspaces"))
          ImGui::ActivateItemByID(bar->GetID(core.strings().tr("compare.choose.return_b")));
      } else if (core.state() == GuiState::FINISHED && !report_requested_) {
        core.open_screen(ScreenId::RESULTS);
        report_requested_ = true;
      }
    }
    ImGui::LogToBuffer(0);
  }
  std::string after_draw(ShellCore& core,const ShellUi& ui,ImFont*) override {
    const std::string rendered = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
    if (done()) return {};
    const auto has = [&](const char* value){return rendered.find(value) != rendered.npos;};
    const bool ready = !core.validating() && core.state() == GuiState::READY;
    const bool start = ui.command(FrameCommand::Start).availability.enabled;
    if (repairs_) {
      const char* labels[]{"Start run B","Locate baseline folder","Start run B","Locate source scenario","Start run B"};
      const char* files[]{"original-candidate","missing-baseline","relocated-baseline","missing-source","relocated-source"};
      if (frames_ >= 18 && !core.validating() && has(labels[step_]) &&
          ((step_ == 1 || step_ == 3) ? !core.trial_issue().empty() : core.trial_issue().empty())) {
        frames_ = 0;
        return utf8_from_wide((dir_ / (std::string(files[step_++]) + ".png")).wstring());
      }
      if (frames_ > 400) {
        std::ofstream(dir_ / "unmet-screen.txt") << rendered;
        fail("Missing source-repair state " + std::to_string(step_));
      }
      return {};
    }
    if (intro()) {
      if (intro_ == 0 && has("Open saved results...")) { ++intro_; frames_ = 0; }
      else if (intro_ == 1 && frames_ >= 18 && ui.report().change_policy_center && has("Evaluated targets") &&
               has(core.strings().tr("scene.change_policy"))) {
        start_position_ = ui.report().change_policy_center;
        ++intro_; frames_ = 0;
        return utf8_from_wide((dir_ / "try-another-policy.png").wstring());
      } else if (intro_ == 2 && core.choosing_policy()) { ++intro_; frames_ = 0; }
      if (frames_ > 450) {
        std::ofstream(dir_ / "unmet-screen.txt") << rendered;
        fail("Saved report walkthrough did not reach stage " + std::to_string(intro_));
        return utf8_from_wide((dir_ / "unmet-screen.png").wstring());
      }
      return {};
    }
    if (review_candidate()) {
      start_position_ = ui.report().setup_button_center;
      if (frames_ < (review_ == 3 ? 75u : 8u) || core.validating()) return {};
      constexpr const char* names[]{"candidate-fixed-scenario","candidate-fixed-experiment","candidate-policy-tabs","candidate-blocked-start-hover",
                                   "view-a-results","recorded-baseline-inputs","returned-to-candidate","completed-run-picker","cancelled-completed-run-picker"};
      if (review_ == 4 && (ui.workspace() != Workspace::Results || !has("Back to comparison setup"))) fail("View A results did not open Baseline A.");
      if (review_ == 5 && (ui.workspace() != Workspace::Setup || ui.source().kind != SourceKind::SavedFolder)) fail("Recorded inputs did not open.");
      if (review_ == 6 && (ui.workspace() != Workspace::Setup || !core.choosing_policy())) fail("Recorded inputs did not return to the candidate.");
      if (review_ == 7 && (!has("Browse for another run folder") || !has("Cancel"))) fail("Completed-run chooser did not open.");
      if (review_ == 7 && !picker_run_.empty() && !has("Static+DM")) fail("The recorded DM candidate was absent.");
      if (review_ == 8 && !picker_run_.empty()) {
        if (ui.workspace() != Workspace::Compare) {
          if (frames_ > 450) fail("Selecting a completed run did not open Compare.");
          return {};
        }
        ++review_;
        return utf8_from_wide((dir_ / "selected-completed-run.png").wstring());
      }
      if (review_ == 8 && has("Browse for another run folder")) fail("Cancel left the completed-run chooser open.");
      if (review_ < 2 && !has("Same as Baseline A")) fail("Protected setup page is missing its read-only explanation.");
      if (review_ == 3) ImGui::GetIO().AddMousePosEvent(-FLT_MAX,-FLT_MAX);
      frames_ = 0;
      return utf8_from_wide((dir_ / (std::string(names[review_++])+".png")).wstring());
    }
    const char* frame = nullptr;
    if (different_) {
      const auto policy = core.identity().policy_name;
      if (step_ == 0 && ready && !start && policy == "Static+DM" && has("Saved in scenario"))
        frame = "baseline-effective-differs-from-saved";
      if (step_ == 1 && ready && start && policy == "Static+EDF" && has("Baseline A") && has("Static+DM"))
        frame = "restored-saved-edf";
      if (step_ == 2 && ready && !start && policy == "Static+DM" && has("Choose a different policy"))
        frame = "restored-baseline-edf-dm";
      if (step_ == 3 && ready && start && policy == "Static+EDF") frame = "candidate-edf";
      if (step_ == 4 && ready && has("Choose another output destination") && !core.dialog() && core.baseline_intact())
        frame = "protected-baseline";
      if (step_ == 5 && core.dialog() && has("Existing run") && has("Open existing results") && core.dialog()->kind == DialogKind::OVERWRITE) frame = "existing-run-question";
      if (step_ == 6 && ui.workspace() == Workspace::Results && has("Evaluated targets") &&
          sim::core::path_from_utf8(ui.report().source_folder).lexically_normal() == collision_.lexically_normal())
        frame = "existing-run-report";
      if (step_ == 7 && ui.workspace() == Workspace::Setup && has("Start run B") && core.baseline_intact())
        frame = "returned-from-existing-report";
      if (step_ == 8 && core.dialog() && has("Existing run") && has("Cancel")) frame = "occupied-again";
      if (step_ == 9 && !core.dialog() && ready && has("Start run B") && core.baseline_intact())
        frame = "cancelled-existing-run";
      if (step_ == 10 && core.dialog() && core.dialog()->destination.exists && has("Open existing results"))
        frame = "collision-reopened";
      if (step_ == 11 && core.dialog() && has("saved run changed") && has("Replace existing run"))
        frame = "replacement-refused-after-change";
      if (step_ == 12 && root_picked_ && !core.dialog() && ready && start &&
          core.session_file().out_root == utf8_from_wide((dir_ / "new-root").wstring()) && has("Start run B"))
        frame = "changed-destination";
      if (step_ == 13 && core.session().outcome() && core.session().outcome()->result.status == RunStatus::OK &&
          sim::core::path_from_utf8(core.session().outcome()->run_folder).lexically_normal() == preview_destination_ &&
          ui.report().source_folder == core.session().outcome()->run_folder && has("new-root") &&
          ui.workspace() == Workspace::Results && has("Open comparison") && has("Evaluated targets") &&
          core.baseline_intact() && fs::is_regular_file(collision_ / "DONE"))
        frame = "completed-at-previewed-destination";
    } else switch (step_) {
      case 0:
        if (ready && core.protected_inputs() && !start && has("Choose a different policy") && has("Baseline A")
            && has("Non-preemptive EDF") && has("Start run B")) frame = "candidate-unchanged";
        break;
      case 1: if (has("Checking inputs") && !start) frame = "candidate-checking"; break;
      case 2:
        if (ready && start && core.policy_changed() && has("Ready to run") && has("Static+DM")
            && has("Non-preemptive DM")) frame = "candidate-ready";
        break;
      case 3: if (ready && !start && !core.policy_changed() && has("Choose a different policy")) frame = "restored-policy"; break;
      case 4: if (ready && !start && !core.random_inputs_match() && has("Use A’s random inputs") &&
                  core.identity().master_seed != core.baseline()->identity.master_seed &&
                  core.identity().run_index != core.baseline()->identity.run_index) frame = "different-seed"; break;
      case 5: if (ready && core.random_inputs_match() && has("Choose a different policy") &&
                  core.identity().master_seed == core.baseline()->identity.master_seed &&
                  core.identity().run_index == core.baseline()->identity.run_index) frame = "restored-seed"; break;
      case 6:
        if (ready && core.editor_screens().editor->inspected_path == parameter_ &&
            has("Edit parameters in a scenario copy")) frame = "selected-parameter";
        break;
      case 7: if (has("New scenario ID") && has("Save as...") && !has("Enter a new scenario ID") && has("Cancel")) frame = "parameter-copy-request"; break;
      case 8:
        if (ready && core.modified_trial() && has("scenario copy") && !core.protected_inputs() &&
            core.editor_screens().editor->inspected_path == parameter_) frame = "modified-copy";
        break;
      case 9:
      case 10: {
        auto* editor = core.editor_screens().editor;
        const auto* value = editor->doc()->find(parameter_);
        const bool changed = value && value->is_array() && !value->as_array().empty() &&
                             value->as_array()[0].is_int() && value->as_array()[0].as_int() == new_period_;
        const auto* checked = editor->last_validation();
        const auto* origin = checked && checked->provenance ? checked->provenance->of(parameter_) : nullptr;
        if (changed && origin && origin->layer == sim::gui::editor::LayerKind::SCENARIO &&
            checked->input.revision == editor->doc()->revision() && !core.validating()) {
          if (step_ == 9 && core.has_unsaved_edits() && !start && has("Save scenario"))
            frame = "edited-parameter";
          if (step_ == 10 && ready && start && has("Ready to run") && !core.has_unsaved_edits() && core.baseline_intact())
            frame = "edited-parameter-ready";
        }
        break;
      }
    }
    if (!different_ && step_ == 11 && !core.validating() && core.has_unsaved_edits()) frame = "shortened-scenario-copy";
    if (!different_ && step_ == 12 && ready && start && !core.has_unsaved_edits()) frame = "shortened-copy-ready";
    if (!different_ && step_ == 13 && core.dialog() && core.dialog()->kind == DialogKind::OVERWRITE && has("Replace existing run"))
      frame = "replace-private-existing-run";
    if (!different_ && step_ == 14 && core.state() == GuiState::PAUSED && ui.workspace() == Workspace::Run)
      frame = "started-candidate-b";
    if (!different_ && step_ == 15 && core.session().outcome() && core.session().outcome()->result.status == RunStatus::OK &&
        ui.workspace() == Workspace::Results && has("Open comparison") && core.baseline_intact())
      frame = "completed-candidate-b";
    const bool needs_modal = different_ ? (step_ == 5 || step_ == 8 || step_ == 10 || step_ == 11) : (step_ == 7 || step_ == 13);
    if (needs_modal) {
      const auto* popup = GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
      if (!popup || popup->Hidden || !popup->Active || !popup->DrawList->VtxBuffer.Size || frames_ < 18) frame = nullptr;
    }
    matched_frames_ = frame ? matched_frames_ + 1 : 0;
    if (!frame || (different_ && matched_frames_ < 3) || (step_ != 1 && frames_ < 4)) {
      const bool completing = (different_ && step_ == 13) || (!different_ && step_ == 15);
      const auto now = std::chrono::steady_clock::now();
      if (completing && (frames_ == 1 || core.view().t_disp_us != observed_time_ || core.state() != observed_state_)) {
        last_progress_ = now;
        observed_time_ = core.view().t_disp_us;
        observed_state_ = core.state();
      }
      if (completing ? now - last_progress_ > std::chrono::seconds(35) : frames_ > 600) {
        std::ofstream(dir_ / "unmet-screen.txt") << rendered;
        fail(std::string("Missing screen at step ") + std::to_string(step_) + ": " + core.start_blocker() + " " + core.trial_issue());
        return utf8_from_wide((dir_ / "unmet-screen.png").wstring());
      }
      return {};
    }
    if (setup_capture::environment(L"PHAROS_CANDIDATE_SETUP_CAPTURE") && step_ == 4) {
      if (!hover_phase_) {
        start_position_ = ui.report().setup_button_center;
        hover_phase_ = 1;
        hover_frame_ = frames_;
        return utf8_from_wide((dir_ / (std::string(frame)+".png")).wstring());
      }
      if (frames_ < hover_frame_ + 75u) return {};
      if (hover_phase_ == 1 && different_) {
        hover_phase_ = 2;
        hover_frame_ = frames_;
        return utf8_from_wide((dir_ / "protected-baseline-start-hover.png").wstring());
      }
      ImGui::GetIO().AddMousePosEvent(-FLT_MAX,-FLT_MAX);
      frame = different_ ? "protected-destination-field" : "different-seed-start-hover";
      hover_phase_ = 0;
    }
    if (different_ && step_ == 12) {
      const auto id = core.identity();
      const auto path = runctl::run_folder(core.session_file().out_root,core.config_hash(),id.scenario_id,id.master_seed,id.run_index);
      if (!path) { fail("Missing candidate destination after choosing a new folder"); return {}; }
      preview_destination_ = sim::core::path_from_utf8(*path).lexically_normal();
    }
    ++step_;
    matched_frames_ = 0;
    frames_ = 0;
    return utf8_from_wide((dir_ / (std::string(frame)+".png")).wstring());
  }
  void captured(const std::string&,const std::string& error) override { if (!error.empty()) fail(error); }
  bool done() const override {
    if (repairs_) return failed_ || step_ >= 5;
    if (!picker_run_.empty() && review_ == 9) return true;
    const bool setup_only = setup_capture::environment(L"PHAROS_CANDIDATE_SETUP_CAPTURE").has_value();
    const bool short_run = setup_only && setup_capture::environment(L"PHAROS_CANDIDATE_SHORT_RUN");
    return failed_ || (different_ ? step_ >= (setup_only ? 13u : 14u) : step_ >= (short_run ? 16u : 11u));
  }
  int report(const ShellCore&,const ShellUi&,bool hidden,bool,const std::string&) override {
    std::printf("%u candidate states captured\n",step_);
    return done() && !failed_ && hidden ? 0 : 1;
  }
 private:
  void apply_distinct_baseline_step(ShellCore& core,UserEventArgs& args) {
    if (step_ == 0) { core.change_policy_for_comparison(baseline_); return; }
    if (step_ == 1 || step_ == 3) {
      args.field = UserEventArgs::RunField::POLICY;
      core.raise(GuiEvent::EDIT_VALUE,args);  // Use saved policy
    } else if (step_ == 2) core.reset_candidate();
    else if (step_ == 4) {
      const auto a = sim::core::path_from_utf8(baseline_);
      const auto alias = a / ".." / a.filename();
      if (!core.set_out_root(utf8_from_wide(alias.wstring()))) { fail("Cannot select the protected test root"); return; }
      core.raise(GuiEvent::START,{});
    } else if (step_ == 5) {
      const auto a = sim::core::path_from_utf8(baseline_);
      const auto root = dir_ / "occupied";
      const auto id = core.identity();
      const auto derived = runctl::run_folder(utf8_from_wide(root.wstring()),core.config_hash(),id.scenario_id,id.master_seed,id.run_index);
      if (!derived) { fail("Missing candidate run folder"); return; }
      collision_ = sim::core::path_from_utf8(*derived);
      fs::create_directories(collision_.parent_path());
      fs::copy(a,collision_,fs::copy_options::recursive);
      core.set_out_root(utf8_from_wide(root.wstring()));
      core.raise(GuiEvent::START,{});
    } else if (step_ == 6 || step_ == 9 || step_ == 11 || step_ == 12) {
      auto* modal = GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
      if (!modal) { fail("Missing run destination dialog"); return; }
      if (step_ == 11) std::ofstream(collision_ / "DONE", std::ios::app) << "\n";
      const auto* label = step_ == 6 ? "Open existing results" : step_ == 9 ? "Cancel" :
          step_ == 11 ? "Replace existing run" : step_ == 12 ? "Choose another output destination..." : "Start run B";
      const auto id = step_ == 6 ? ImHashStr(label, 0, modal->GetID("##collision")) : modal->GetID(label);
      ImGui::ActivateItemByID(id);
    } else if (step_ == 13) {
      core.set_speed(0);
      core.raise(GuiEvent::START, {});
    } else if (step_ == 7) {
      if (auto* bar = ImGui::FindWindowByName("##workspaces"))
        ImGui::ActivateItemByID(bar->GetID("Back to comparison setup"));
    } else if (step_ == 8 || step_ == 10) core.raise(GuiEvent::START, {});
  }
  bool relocate_fixture(const fs::path& source,const fs::path& target) {
    std::error_code error;
    for (unsigned attempt=0; attempt<40; ++attempt) {
      fs::rename(source,target,error);
      if (!error) return true;
      if (error == std::errc::no_such_file_or_directory || error == std::errc::file_exists) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    fail("Could not relocate the private capture fixture: " + error.message());
    return false;
  }
  void fail(const std::string& message) { std::fprintf(stderr,"%s\n",message.c_str()); failed_ = true; }
  static void activate_in(std::string_view prefix, const char* label) {
    for (auto* window : GImGui->Windows)
      if (window->WasActive && std::string_view(window->Name).starts_with(prefix)) {
        ImGui::ActivateItemByID(window->GetID(label));
        return;
      }
  }
  bool intro() const { return !different_ && setup_capture::environment(L"PHAROS_CANDIDATE_SETUP_CAPTURE") && intro_ < 3; }
  bool review_candidate() const {
    return setup_capture::environment(L"PHAROS_CANDIDATE_SETUP_CAPTURE") && step_ == 1 && review_ < (different_ ? 4u : 9u);
  }
  bool repairs_ = setup_capture::environment(L"PHAROS_CANDIDATE_REPAIR_CAPTURE").has_value();
  fs::path source_, picker_run_;
  unsigned intro_ = 0, hover_phase_ = 0, hover_frame_ = 0;
  unsigned review_ = 0;
  std::optional<std::array<float,2>> start_position_;
  const std::string parameter_ = "alg.edf.aircraft.period_us";
  ImGuiID band_widget_ = 0;
  unsigned edit_stage_ = 0;
  std::int64_t new_period_ = 0;
  std::string baseline_;
  fs::path dir_, collision_, preview_destination_;
  bool different_;
  std::chrono::steady_clock::time_point last_progress_{};
  sim::Time observed_time_ = -1;
  GuiState observed_state_ = GuiState::EMPTY;
  bool report_requested_ = false;
  bool root_picked_ = false;
  std::optional<std::string> pick_results_folder() override {
    if (intro()) return baseline_;
    root_picked_ = true;
    return utf8_from_wide((dir_ / "new-root").wstring());
  }
  std::optional<std::string> pick_scenario_destination() override { return utf8_from_wide((dir_ / "candidate.toml").wstring()); }
  unsigned step_ = 0, frames_ = 0, matched_frames_ = 0;
  bool failed_ = false;
};
}  // namespace

int wmain(int argc,wchar_t** argv) {
  using namespace sim::gui;
  const int fma = _set_FMA3_enable(0);
  if (argc < 4 || argc > 6) return 2;
  bool different = false, light = false;
  for (int i = 4; i < argc; ++i) {
    if (std::wstring_view(argv[i]) == L"--distinct-policies") different = true;
    else if (std::wstring_view(argv[i]) == L"--light") light = true;
    else return 2;
  }
  const int width = std::stoi(argv[3]);
  if (width != 1280 && width != 1600) return 2;
  const auto output = fs::absolute(argv[2]);
  fs::create_directories(output);
  if (!fs::is_empty(output)) return 2;
  fs::create_directories(output / "runs");
  std::string error;
  auto schema = sim::core::config::Schema::load_embedded(&error);
  sim::core::registry::LoadError load_error;
  auto registry = sim::core::registry::load_embedded_registry(&load_error);
  if (!schema || !registry) return 2;
  std::ifstream exe(sim::platform::executable_path(),std::ios::binary);
  const std::string bytes{std::istreambuf_iterator<char>(exe),{}};
  auto setup = sim::app::gui_engine_setup(*schema,*registry,sim::app::registration_table(),sim::platform::deploy_root(),
      std::string(sim::build_info::kSpecVersion),sim::hash::to_hex(sim::hash::sha256(bytes)),fma);
  auto baseline = fs::absolute(argv[1]);
  if (setup_capture::environment(L"PHAROS_CANDIDATE_REPAIR_CAPTURE")) {
    fs::copy(baseline,output / "original-a",fs::copy_options::recursive);
    baseline = output / "original-a";
  }
  CandidateWalkthrough script(utf8_from_wide(baseline.wstring()),output,different);
  GuiLaunch launch;
  launch.width = width;
  launch.height = width == 1280 ? 760 : 900;
  const auto size = setup_capture::environment(L"PHAROS_CANDIDATE_TEXT_SIZE");
  launch.font_scale = size ? std::clamp(std::stoi(*size),100,200)/100. : 1.;
  launch.script_dpi = 96;
  if (light) {
    Session preferences;
    preferences.theme = Theme::LIGHT;
    fs::create_directories(output / "gui");
    if (!save_session_file(output / "gui" / "session.toml",preferences).empty()) return 2;
    launch.resume_script_session = true;
  }
  launch.script = &script;
  launch.script_dir = utf8_from_wide(output.wstring());
  launch.out_root = utf8_from_wide((output / "runs").wstring());
  launch.services = [&setup](const Session& session){return std::make_unique<sim::app::GuiEngineServices>(setup,session);};
  return gui_main(launch);
}
