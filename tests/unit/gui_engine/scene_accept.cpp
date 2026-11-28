// SPDX-License-Identifier: MIT
#include "unit/gui_engine/scene_accept.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <utility>

#include <imgui_internal.h>

#include "gui/app/shell_ui.hpp"
#include "gui/display/number_text.hpp"
#include "gui/editor/editor_service.hpp"
#include "gui/panels/editor/policy_view.hpp"
#include "gui/panels/compare/compare_session.hpp"
#include "gui/panels/compare/compare_text.hpp"
#include "gui/replay/view_dump.hpp"

namespace gtest {

namespace {

using namespace sim::gui;
using Clock = std::chrono::steady_clock;
using S = GuiState;
using E = GuiEvent;

std::string utf8(const std::filesystem::path& p) {
  const auto bytes = p.u8string();
  return {bytes.begin(), bytes.end()};
}

class Scenes final : public IGuiScript {
 public:
  Scenes(const std::filesystem::path& dir, std::array<std::string, 4> partners, bool default_pace, Clock::time_point launched, bool busy, bool policy_rerun)
      : dir_(dir), partners_(std::move(partners)), default_pace_(default_pace), busy_(busy), policy_rerun_(policy_rerun), trace_(dir / "states.txt"), start_(launched) {}

  void before_draw(ShellCore& core) override {
    collect_widgets();
    if (step_ == Step::APPLY_STOP) {
      core.answer_dialog(true);
      step_ = Step::END;
    }
  }
  void captured(const std::string&, const std::string& error) override { if (!error.empty()) fail(error); }
  bool done() const override { return finished_ || !error_.empty(); }
  int report(const ShellCore& core, const ShellUi& ui, bool hidden, bool, const std::string&) override {
    std::printf("Scene check %s; actions to first completion %d; wall time %.3f s; GUI hash %s\n%s\n",
                finished_ && hidden && error_.empty() ? "passed" : "failed", first_run_actions_, elapsed_, hash_.c_str(),
                error_.c_str());
    if (!error_.empty()) {
      std::fprintf(stderr, "%s\n%s", ui.report().status_text.c_str(), ui.report().scene_text.c_str());
      for (const auto& n : core.notices()) std::fprintf(stderr, "%s\n", n.text.c_str());
      if (core.dialog()) for (const auto& m : core.dialog()->messages) std::fprintf(stderr, "%s\n", m.c_str());
    }
    return finished_ && hidden && error_.empty() && trace_ ? 0 : 4;
  }

  std::string after_draw(ShellCore& c, const ShellUi& ui, ImFont*) override;

 private:
  enum class Step { OPEN, START, FOCUS_INDEX, TYPE_INDEX, COMMIT_INDEX, CHECK_INDEX, LIVE, COMPLETE, PAIR, OPEN_SAVED_PAIR, SAVED_PAIR, REFUSE, REFUSED, TRAJECTORY, UNPAIRED,
                    TARGETS, RERUN, PICK_POLICY, SELECT_POLICY, CHECK_OVERRIDE, CLEARED, RESET_TO_A, START_B, COMPLETE_B, PAIRED_B, B_EXPLORER, B_FILES, B_RESULTS, RETURN_B, RETURN_A, STANDARD_RERUN, PAUSE, CANCEL_PAUSED, RESUME, STOP, CONFIRM, APPLY_STOP, END };
  void fail(std::string reason) { error_ = std::move(reason); }
  bool shows(const ShellUi& ui, const char* label) const { return ui.report().scene_text.find(label) != std::string::npos; }
  void click(const std::optional<std::array<float, 2>>& center) {
    if (!center) { fail("Setup button outside the visible window"); return; }
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent((*center)[0], (*center)[1]);
    io.AddMouseButtonEvent(0, true);
    release_mouse_ = true;
    clicked_on_frame_ = frames_;
    trace_ << "click " << actions_ + 1 << " at " << (*center)[0] << ' ' << (*center)[1] << '\n';
    ++actions_;
  }
  std::string capture(const char* name, const ShellCore& c, const ShellUi& ui);
  void pair(ShellCore& c, std::size_t index) {
    UserEventArgs a;
    a.path = partners_[index];
    c.raise(E::COMPARE_WITH, a);
  }
  Step step_ = Step::OPEN;
  bool checked_settings_ = false;
  std::uint64_t index_job_ = 0;
  std::filesystem::path dir_;
  std::array<std::string, 4> partners_;
  bool default_pace_;
  bool busy_;
  bool policy_rerun_;
  std::string folder_a_;
  std::ofstream trace_;
  Clock::time_point start_;
  int actions_ = 0;
  int first_run_actions_ = 0;
  int frames_ = 0;
  int terminal_frames_ = 0;
  int compare_frames_ = 0;
  int blocked_tab_frames_ = 0;
  int ready_frames_ = 0;
  int clicked_on_frame_ = 0;
  std::size_t history_ = 0;
  double elapsed_ = 0;
  std::string hash_, error_;
  bool release_mouse_ = false;
  bool finished_ = false;
  bool checked_clear_ = false;
  bool captured_finalizing_ = false;
};

std::string Scenes::capture(const char* name, const ShellCore& c, const ShellUi& ui) {
  std::ofstream out(dir_ / (std::string(name) + ".txt"), std::ios::binary);
  const auto& vm = c.view();
  const auto d = replay::dump_view(vm);
  out << "state=" << to_token(c.state()) << "\nview_state=" << to_token(vm.state) << "\n" << ui.report().status_text << "\n" << ui.report().scene_text;
  const auto size = ImGui::GetMainViewport()->Size;
  out << "viewport_px=" << size.x << " x " << size.y << "\nfont_scale=" << ImGui::GetStyle().FontScaleMain
      << "\ndpi_scale=" << ImGui::GetStyle().FontScaleDpi << "\n";
  if (const auto& point = ui.report().setup_button_center)
    out << "primary_button_px=" << (*point)[0] << ' ' << (*point)[1] << "\n";
  const auto rect = [&](const char* id) {
    const auto* w = ImGui::FindWindowByName(id);
    if (w && w->Active) out << id << " rect_px=" << w->Pos.x << ' ' << w->Pos.y << ' '
                             << w->Size.x << ' ' << w->Size.y << " visible=" << !w->Hidden << "\n";
  };
  for (auto id : {"##MainMenuBar", "##workspaces", "##run_identity", "##run_status", "##notice_line"}) rect(id);
  for (const auto& id : ui.report().windows) if (!id.empty()) rect(id.c_str());
  if (vm.head) out << "snapshot_seq=" << vm.head->seq << "\n";
  out << "t_disp_us=" << d.t_disp_us << "\nbeam=" << to_token(d.beam.state) << "\n";
  for (const auto& t : d.tracks) out << "track=" << t.id << "\n";
  for (const auto& j : d.jobs) out << "job=" << j.id << " release_us=" << j.r_us << " deadline_us=" << j.d_us << "\n";
  out << "wedges=" << d.wedges.size() << "\ntruth_rows=" << d.truth.size() << "\n";
  for (const auto& screen : screen_table()) {
    const auto i = static_cast<std::size_t>(screen.id);
    if (ui.report().submitted[i]) out << screen.token << " dock=" << ui.report().dock_node[i] << "\n";
  }
  if (vm.compare && vm.compare->report()) {
    const auto& r = *vm.compare->report();
    out << "per_target_available=" << (r.verdict.crn ? "true" : "false") << "\n";
    if (!r.verdict.crn) out << compare::pairs_blocked_text(c.strings(), r.verdict) << "\n";
    out << c.strings().tr("compare.summary.note") << "\n";
    for (const auto& h : r.runs)
      out << h.folder_path << "  " << h.result_hash << "  " << h.scenario_id << "  " << h.policy_name << "  " << h.master_seed << "  " << h.run_index << "  " << h.status << "\n";
    for (const auto& b : compare::banners(c.strings(), r)) {
      out << b.text << "\n";
      for (const auto& l : b.lines) out << l << "\n";
    }
    out << c.strings().tr("compare.overview.glance") << "\n";
    for (const auto& m : compare::overview_metrics) {
      for (const auto& row : r.summary) {
        if (row.metric != m.token || row.group != "ALL") continue;
        out << compare::metric_meaning(c.strings(), row) << '\t' << row.metric << '\t' << c.strings().tr(m.direction)
            << '\t' << display::summary_value_text(row.metric, row.form, row.a.value_or(""))
            << '\t' << display::summary_value_text(row.metric, row.form, row.b.value_or(""))
            << '\t' << display::summary_value_text(row.metric, row.form, row.delta) << "\n";
      }
    }
    for (const auto key : {"compare.summary.metric","compare.summary.group","compare.summary.unit","compare.side.a",
                           "compare.side.b","compare.summary.delta"}) out << c.strings().tr(key) << '\t';
    out << "Meaning (tooltip)\n";
    for (const auto& row : r.summary) {
      out << row.metric << '\t' << row.group << '\t' << sim::gui::display::summary_unit(row.metric)
          << '\t' << (row.a ? display::summary_value_text(row.metric, row.form, *row.a) : compare::absent_text(c.strings()))
          << '\t' << (row.b ? display::summary_value_text(row.metric, row.form, *row.b) : compare::absent_text(c.strings()))
          << '\t' << display::summary_value_text(row.metric, row.form, row.delta)
          << '\t' << compare::metric_meaning(c.strings(), row) << "\n";
    }
  }
  out.close();
  if (!out) fail("Could not save the screen dump");
  return utf8(dir_ / (std::string(name) + ".png"));
}

std::string Scenes::after_draw(ShellCore& c, const ShellUi& ui, ImFont*) {
  const auto& vm = c.view();
  const auto state = vm.state;
  while (history_ < c.history().size()) {
    const auto& change = c.history()[history_++];
    trace_ << std::unitbuf << to_token(change.from) << ' ' << to_token(change.event) << ' ' << to_token(change.to) << '\n';
  }
  if (Clock::now() - start_ > std::chrono::minutes(6)) fail("Timed out at step " + std::to_string(static_cast<int>(step_)));
  if (state == S::ABORTED && step_ != Step::END) fail("Unexpected aborted run");
  if (step_ == Step::START && (c.dialog() || (state == S::EDIT && !c.validating() && !vm.validation.empty())))
    fail("Example failed to open or validate");
  if (done()) return {};
  ++frames_;
  if (state != S::COMPARE) compare_frames_ = 0;
  if (clicked_on_frame_ > 0 && frames_ - clicked_on_frame_ <= 3) {
    const auto& io = ImGui::GetIO();
    trace_ << "pointer " << io.MousePos.x << ' ' << io.MousePos.y << " down=" << io.MouseDown[0];
    if (const auto& p = ui.report().setup_button_center) trace_ << " button=" << (*p)[0] << ' ' << (*p)[1];
    if (const auto* w = ImGui::GetCurrentContext()->HoveredWindow) trace_ << " window=" << w->Name;
    trace_ << '\n';
  }
  if (release_mouse_) { ImGui::GetIO().AddMouseButtonEvent(0, false); release_mouse_ = false; }
  switch (step_) {
    case Step::OPEN:
      if (frames_ == 60 && !shows(ui, "Follow one target")) {
        fail("The scenario chooser did not appear in " + std::string(workspace_names[static_cast<int>(ui.workspace())]));
        return capture("missing_chooser", c, ui);
      }
      if (frames_ < 5 || !shows(ui, "Follow one target")) break;
      if (policy_rerun_ && !busy_) {
        UserEventArgs args;
        args.path = partners_[3];
        c.raise(E::OPEN_SCENARIO, args);
      } else click(busy_ ? ui.report().busy_button_center : ui.report().setup_button_center);
      step_ = Step::START;
      return capture("empty", c, ui);
    case Step::START:
      if (state != S::READY || c.state() != S::READY || c.validating() || ++ready_frames_ < 10) break;
      if (!shows(ui, "Ready to run") || !shows(ui, busy_ ? "SCN-LOAD-BASE" : policy_rerun_ ? "SCN-POLICY-PAIR" : "SCN-ARC-SINGLE")) { fail("Wrong setup values"); break; }
      if (policy_rerun_ && !checked_settings_) {
        if (!c.navigation) {
          c.reveal({ScreenId::SETTINGS, DestinationKind::FIELD, "tracker.gate.gamma"});
          break;
        }
        auto* settings = ImGui::FindWindowByName(ui.window_name(ScreenId::SETTINGS).c_str());
        if (c.navigation->pending) {
          if (ready_frames_ > 90) fail("Settings did not reveal the requested input");
          break;
        }
        const auto& g = *ImGui::GetCurrentContext();
        auto* focused = g.NavWindow;
        if (c.navigation->to.kind != DestinationKind::FIELD || !settings || settings->Hidden || !focused ||
            !settings->RootWindow->DockTabIsVisible || focused->RootWindow != settings->RootWindow || !g.NavId ||
            !focused->InnerClipRect.Contains(ImGui::WindowRectRelToAbs(focused, focused->NavRectRel[0]).GetCenter())) {
          fail("Settings field is outside the visible, focused tab");
          break;
        }
        checked_settings_ = true;
        UserEventArgs edit;
        edit.field = UserEventArgs::RunField::RUN_INDEX;
        edit.value = 1;
        c.raise(E::EDIT_VALUE, edit);
        c.reveal({ScreenId::RUN_CONTROL, DestinationKind::FIELD, "###runctl_run_index"});
        step_ = Step::FOCUS_INDEX;
        break;
      }
      if (policy_rerun_ && !busy_ && !c.has_policy_override()) {
        UserEventArgs policy;
        policy.field = UserEventArgs::RunField::POLICY;
        policy.policy_plugins = std::vector<std::string>{"ALG-EDF-v1"};
        c.raise(E::EDIT_VALUE, policy);
        ready_frames_ = 0;
        break;
      }
      click(ui.report().setup_button_center);
      step_ = Step::LIVE;
      return capture("setup", c, ui);
    case Step::FOCUS_INDEX:
      if (state != S::READY || c.identity().run_index != 1 || !c.navigation || c.navigation->pending) break;
      if (c.navigation->to.kind != DestinationKind::FIELD) { fail("Run index field was not found"); break; }
      index_job_ = c.editor_screens().editor->last_validation()->input.job;
      ImGui::ActivateItemByID(ImGui::GetCurrentContext()->NavId);
      step_ = Step::TYPE_INDEX;
      break;
    case Step::TYPE_INDEX:
      if (!ImGui::GetActiveID()) break;
      ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
      ImGui::GetIO().AddKeyEvent(ImGuiKey_A, true);
      step_ = Step::COMMIT_INDEX;
      break;
    case Step::COMMIT_INDEX:
      ImGui::GetIO().AddKeyEvent(ImGuiKey_A, false);
      ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
      ImGui::GetIO().AddInputCharactersUTF8("0");
      ImGui::GetIO().AddKeyEvent(ImGuiKey_F5, true);
      step_ = Step::CHECK_INDEX;
      break;
    case Step::CHECK_INDEX:
      ImGui::GetIO().AddKeyEvent(ImGuiKey_F5, false);
      if (engine_alive(c.state())) { fail("F5 launched the previously validated run index"); break; }
      if (state != S::READY || c.identity().run_index != 0 || c.validating()) break;
      if (c.editor_screens().editor->last_validation()->input.job <= index_job_ ||
          c.editor_screens().editor->last_validation()->input.run_index != 0) {
        fail("Typed run index did not reach validation");
        break;
      }
      step_ = Step::START;
      break;
    case Step::LIVE:
      if (state == S::READY && frames_ - clicked_on_frame_ > 120) {
        fail("The Start run click did not start the engine");
        return capture("start_check", c, ui);
      }
      if (state != S::RUNNING) break;
      if (!default_pace_ && busy_ && c.display().speed_pm != 10000) c.set_speed(10000);
      if (vm.t_disp_us < (busy_ ? 20'000'000 : 2'000'000)) break;
      if (!shows(ui, "Simulation time") || !shows(ui, "Requested speed") || !shows(ui, "Actual speed")) {
        fail("Missing live pace"); break;
      }
      trace_ << "first_live_sample_s=" << std::chrono::duration<double>(Clock::now() - start_).count() << '\n';
      if (!default_pace_) c.set_speed(0);
      step_ = Step::COMPLETE;
      return capture("running", c, ui);
    case Step::COMPLETE:
      if (state != S::FINISHED) break;
      if (!shows(ui, "Completed") || !c.session().outcome()) { fail("Run did not complete OK"); break; }
      if (const auto* results = ImGui::FindWindowByName(ui.window_name(ScreenId::RESULTS).c_str());
          !results || !results->Active || results->Hidden || GImGui->NavWindow == nullptr ||
          GImGui->NavWindow->RootWindow != results->RootWindow) {
        if (++terminal_frames_ > 30) fail("The closed Results screen did not come to the front");
        break;
      }
      elapsed_ = std::chrono::duration<double>(Clock::now() - start_).count();
      hash_ = result_hash_hex(c.session().outcome()->result);
      std::ofstream(dir_ / "gui_hash.txt") << hash_;
      first_run_actions_ = actions_;
      trace_ << "first_run_actions=" << first_run_actions_ << " elapsed_s=" << elapsed_ << '\n';
      if (policy_rerun_) {
        folder_a_ = vm.run_folder;
        click(ui.report().change_policy_center);
        step_ = Step::PICK_POLICY;
      } else {
        if (busy_) {
          UserEventArgs pair_args;
          pair_args.path = partners_[1];
          pair_args.path2 = partners_[0];
          c.raise(E::OPEN_PAIR, pair_args);
        } else pair(c, 0);
        step_ = Step::PAIR;
      }
      return capture("completed", c, ui);
    case Step::PICK_POLICY: {
      if (state != S::READY || !c.choosing_policy()) break;
      const auto* panel = ImGui::FindWindowByName(ui.window_name(ScreenId::POLICY).c_str());
      if (!panel || !panel->Active || panel->Hidden) break;
      const auto selector = widget_center("##item", 1);
      if (!selector) break;
      click(selector);
      step_ = Step::SELECT_POLICY;
      clicked_on_frame_ = frames_;
      break;
    }
    case Step::SELECT_POLICY: {
      const auto* popup = ImGui::FindWindowByName("##Combo_00");
      if (popup && popup->Active && !popup->Hidden) {
        const auto items = c.editor_screens().editor->policy().items(editor::Slot::L2);
        const auto option = std::find_if(items.begin(), items.end(), [&](const auto& item) {
          return item.alg_id == (partners_[2].empty() || !policy_rerun_ ? "ALG-DM-v1" : partners_[2]);
        });
        if (option == items.end()) { fail("Dispatch policy absent from selector"); break; }
        const auto center = widget_center(editor_panels::item_label(*option));
        if (!center) break;
        click(*center);
        step_ = Step::CHECK_OVERRIDE;
        return capture("policy_selector", c, ui);
      } else if (frames_ - clicked_on_frame_ > 120) {
        fail("Dispatch policy selector did not open");
        return capture("selector_check", c, ui);
      }
      break;
    }
    case Step::CHECK_OVERRIDE:
      if (frames_ - clicked_on_frame_ < 4) break;
      if (state != S::READY || c.state() != S::READY || c.validating() || !c.has_policy_override() ||
          !c.policy_changed() || !GImGui->OpenPopupStack.empty()) {
        if (frames_ - clicked_on_frame_ > 600 && !c.validating()) {
          fail("Selected policy did not validate");
          return capture("selection_check", c, ui);
        }
        break;
      }
      if (c.dialog() || c.has_unsaved_edits() || !c.policy_changed() || !shows(ui, "Differs from A:")) {
        fail("The validated setup did not show a clean per-run policy override");
        break;
      }
      ready_frames_ = 0;
      if (!checked_clear_) {
        if (const auto center = ui.report().clear_override_center) {
          click(center);
          step_ = Step::CLEARED;
        } else if (auto* editor = ImGui::FindWindowByName(ui.window_name(ScreenId::POLICY).c_str())) {
          const auto viewport = editor->InnerRect.GetCenter();
          ImGui::GetIO().AddMousePosEvent(viewport.x, viewport.y);
          ImGui::GetIO().AddMouseWheelEvent(0.f, 3.f);
          break;
        }
      } else step_ = Step::START_B;
      return capture("override", c, ui);
    case Step::CLEARED:
      if (state != S::READY || c.state() != S::READY || c.validating() || c.has_policy_override()) break;
      if (c.policy_changed() != (policy_rerun_ && !busy_) || c.has_unsaved_edits()) {
        fail("Clearing the override did not restore the validated scenario policy");
        break;
      }
      c.reset_candidate();
      step_ = Step::RESET_TO_A;
      return capture("cleared", c, ui);
    case Step::RESET_TO_A:
      if (state != S::READY || c.validating() || !c.has_policy_override()) break;
      if (c.policy_changed() || c.identity().policy_name != "Static+EDF") { fail("Reset did not restore recorded A"); break; }
      checked_clear_ = true;
      step_ = Step::PICK_POLICY;
      break;
    case Step::START_B:
      if (c.dialog()) { fail("Unexpected dialog before rerun"); break; }
      if (state != S::READY || !c.policy_changed() || ++ready_frames_ < 10) break;
      click(ui.report().setup_button_center);
      step_ = Step::COMPLETE_B;
      break;
    case Step::COMPLETE_B:
      if (state == S::READY && frames_ - clicked_on_frame_ > 120) {
        fail("Second start button did not start the engine");
        return capture("second_start_check", c, ui);
      }
      if (state != S::FINISHED) break;
      std::ofstream(dir_ / "gui_hash_b.txt") << result_hash_hex(c.session().outcome()->result);
      step_ = Step::PAIRED_B;
      break;
    case Step::PAIRED_B: {
      if (state != S::COMPARE || !vm.compare || !vm.compare->report() || ++compare_frames_ < 16) break;
      const auto& r = *vm.compare->report();
      if (!r.verdict.policy_only || !r.verdict.crn || r.runs[0].policy_name != "Static+EDF" ||
          r.runs[1].policy_name != c.editor_screens().editor->identity().policy_name ||
          std::filesystem::path(std::u8string(r.runs[0].folder_path.begin(), r.runs[0].folder_path.end())) !=
              std::filesystem::path(std::u8string(folder_a_.begin(), folder_a_.end())) ||
          r.runs[0].scenario_id != r.runs[1].scenario_id || r.runs[0].master_seed != r.runs[1].master_seed ||
          r.runs[0].run_index != r.runs[1].run_index || r.runs[0].folder_path == r.runs[1].folder_path) {
        fail("Rerun comparison identity mismatch"); break;
      }
      trace_ << "comparison_elapsed_s=" << std::chrono::duration<double>(Clock::now() - start_).count() << '\n';
      if (ui.workspace() != Workspace::Compare) { fail("The guided pair did not open Compare"); break; }
      vm.compare->request(compare::Side::B, compare::CardAction::ShowFolder);
      step_ = Step::B_EXPLORER;
      return capture("compare", c, ui);
    }
    case Step::B_EXPLORER:
      if (!shows(ui, ("Explorer folder   " + c.candidate_folder()).c_str())) {
        fail("Explorer did not receive the recorded B folder"); break;
      }
      vm.compare->request(compare::Side::B, compare::CardAction::Files);
      step_ = Step::B_FILES;
      break;
    case Step::B_FILES:
      if (ui.report().evidence != Evidence::Candidate || !ui.screen_open(ScreenId::MANIFEST)) break;
      if (ui.report().source_folder != c.candidate_folder()) { fail("Candidate Files opened the wrong folder"); break; }
      c.open_screen(ScreenId::RESULTS);
      step_ = Step::B_RESULTS;
      break;
    case Step::B_RESULTS:
      if (!ui.screen_open(ScreenId::RESULTS)) break;
      if (ui.report().evidence != Evidence::Candidate || ui.report().source_folder != c.candidate_folder()) {
        fail("Candidate Results opened the wrong folder"); break;
      }
      c.raise(E::CLOSE, {});
      step_ = Step::RETURN_B;
      break;
    case Step::RETURN_B:
      if (state != S::FINISHED) break;
      if (ui.workspace() != Workspace::Results || ui.report().source_folder != vm.run_folder || vm.run_folder == folder_a_)
        fail("Closing the guided pair did not restore the completed B report");
      else { c.leave_trial(); step_ = Step::RETURN_A; }
      break;
    case Step::RETURN_A:
      if (state != S::FINISHED) break;
      if (ui.workspace() != Workspace::Results || ui.report().source_folder != folder_a_ ||
          c.choosing_policy() || !c.has_policy_override())
        fail("Leaving the paired trial did not return to the original baseline report");
      else finished_ = true;
      break;
    case Step::STANDARD_RERUN:
      if (state == S::FINISHED) {
        folder_a_ = vm.run_folder;
        click(ui.report().change_policy_center);
        step_ = Step::PICK_POLICY;
      }
      break;
    case Step::OPEN_SAVED_PAIR: {
      if (state != S::FINISHED) break;
      UserEventArgs a;
      a.path = partners_[3];
      a.path2 = partners_[0];
      c.raise(E::OPEN_PAIR, a);
      step_ = Step::SAVED_PAIR;
      break;
    }
    case Step::PAIR:
    case Step::SAVED_PAIR:
    case Step::UNPAIRED: {
      if (state != S::COMPARE || !vm.compare || !vm.compare->report()) break;
      if (!ui.report().submitted[static_cast<std::size_t>(ScreenId::COMPARE)]) break;
      const auto& r = *vm.compare->report();
      if (r.summary.empty() || !r.table_error.empty()) { fail("Missing summary rows"); break; }
      const bool paired = step_ != Step::UNPAIRED;
      const bool saved = step_ == Step::SAVED_PAIR;
      if ((saved || busy_) && !r.verdict.policy_only) { fail("Saved pair has differences outside the policy"); break; }
      if (r.verdict.crn != paired || (paired && r.runs[0].policy_name == r.runs[1].policy_name) ||
          (!paired && !r.targets.lines.empty())) { fail("Unexpected pairing"); break; }
      if (++compare_frames_ < 16) break;
      if (busy_) {
        c.raise(E::CLOSE, {});
        step_ = Step::STANDARD_RERUN;
        return capture("compare", c, ui);
      }
      if (paired) c.raise(E::CLOSE, {});
      step_ = saved ? Step::REFUSE : paired ? Step::OPEN_SAVED_PAIR : Step::TARGETS;
      return capture(saved ? "compare" : paired ? "compare_with" : "trajectories", c, ui);
    }
    case Step::REFUSE:
      if (state == S::FINISHED) { pair(c, 1); step_ = Step::REFUSED; }
      break;
    case Step::REFUSED:
      if (c.comparison_refusal().empty() || !shows(ui, "Cannot compare these runs")) break;
      if (!shows(ui, "B differs from A in seed (A: 1101; B: 1102).")) { fail("Missing seed difference"); break; }
      step_ = Step::TRAJECTORY;
      return capture("refused", c, ui);
    case Step::TRAJECTORY:
      c.dismiss_comparison_refusal();
      pair(c, 2);
      step_ = Step::UNPAIRED;
      break;
    case Step::TARGETS:
      if (auto tab = widget_center("###targets", 0, true)) {
        if (widget_center("###targets") || !widget_center("At a glance")) { fail("The unpaired target tab accepted selection"); break; }
        if (++blocked_tab_frames_ == 1) click(*tab);
        if (blocked_tab_frames_ >= 6) {
          c.raise(E::CLOSE, {});
          step_ = Step::RERUN;
          return capture("per_target_blocked", c, ui);
        }
      }
      break;
    case Step::RERUN: {
      if (state != S::FINISHED) break;
      c.set_speed(1000);
      UserEventArgs a;
      a.choice = UserEventArgs::StartChoice::OTHER_ROOT;
      a.path = utf8(dir_ / "stop");
      c.raise(E::RERUN_SAME, a);
      step_ = Step::PAUSE;
      break;
    }
    case Step::PAUSE:
      if (state == S::RUNNING && vm.t_disp_us > 300'000) { c.raise(E::PAUSE, {}); step_ = Step::CANCEL_PAUSED; }
      break;
    case Step::CANCEL_PAUSED:
      if (state != S::PAUSED || !shows(ui, "Paused")) break;
      c.raise(E::STOP, {});
      step_ = Step::RESUME;
      return capture("paused", c, ui);
    case Step::RESUME:
      if (!c.dialog()) break;
      if (c.dialog()->kind != DialogKind::STOP) { fail("Wrong confirmation"); break; }
      if (ui.report().stop_confirmation.empty()) break;
      if (ui.report().stop_confirmation != "Stop this run?\nStay paused\nStop run") fail("Wrong paused stop choices");
      trace_ << "paused confirmation\n" << ui.report().stop_confirmation << '\n';
      c.answer_dialog(false);
      c.raise(E::RESUME, {});
      step_ = Step::STOP;
      return {};
    case Step::STOP:
      if (state != S::RUNNING || !vm.head || vm.head->run_state != RunState::RUNNING) break;
      c.raise(E::STOP, {});
      step_ = Step::CONFIRM;
      return capture("resumed", c, ui);
    case Step::CONFIRM:
      if (!c.dialog()) break;
      if (c.dialog()->kind != DialogKind::STOP) { fail("Wrong confirmation"); break; }
      if (ui.report().stop_confirmation.empty()) break;
      if (ui.report().stop_confirmation != "Stop this run?\nKeep running\nStop run") fail("Wrong running stop choices");
      trace_ << "running confirmation\n" << ui.report().stop_confirmation << '\n';
      step_ = Step::APPLY_STOP;
      return {};
    case Step::APPLY_STOP:
      break;
    case Step::END:
      if (c.state() == S::FINALIZING) {
        if (shows(ui, "Run completed") || !shows(ui, "Saving results")) fail("Wrong finalization label");
        if (!captured_finalizing_) {
          captured_finalizing_ = true;
          return capture("finalizing", c, ui);
        }
      }
      if (state != S::ABORTED) break;
      if (!captured_finalizing_) { fail("Missing finalization frame"); break; }
      if (!shows(ui, "Stopped by user")) { fail("Wrong stop status"); break; }
      finished_ = true;
      return capture("stopped", c, ui);
  }
  return {};
}

}  // namespace

std::unique_ptr<sim::gui::IGuiScript> scene_accept(const std::filesystem::path& dir,
    std::array<std::string, 4> partners, bool default_pace, Clock::time_point launched, bool busy, bool policy_rerun) {
  return std::make_unique<Scenes>(dir, std::move(partners), default_pace, launched, busy, policy_rerun);
}

}  // namespace gtest
