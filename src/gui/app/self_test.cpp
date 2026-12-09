// SPDX-License-Identifier: MIT
#include "gui/app/self_test.hpp"

#include <algorithm>
#include <cstdio>
#include <set>

#include "imgui.h"

namespace sim::gui {

namespace {

constexpr int kPhaseFrameLimit = 1800;  // 30 s at 60 Hz per phase
using Answer = UserEventArgs::Answer;

bool check(bool ok, const std::string& what, int* failures) {
  std::printf("  [%s] %s\n", ok ? "pass" : "FAIL", what.c_str());
  if (!ok) ++*failures;
  return ok;
}

std::size_t count_steps(const ShellCore& core, GuiEvent e) {
  const auto& h = core.history();
  return static_cast<std::size_t>(std::count_if(h.begin(), h.end(), [e](const FsmStep& s) {
    return s.event == e && s.outcome == StepOutcome::TRANSITION;
  }));
}

}  // namespace

void SelfTest::go(Phase p) {
  phase_ = p;
  phase_frame_ = 0;
}

void SelfTest::fail(const std::string& why) {
  if (failed_) return;
  failed_ = true;
  failure_ = why;
}

SelfTest::RunEnd SelfTest::snapshot_run_end(const ShellCore& core) const {
  RunEnd r;
  r.seen = true;
  const EngineSession& ses = core.session();
  if (const RunOutcome* o = ses.outcome()) {
    r.status = o->result.status;
    r.perf_entries = o->perf.size();
  }
  r.consumed = ses.consumed();
  r.checksum_errors = ses.checksum_errors();
  r.seq_decreases = ses.seq_decreases();
  const Snapshot* sn = ses.snapshot();
  if (sn == nullptr) return r;
  const SnapshotHeader& h = sn->head;
  r.end_snapshot = h.boundary == Boundary::END && h.run_state == RunState::FINALIZING;
  if (r.status == RunStatus::ABORT_USER) {
    r.stop_ok = h.stop.has_value() && !h.stop->code.has_value() && h.stop->rule == "STOP_USER" &&
                h.stop->message.rfind("STOP_USER: step=", 0) == 0;
  } else {
    r.stop_ok = !h.stop.has_value();
  }
  r.snapshot_error = check_snapshot(*sn);
  r.snapshot_valid = r.snapshot_error.empty();
  r.stores_ok = true;
  for (std::size_t q = 0; q < kRingCount; ++q) {
    const RecordStore& st = ses.stores().rings[q];
    r.stores_ok = r.stores_ok && sn->ring_head[q] == st.received() + st.missed();
  }
  return r;
}

void SelfTest::before_draw(ShellCore& core) {
  ++frame_;
  ++phase_frame_;
  if (failed_ || phase_ == Phase::DONE) return;
  if (phase_frame_ > kPhaseFrameLimit) {
    fail("phase " + std::to_string(static_cast<int>(phase_)) + " timed out in state " + std::string(to_token(core.state())));
    return;
  }
  const GuiState s = core.state();
  UserEventArgs yes;
  yes.confirm = Answer::YES;
  switch (phase_) {
    case Phase::OPEN:
    case Phase::OPEN2:
      if (s == GuiState::EMPTY) {
        UserEventArgs a;
        a.path = "demo/\uD55C\uAE00/scn_fake_demo.toml";
        core.raise(GuiEvent::OPEN_SCENARIO, a);
        go(phase_ == Phase::OPEN ? Phase::WAIT_READY : Phase::WAIT_READY2);
      }
      break;
    case Phase::WAIT_READY:
    case Phase::WAIT_READY2:
      if (s == GuiState::READY) {
        core.raise(GuiEvent::START, {});
        go(phase_ == Phase::WAIT_READY ? Phase::WAIT_RUNNING : Phase::WAIT_DIALOG);
      }
      break;
    case Phase::WAIT_RUNNING:
      if (s == GuiState::RUNNING) {
        core.set_speed(10000);  // x10
        go(Phase::RUN_A);
      }
      break;
    case Phase::RUN_A:
      if (phase_frame_ >= 30) {
        core.raise(GuiEvent::PAUSE, {});
        go(Phase::WAIT_PAUSED);
      }
      break;
    case Phase::WAIT_PAUSED:
      if (s == GuiState::PAUSED && core.view().head != nullptr && core.view().head->run_state == RunState::PAUSED) {
        paused_t_disp_.push_back(core.view().t_disp_us);
        if (paused_t_disp_.size() >= 10) {
          steps_reached_ = count_steps(core, GuiEvent::STEP_REACHED);
          core.raise(GuiEvent::STEP_EVENT, {});
          go(Phase::STEP_EVENT);
        }
      }
      break;
    case Phase::STEP_EVENT:
      if (s == GuiState::PAUSED && count_steps(core, GuiEvent::STEP_REACHED) > steps_reached_) {
        UserEventArgs look;
        look.filter = StepFilter::ANY;
        core.raise(GuiEvent::STEP_LOOK, look);
        go(Phase::STEP_LOOK);
      }
      break;
    case Phase::STEP_LOOK:
      if (s == GuiState::PAUSED && count_steps(core, GuiEvent::STEP_REACHED) >= steps_reached_ + 2) go(Phase::SELECT);
      break;
    case Phase::SELECT:
      core.open_screen(ScreenId::B_SCOPE);
      core.set_selection({1}, {});
      core.set_truth_shown(true);
      core.raise(GuiEvent::RESUME, {});
      go(Phase::WAIT_RESUMED);
      break;
    case Phase::WAIT_RESUMED:
      if (s == GuiState::RUNNING && phase_frame_ >= 40) go(Phase::CAPTURE);
      break;
    case Phase::CAPTURE:
      break;  // after_draw asks for the capture
    case Phase::STOP:
      core.raise(GuiEvent::STOP, yes);  // a confirmed Stop (the script answers the dialog, 13.3b.9 confirm)
      go(Phase::WAIT_ABORTED);
      break;
    case Phase::WAIT_ABORTED:
      if (s == GuiState::ABORTED) {
        stopped_ = snapshot_run_end(core);
        go(Phase::CLOSE);
      }
      break;
    case Phase::CLOSE:
      core.raise(GuiEvent::CLOSE, yes);
      go(Phase::OPEN2);
      break;
    case Phase::WAIT_DIALOG:  // the same (M, rho) again: START_FOLDER_EXISTS, row 16 opens the overwrite question
      if (s == GuiState::READY && core.dialog() && core.dialog()->kind == DialogKind::OVERWRITE) {
        core.set_speed(0);  // maximum speed to SCENARIO_END
        core.answer_dialog(true, UserEventArgs::StartChoice::OVERWRITE);
        go(Phase::WAIT_FINISHED);
      }
      break;
    case Phase::WAIT_FINISHED:
      if (s == GuiState::FINISHED) {
        finished_ = snapshot_run_end(core);
        core.request_exit();
        exit_requested_ = true;
        go(Phase::EXIT);
      }
      break;
    case Phase::EXIT:
      if (core.quit()) go(Phase::DONE);
      break;
    case Phase::DONE:
      break;
  }
}

bool SelfTest::after_draw(ShellCore& core, const ShellUi& ui, ImFont* font) {
  const ShellUi::FrameReport& r = ui.report();
  if (phase_ == Phase::OPEN2 && !core.session().snapshot())
    fail("The capture hook needs the terminal snapshot in the frame that requests Close.");
  if (core.display().truth_shown && r.truth_badges > 0) truth_badge_ = true;
  if (phase_ == Phase::WAIT_READY && font != nullptr) {
    // Draw the opened path in the hidden window, then inspect the glyphs used at this size.
    ImGui::GetForegroundDrawList()->AddText(ImGui::GetMainViewport()->Pos, IM_COL32_WHITE, core.file_path().c_str());
    ImFontBaked* baked = ImGui::GetFontBaked();
    hangul_drawn_ = baked->IsGlyphLoaded(0xD55C) && baked->IsGlyphLoaded(0xAE00) &&
                    baked->FindGlyphNoFallback(0xD55C) && baked->FindGlyphNoFallback(0xAE00);
  }
  if (phase_ == Phase::CAPTURE && phase_frame_ >= 3) {
    running_frame_ = r;
    running_frame_state_ = core.state();
    return true;
  }
  return false;
}

void SelfTest::captured(const std::string& error) {
  png_error_ = error;
  go(Phase::STOP);
}

int SelfTest::report(const ShellCore& core, const ShellUi& ui, bool window_never_shown, bool session_first_run_ok,
                     const std::string& session_detail) {
  int failures = 0;
  std::printf("GUI_SHELL_SELF_TEST frames=%d\n", frame_);
  check(window_never_shown, "the window was never shown and never took the foreground", &failures);
  check(session_first_run_ok, "first run without session.toml: defaults written and read back (" +
                                  session_detail + ")", &failures);
  check(!failed_, failed_ ? "script: " + failure_ : "script ran to the end", &failures);

  // State sequence (13.3a): every state change of the run, in order.
  std::vector<GuiState> seq{GuiState::EMPTY};
  for (const FsmStep& s : core.history()) {
    if (s.outcome == StepOutcome::TRANSITION && s.to != seq.back()) seq.push_back(s.to);
  }
  using S = GuiState;
  const std::vector<GuiState> want{S::EMPTY,    S::EDIT,     S::READY,    S::STARTING, S::RUNNING,  S::PAUSED,
                                   S::STEPPING, S::PAUSED,   S::STEPPING, S::PAUSED,   S::RUNNING,  S::FINALIZING,
                                   S::ABORTED,  S::EMPTY,    S::EDIT,     S::READY,    S::STARTING, S::READY,
                                   S::STARTING, S::RUNNING,  S::FINALIZING, S::FINISHED};
  std::string seq_text;
  for (GuiState g : seq) seq_text += std::string(to_token(g)) + " ";
  check(seq == want, "state sequence: " + seq_text, &failures);
  const auto& h = core.history();
  check(std::any_of(h.begin(), h.end(), [](const FsmStep& s) { return s.row == 16; }) &&
            std::any_of(h.begin(), h.end(), [](const FsmStep& s) { return s.row == 24 || s.row == 36; }),
        "START_FOLDER_EXISTS (row 16), overwrite, and SCENARIO_END (row 24/36) were taken", &failures);

  // Screens (13.2.0).
  const ShellUi::FrameReport& f = running_frame_;
  const auto at = [](ScreenId id) { return static_cast<std::size_t>(id); };
  std::set<unsigned> nodes;
  bool visible_ok = running_frame_state_ == GuiState::RUNNING && f.workspace == Workspace::Run;
  for (ScreenId id : {ScreenId::GANTT, ScreenId::B_SCOPE, ScreenId::TRACKS, ScreenId::TARGET_DETAIL}) {
    visible_ok = visible_ok && f.visible[at(id)] && f.docked[at(id)];
    nodes.insert(f.dock_node[at(id)]);
  }
  check(visible_ok && nodes.size() == 4 && !nodes.contains(0) && !f.submitted[at(ScreenId::SETTINGS)],
        "Run shows four distinct visible regions, including the requested B-scope and selection details", &failures);
  check(truth_badge_ && !f.status_bar, "Analyst evidence is marked on its observation and the global status strip is absent",
        &failures);

  // Strings (13.5.3).
  const Strings& s = core.strings();
  bool titles_ok = true;
  for (const ScreenInfo& info : screen_table()) {
    titles_ok = titles_ok && std::string_view(s.tr(info.title_key)) != info.title_key;
  }
  check(titles_ok, "every screen title resolves in the English table", &failures);
  check(hangul_drawn_, "the Hangul path uses rasterised glyphs from the merged screen font", &failures);

  // Engine hand-over (13.3b).
  const bool held = !paused_t_disp_.empty() &&
                    std::all_of(paused_t_disp_.begin(), paused_t_disp_.end(),
                                [this](std::int64_t t) { return t == paused_t_disp_.front(); });
  check(held, "PAUSED: t_disp is held at t_hold over " + std::to_string(paused_t_disp_.size()) + " frames", &failures);
  check(steps_reached_ + 2 <= count_steps(core, GuiEvent::STEP_REACHED),
        "STEP_EVENT and STEP_LOOK each raised STEP_REACHED (step_done_seq)", &failures);
  for (const RunEnd* r : {&stopped_, &finished_}) {
    const bool stop = r == &stopped_;
    const std::string name = stop ? "stopped run" : "finished run";
    check(r->seen && r->status == (stop ? RunStatus::ABORT_USER : RunStatus::OK) && r->end_snapshot && r->stop_ok,
          name + ": status " + std::string(to_token(r->status)) + ", last snapshot END / FINALIZING" +
              (stop ? " with stop {code null, rule STOP_USER}" : " without stop"),
          &failures);
    check(r->snapshot_valid, name + ": last snapshot passes check_snapshot " + r->snapshot_error, &failures);
    check(r->stores_ok, name + ": every ring has ring_head = received + missed (REQ-GUI-027)", &failures);
    check(r->checksum_errors == 0 && r->seq_decreases == 0 && r->consumed >= 3,
          name + ": " + std::to_string(r->consumed) + " snapshots consumed, 0 checksum errors, 0 sequence decreases",
          &failures);
    check(r->perf_entries == 4, name + ": perf() gave the four pacing entries of env.perf (13.3b.2)", &failures);
  }
  check(png_error_.empty(), "frame written to the PNG file " + png_error_, &failures);
  check(exit_requested_ && core.quit(), "exit in FINISHED quits after the engine join (13.3a.2 exit rules)", &failures);
  std::printf("RESULT %s\n", failures == 0 ? "PASS" : "FAIL");
  std::fflush(stdout);
  return failures == 0 ? 0 : 4;
}

}  // namespace sim::gui
