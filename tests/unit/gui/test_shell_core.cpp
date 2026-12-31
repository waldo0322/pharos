// SPDX-License-Identifier: MIT
// The headless shell core with the demo services and the fake run: condition attributes and row actions of 13.3a.2,
// confirmation dialogs of 13.3.7, the overwrite flow, ignored input, the GuiParams apply moment of 13.3.1, the rerun
// verdict, and the exit rules, all through ShellCore exactly as the window shell drives it.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <thread>

#include "gui/model/demo_services.hpp"
#include "gui/model/shell_core.hpp"

using namespace sim::gui;

namespace {

using Answer = UserEventArgs::Answer;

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

  Rig() {
    GuiParams& g = editor.gui();
    g.dwell_ring_size = g.dwell_truth_ring_size = g.look_ring_size = g.det_ring_size = 1024;
    g.event_ring_size = g.eval_ring_size = g.truth_ring_size = 1024;
    core = std::make_unique<ShellCore>(clock, editor, launcher, replay, session);
  }
  void frame() {
    core->begin_frame(clock.now_us());
    core->end_frame();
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
  void raise(GuiEvent e, UserEventArgs a = {}) { core->raise(e, a); }
  void open_ready() {
    UserEventArgs a;
    a.path = "demo/a.toml";
    raise(GuiEvent::OPEN_SCENARIO, a);
    REQUIRE(until_state(GuiState::READY));
  }
};

}  // namespace

TEST_CASE("Start uses the newly validated run inputs after committing a typed edit", "[gui_shell][shell_core]") {
  Rig r;
  r.open_ready();
  Destination owner{ScreenId::RUN_CONTROL, DestinationKind::FIELD, "run.index"};
  r.core->typed_edit = TypedEdit{owner, {}};
  r.raise(GuiEvent::START);
  r.frame();
  CHECK(r.core->state() == GuiState::READY);
  REQUIRE(r.core->navigation);
  CHECK(r.core->navigation->to.path == "run.index");
  r.core->typed_edit = TypedEdit{owner, [&] {
    UserEventArgs args;
    args.field = UserEventArgs::RunField::RUN_INDEX;
    args.value = 37;
    r.raise(GuiEvent::EDIT_VALUE, args);
  }};
  r.raise(GuiEvent::START);
  r.frame();
  REQUIRE(r.core->state() == GuiState::EDIT);
  REQUIRE(r.until_state(GuiState::READY));
  r.raise(GuiEvent::START);
  REQUIRE(r.until([&] { return r.core->view().rs != nullptr; }));
  CHECK(r.core->view().rs->run_index == 37);
}

TEST_CASE("Successful feedback stays local and warning repeats are counted", "[gui_shell][shell_core]") {
  Rig r;
  r.core->set_status("Copied field.");
  CHECK(r.core->status_message().text == "Copied field.");
  REQUIRE(r.core->notices().empty());
  r.core->notice("Run folder could not be opened.");
  r.core->notice("Missing manifest.");
  r.core->notice("Run folder could not be opened.");
  REQUIRE(r.core->notices().size() == 2);
  CHECK(r.core->notices().back().count == 2);
  CHECK(r.core->notices().back().local_time.size() == 5);
  for (auto folder : {"a", "b", "c", "b"}) r.core->notice("Missing DONE", folder);
  const auto& latest = r.core->notices().back();
  CHECK(latest.count == 4);
  CHECK(latest.folders == std::vector<std::string>{"b", "c"});
}

TEST_CASE("ignored input is one status line; nothing else happens", "[gui_shell][shell_core]") {
  Rig r;
  r.raise(GuiEvent::START);
  r.frame();
  CHECK(r.core->state() == GuiState::EMPTY);
  REQUIRE_FALSE(r.core->notices().empty());
  CHECK(r.core->notices().back().text == "START ignored in EMPTY");
  REQUIRE_FALSE(r.core->history().empty());
  CHECK(r.core->history().back().outcome == StepOutcome::IGNORED);
}

TEST_CASE("open, validate, start, pause; Stop asks first and the answer is the row 22 / 23 condition",
          "[gui_shell][shell_core][REQ-GUI-009]") {
  Rig r;
  r.open_ready();
  CHECK(r.core->session_file().recent_files.front() == "demo/a.toml");  // row 2 action
  r.raise(GuiEvent::START);
  REQUIRE(r.until_state(GuiState::RUNNING));
  r.raise(GuiEvent::PAUSE);
  REQUIRE(r.until([&] { return r.core->view().head != nullptr && r.core->view().head->run_state == RunState::PAUSED; }));
  r.raise(GuiEvent::STOP);  // ASK: the dialog waits
  r.frame();
  REQUIRE(r.core->dialog().has_value());
  CHECK(r.core->dialog()->kind == DialogKind::STOP);
  r.raise(GuiEvent::RESUME);  // input waits while the dialog is open
  r.frame();
  CHECK(r.core->state() == GuiState::PAUSED);
  r.core->answer_dialog(false);  // cancel: row 23, the run goes on
  CHECK(r.core->state() == GuiState::PAUSED);
  CHECK(r.core->history().back().row == 23);
  r.raise(GuiEvent::STOP);
  r.frame();
  r.core->answer_dialog(true);
  CHECK(r.core->state() == GuiState::FINALIZING);
  REQUIRE(r.until_state(GuiState::ABORTED));
  REQUIRE(r.core->session().outcome() != nullptr);
  CHECK(r.core->session().outcome()->result.status == RunStatus::ABORT_USER);
  // the last snapshot stays on screen in ABORTED (13.2.0)
  CHECK(r.core->view().source == ViewSource::LIVE);
  CHECK(r.core->view().head->boundary == Boundary::END);
}

TEST_CASE("edit lock: editing input in an engine state is ignored (13.3.1, REQ-GUI-006)", "[gui_shell][shell_core]") {
  Rig r;
  r.open_ready();
  r.raise(GuiEvent::START);
  REQUIRE(r.until_state(GuiState::RUNNING));
  UserEventArgs e;
  e.key = "meta.title";
  e.text = "\"x\"";
  r.raise(GuiEvent::EDIT_VALUE, e);
  r.raise(GuiEvent::SAVE);
  UserEventArgs open;
  open.path = "demo/b.toml";
  r.raise(GuiEvent::OPEN_SCENARIO, open);
  r.frame();
  CHECK(r.core->state() == GuiState::RUNNING);
  CHECK_FALSE(r.editor.has_unsaved_edits());
  CHECK(r.core->file_path() == "demo/a.toml");
  UserEventArgs yes;
  yes.confirm = Answer::YES;
  r.raise(GuiEvent::STOP, yes);
  REQUIRE(r.until_state(GuiState::ABORTED));
}

TEST_CASE("same seed and run index again: START_FOLDER_EXISTS, the overwrite question, then the run",
          "[gui_shell][shell_core][REQ-GUI-038]") {
  Rig r;
  r.open_ready();
  r.core->set_speed(0);  // after the open: the apply moment of 13.3.1 seeds the speed from GuiParams::pacing_speed_permille
  r.raise(GuiEvent::START);
  REQUIRE(r.until_state(GuiState::FINISHED));
  r.raise(GuiEvent::BACK_TO_EDIT);
  REQUIRE(r.until_state(GuiState::READY));
  r.raise(GuiEvent::START);
  REQUIRE(r.until([&] { return r.core->dialog().has_value(); }));
  CHECK(r.core->state() == GuiState::READY);  // row 16
  CHECK(r.core->dialog()->kind == DialogKind::OVERWRITE);
  r.core->answer_dialog(false);  // cancel: nothing happens
  CHECK(r.core->state() == GuiState::READY);
  r.raise(GuiEvent::START);
  REQUIRE(r.until([&] { return r.core->dialog().has_value(); }));
  r.core->answer_dialog(true, UserEventArgs::StartChoice::OVERWRITE);
  CHECK(r.core->state() == GuiState::STARTING);
  REQUIRE(r.until_state(GuiState::FINISHED));
}

TEST_CASE("RERUN_SAME asks overwrite / other root before the event and compares the result hashes",
          "[gui_shell][shell_core][REQ-GUI-040]") {
  Rig r;
  r.open_ready();
  r.core->set_speed(0);  // after the open: the apply moment of 13.3.1 seeds the speed from GuiParams::pacing_speed_permille
  r.raise(GuiEvent::START);
  REQUIRE(r.until_state(GuiState::FINISHED));
  r.raise(GuiEvent::RERUN_SAME);
  r.frame();
  REQUIRE(r.core->dialog().has_value());
  CHECK(r.core->state() == GuiState::FINISHED);  // the question comes before the event (13.3a.2)
  REQUIRE(r.core->view().head != nullptr);
  r.core->answer_dialog(true, UserEventArgs::StartChoice::OTHER_ROOT, "out-other");
  CHECK(r.core->state() == GuiState::STARTING);
  // The rest of this frame may still draw after answering the confirmation.
  CHECK(r.core->view().state == GuiState::STARTING);
  CHECK(r.core->view().head == nullptr);
  CHECK(r.core->view().tracks.empty());
  REQUIRE(r.until_state(GuiState::FINISHED));
  REQUIRE(r.core->rerun().has_value());
  CHECK(r.core->rerun()->finished);
  CHECK(r.core->rerun()->same());  // the fake run is deterministic in (M, rho)
}

TEST_CASE("13.3.1: display constants are applied at the first passed validation after an open, once",
          "[gui_shell][shell_core]") {
  Rig r;
  r.editor.gui().truth_show = true;
  r.editor.gui().pacing_speed_permille = 5000;
  r.open_ready();
  CHECK(r.core->display().truth_shown);
  CHECK(r.core->display().speed_pm == 5000);
  CHECK(r.core->display().gui_epoch == 1);
  r.core->set_truth_shown(false);  // a user choice stays until the next apply moment
  UserEventArgs seed;
  seed.field = UserEventArgs::RunField::SEED;
  seed.value = 42;
  r.raise(GuiEvent::EDIT_VALUE, seed);  // row 10, no dirty
  REQUIRE(r.until_state(GuiState::READY));  // VALIDATION_DONE(valid, saved) -> READY (TV-GUI-005 Q8 end)
  CHECK_FALSE(r.core->display().truth_shown);
  CHECK(r.core->display().gui_epoch == 1);
  CHECK(r.core->identity().master_seed == 42);
}

TEST_CASE("unsaved edits: CLOSE and NEW ask; cancel keeps the document", "[gui_shell][shell_core]") {
  Rig r;
  r.raise(GuiEvent::NEW);
  REQUIRE(r.until([&] { return r.core->state() == GuiState::EDIT && r.editor.has_unsaved_edits(); }));
  r.raise(GuiEvent::CLOSE);
  r.frame();
  REQUIRE(r.core->dialog().has_value());
  CHECK(r.core->dialog()->kind == DialogKind::DISCARD_EDITS);
  r.core->answer_dialog(false);  // row 34 with the cancelled condition
  CHECK(r.core->state() == GuiState::EDIT);
  UserEventArgs open;
  open.path = "demo/c.toml";
  r.raise(GuiEvent::OPEN_SCENARIO, open);
  r.frame();
  REQUIRE(r.core->dialog().has_value());
  r.core->answer_dialog(true);  // discard and open
  REQUIRE(r.until_state(GuiState::READY));
  CHECK(r.core->file_path() == "demo/c.toml");
}

TEST_CASE("open failure: S0 messages in a dialog, the state does not change", "[gui_shell][shell_core]") {
  Rig r;
  UserEventArgs open;
  open.path = "demo/broken.bad";
  r.raise(GuiEvent::OPEN_SCENARIO, open);
  r.frame();
  CHECK(r.core->state() == GuiState::EMPTY);
  REQUIRE(r.core->dialog().has_value());
  CHECK(r.core->dialog()->kind == DialogKind::OPEN_FAILED);
  CHECK_FALSE(r.core->dialog()->messages.empty());
  r.core->answer_dialog(false);
  CHECK_FALSE(r.core->dialog().has_value());
}

TEST_CASE("exit while running: ask, stop, quit after FINALIZED and the join", "[gui_shell][shell_core]") {
  Rig r;
  r.open_ready();
  r.raise(GuiEvent::START);
  REQUIRE(r.until_state(GuiState::RUNNING));
  r.core->request_exit();
  REQUIRE(r.core->dialog().has_value());
  CHECK(r.core->dialog()->kind == DialogKind::EXIT_RUNNING);
  r.core->answer_dialog(true);
  CHECK(r.core->exiting());
  CHECK(r.core->state() == GuiState::FINALIZING);
  CHECK_FALSE(r.core->quit());
  REQUIRE(r.until([&] { return r.core->quit(); }));
  CHECK(r.core->state() == GuiState::ABORTED);
  CHECK(r.core->session().joined());
}

TEST_CASE("exit in STARTING: the confirmed STOP follows START_OK", "[gui_shell][shell_core]") {
  Rig r;
  r.open_ready();
  r.raise(GuiEvent::START);
  r.frame();  // START applied at the end of this frame: STARTING
  REQUIRE(r.core->state() == GuiState::STARTING);
  r.core->request_exit();
  r.core->answer_dialog(true);
  REQUIRE(r.until([&] { return r.core->quit(); }));
  CHECK(r.core->state() == GuiState::ABORTED);
  REQUIRE(r.core->session().outcome() != nullptr);
  CHECK(r.core->session().outcome()->result.status == RunStatus::ABORT_USER);
}

TEST_CASE("selection retains focus in the investigation and FINISHED opens Results", "[gui_shell][shell_core]") {
  Rig r;
  r.core->set_selection({3}, {});
  std::vector<ScreenId> req = r.core->take_open_requests();
  CHECK(req.empty());
  CHECK(r.core->display().selection.has_track(3));
  r.open_ready();
  r.core->set_speed(0);
  r.raise(GuiEvent::START);
  REQUIRE(r.until_state(GuiState::FINISHED));
  req = r.core->take_open_requests();
  CHECK(std::find(req.begin(), req.end(), ScreenId::RESULTS) != req.end());
  r.core->copy_text("0.000123");
  CHECK(r.core->take_clipboard() == "0.000123");
  CHECK_FALSE(r.core->take_clipboard().has_value());
}

TEST_CASE("an unverified saved report cannot replace or launch the open scenario", "[gui_shell][shell_core]") {
  Rig r;
  r.open_ready();
  r.raise(GuiEvent::EDIT_VALUE, {});
  r.frame();
  REQUIRE(r.core->has_unsaved_edits());
  const auto source = r.core->file_path();
  r.core->change_policy_for_comparison("unavailable-report");
  CHECK_FALSE(r.core->choosing_policy());
  CHECK(r.core->file_path() == source);
  CHECK(r.core->has_unsaved_edits());
  CHECK_FALSE(r.core->session().active());
}
