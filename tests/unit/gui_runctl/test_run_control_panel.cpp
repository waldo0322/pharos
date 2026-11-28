// SPDX-License-Identifier: MIT
// The RUN-CONTROL screen against the real shell core: the facts it gathers from PanelContext (view model and the
// ShellCore behind ShellActions), session.out_root, and the Dear ImGui screen drawn headless (no window, no renderer)
// in every state a fake run passes through, in English, with Ctrl+C copying the result hash.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <thread>

#include <imgui.h>

#include "gui/model/demo_services.hpp"
#include "gui/model/shell_core.hpp"
#include "gui/panels/runctl/run_control_panel.hpp"
#include "gui/panels/runctl/run_control_source.hpp"

using namespace sim::gui;
using namespace sim::gui::runctl;

namespace {

using Answer = UserEventArgs::Answer;
using Choice = UserEventArgs::StartChoice;

struct ImGuiScope {
  ImGuiScope() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(520.0f, 1400.0f);
    io.DeltaTime = 1.0f / 60.0f;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.Fonts->AddFontDefault();
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);  // no renderer: build the atlas once (legacy backend path)
  }
  ~ImGuiScope() { ImGui::DestroyContext(); }
  ImGuiScope(const ImGuiScope&) = delete;
  ImGuiScope& operator=(const ImGuiScope&) = delete;
};

struct Rig {
  SteadyWallClock clock;
  DemoEditor editor{0};
  FakeLauncher launcher{[] {
    FakeRunConfig c;
    c.n_targets = 4;
    c.t_end_us = 3'000'000;
    return c;
  }()};
  NoReplay replay;
  Session session;
  std::unique_ptr<ShellCore> core;
  std::unique_ptr<Panel> panel = panels::make_run_control_panel();
  int truth_frames = 0;
  int frames = 0;

  Rig() {
    GuiParams& g = editor.gui();
    g.dwell_ring_size = g.dwell_truth_ring_size = g.look_ring_size = g.det_ring_size = 1024;
    g.event_ring_size = g.eval_ring_size = g.truth_ring_size = 1024;
    core = std::make_unique<ShellCore>(clock, editor, launcher, replay, session);
  }
  PanelContext ctx() { return PanelContext{core->view(), core->strings(), *core, ScreenId::RUN_CONTROL, 1.0f, false}; }
  void frame() {
    core->begin_frame(clock.now_us());
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    if (ImGui::Begin("Run control###RUN-CONTROL", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
      PanelContext c = ctx();
      panel->draw(c);
      if (c.truth_drawn) ++truth_frames;
    }
    ImGui::End();
    ImGui::Render();
    core->end_frame();
    ++frames;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  bool until(const std::function<bool()>& cond, int limit = 20000) {
    for (int i = 0; i < limit; ++i) {
      frame();
      if (cond()) return true;
    }
    return false;
  }
  bool until_state(GuiState s) { return until([&] { return core->state() == s; }); }
};

struct Recorder final : ShellActions {
  void raise(GuiEvent, const UserEventArgs&) override {}
  void set_speed(std::int64_t) override {}
  void set_truth_shown(bool) override {}
  void set_selection(std::vector<sim::TrackId>, std::vector<std::int64_t>) override {}
  void open_screen(ScreenId) override {}
  void copy_text(std::string) override {}
};

}  // namespace

TEST_CASE("facts from the shell: identity, output root, speed, result, existing-folder question",
          "[gui_runctl][source]") {
  ImGuiScope im;
  Rig r;
  r.frame();
  RunControlFacts f = gather_facts(r.ctx());
  CHECK(f.state == GuiState::EMPTY);
  CHECK(f.scenario_id.empty());
  CHECK(f.out_root == "out");  // session.out_root default (13.6.2)
  CHECK(f.speed_pm == 1000);
  CHECK_FALSE(f.result.has_value());

  UserEventArgs open;
  open.path = "demo/a.toml";
  r.core->raise(GuiEvent::OPEN_SCENARIO, open);
  REQUIRE(r.until_state(GuiState::READY));
  f = gather_facts(r.ctx());
  CHECK(f.scenario_id == "SCN-FAKE-DEMO");
  CHECK(f.master_seed == 20261023);
  CHECK(f.config_hash.empty());  // the demo editor records no H_cfg
  CHECK(set_out_root(r.ctx(), "D:/runs"));
  CHECK(r.core->session_file().out_root == "D:/runs");
  CHECK(r.core->take_session_changed());  // session.toml is written again
  CHECK_FALSE(set_out_root(r.ctx(), ""));
  r.core->set_speed(10000);  // x10: the 3 s run takes 0.3 s, so RUNNING lasts several frames
  r.frame();                 // the facts are those of the frame's view model (ViewModel::run)
  CHECK(gather_facts(r.ctx()).out_root == "D:/runs");
  CHECK(gather_facts(r.ctx()).speed_pm == 10000);

  r.core->raise(GuiEvent::START, {});
  REQUIRE(r.until_state(GuiState::RUNNING));
  CHECK_FALSE(set_out_root(r.ctx(), "E:/x"));  // 13.3.1: not while a run exists
  CHECK(r.core->session_file().out_root == "D:/runs");
  f = gather_facts(r.ctx());
  CHECK(f.head != nullptr);
  CHECK(f.t_end_us == 3'000'000);
  REQUIRE(r.until_state(GuiState::FINISHED));
  f = gather_facts(r.ctx());
  REQUIRE(f.result.has_value());
  CHECK(f.result->status == RunStatus::OK);
  CHECK(f.result->run_id == "SCN-FAKE-DEMO/s20261023-r00000");
  CHECK(f.result->hash_hex.size() == 64);
  CHECK(f.consumed > 0);

  // the same (M, rho) again: the fake launcher reports OUTPUT_EXISTS, the shell asks (13.3a.2)
  r.core->raise(GuiEvent::BACK_TO_EDIT, {});
  REQUIRE(r.until_state(GuiState::READY));
  r.core->raise(GuiEvent::START, {});
  REQUIRE(r.until([&] { return r.core->dialog().has_value(); }));
  CHECK(r.core->state() == GuiState::READY);
  f = gather_facts(r.ctx());
  CHECK(f.folder_question);
  CHECK(f.question_choice == Choice::NONE);
  REQUIRE(f.result.has_value());
  CHECK(f.result->status == RunStatus::REJECTED);
  CHECK(f.result->reject == RejectRule::OUTPUT_EXISTS);
  const ScreenText t = screen_text(f, RunClock{}, r.core->strings());
  CHECK(t.question.has_value());
  r.core->answer_dialog(false);
  r.frame();
  CHECK_FALSE(gather_facts(r.ctx()).folder_question);

  // a view model without the shell's facts (ViewModel::run) and another ShellActions: only the snapshot part, and
  // the output root cannot change
  Recorder rec;
  ViewModel bare = r.core->view();
  bare.run = nullptr;
  const PanelContext plain{bare, r.core->strings(), rec, ScreenId::RUN_CONTROL, 1.0f, false};
  f = gather_facts(plain);
  CHECK(f.state == GuiState::READY);
  CHECK(f.out_root.empty());
  CHECK_FALSE(f.result.has_value());
  CHECK_FALSE(set_out_root(plain, "D:/x"));
}

TEST_CASE("the screen drawn headless through a run: start, pause, step, finish, rerun, stop; Ctrl+C",
          "[gui_runctl][panel][REQ-GUI-040]") {
  ImGuiScope im;
  Rig r;
  for (int i = 0; i < 3; ++i) r.frame();  // EMPTY
  UserEventArgs open;
  open.path = "demo/a.toml";
  r.core->raise(GuiEvent::OPEN_SCENARIO, open);
  REQUIRE(r.until_state(GuiState::READY));
  r.core->raise(GuiEvent::START, {});
  REQUIRE(r.until_state(GuiState::RUNNING));
  r.core->raise(GuiEvent::PAUSE, {});
  REQUIRE(r.until([&] { return r.core->view().head != nullptr && r.core->view().head->run_state == RunState::PAUSED; }));
  UserEventArgs look;
  look.filter = StepFilter::ANY;
  r.core->raise(GuiEvent::STEP_LOOK, look);
  r.frame();
  REQUIRE(r.until_state(GuiState::PAUSED));
  for (int i = 0; i < 3; ++i) r.frame();
  r.core->set_speed(0);
  r.core->raise(GuiEvent::RESUME, {});
  REQUIRE(r.until_state(GuiState::FINISHED));
  for (int i = 0; i < 3; ++i) r.frame();

  // A shortcut requires an explicitly selected field.
  const std::string hash = result_hash_hex(r.core->session().outcome()->result);
  PanelContext c = r.ctx();
  CHECK_FALSE(r.panel->on_shortcut(PanelShortcut::COPY, c));
  CHECK_FALSE(r.core->take_clipboard().has_value());
  CHECK_FALSE(r.panel->on_shortcut(PanelShortcut::FIT, c));

  // RERUN_SAME with overwrite: the verdict "same" on screen (REQ-GUI-040)
  UserEventArgs rerun;
  rerun.choice = Choice::OVERWRITE;
  r.core->set_speed(10000);
  r.core->raise(GuiEvent::RERUN_SAME, rerun);
  REQUIRE(r.until_state(GuiState::RUNNING));
  REQUIRE(r.until_state(GuiState::FINISHED));
  r.frame();
  const ScreenText t = screen_text(gather_facts(r.ctx()), RunClock{}, r.core->strings());
  CHECK(exact_of(t, Field::RERUN_VERDICT) == "same");
  CHECK(exact_of(t, Field::RERUN_NEW) == hash);

  // next seed, start, stop (confirmed): ABORTED with run.stop on screen
  r.core->raise(GuiEvent::NEXT_SEED, {});
  REQUIRE(r.until_state(GuiState::READY));
  r.core->set_speed(1000);
  r.core->raise(GuiEvent::START, {});
  REQUIRE(r.until_state(GuiState::RUNNING));
  for (int i = 0; i < 20; ++i) r.frame();
  UserEventArgs stop;
  stop.confirm = Answer::YES;
  r.core->raise(GuiEvent::STOP, stop);
  REQUIRE(r.until_state(GuiState::ABORTED));
  r.frame();
  const ScreenText a = screen_text(gather_facts(r.ctx()), RunClock{}, r.core->strings());
  CHECK(exact_of(a, Field::STATUS) == "ABORT_USER");
  CHECK(exact_of(a, Field::STOP).rfind("STOP_USER", 0) == 0);
  CHECK(exact_of(a, Field::SEED) == "20261024");
  CHECK(r.truth_frames == 0);  // RUN-CONTROL draws no truth element (13.3.2)
  CHECK(r.frames > 0);
}

TEST_CASE("Steps require an acknowledged pause and a selected-track boundary requires a current track", "[gui_runctl]") {
  ViewModel vm;
  SnapshotHeader head;
  vm.head = &head;
  vm.state = GuiState::PAUSED;
  head.run_state = RunState::RUNNING;
  CHECK_FALSE(step_ready(vm));
  head.run_state = RunState::PAUSED;
  CHECK(step_ready(vm));
  vm.state = GuiState::STEPPING;
  CHECK_FALSE(step_ready(vm));
  TrackRow track;
  track.id = 7;
  vm.tracks = {&track, 1};
  Selection selection;
  vm.selection = &selection;
  selection.tracks = {7};
  CHECK(step_track_available(vm));
  selection.tracks = {8};
  CHECK_FALSE(step_track_available(vm));
  selection.tracks = {7, 8};
  CHECK_FALSE(step_track_available(vm));
}
