// SPDX-License-Identifier: MIT
// Pilot self-test of the application shell: a fixed sequence of user events through ShellCore with the fake run source
// (open, validate, start, x10, pause, step event, step look, select, truth, resume, capture a frame, stop,
// close, open again, start into an existing folder, overwrite, maximum speed to SCENARIO_END, exit), then machine
// checks of the state sequence, the screens, the snapshots, the record stores, the strings and the session file.
// It stands in for --gui-script until the script runner (13.3b.9) exists.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "gui/app/shell_ui.hpp"
#include "gui/model/shell_core.hpp"

struct ImFont;

namespace sim::gui {

class SelfTest {
 public:
  void before_draw(ShellCore& core);                                   // drives the shell for this frame
  bool after_draw(ShellCore& core, const ShellUi& ui, ImFont* font);  // records the frame; asks for a capture
  void captured(const std::string& error);              // empty error = PNG written
  bool done() const noexcept { return phase_ == Phase::DONE || failed_; }
  // Prints the checks; returns 0 (pass) or 4 (fail).
  int report(const ShellCore& core, const ShellUi& ui, bool window_never_shown, bool session_first_run_ok,
             const std::string& session_detail);

 private:
  enum class Phase {
    OPEN, WAIT_READY, WAIT_RUNNING, RUN_A, WAIT_PAUSED, STEP_EVENT, STEP_LOOK, SELECT, WAIT_RESUMED, CAPTURE,
    STOP, WAIT_ABORTED, CLOSE, OPEN2, WAIT_READY2, WAIT_DIALOG, WAIT_FINISHED, EXIT, DONE
  };
  void go(Phase p);
  void fail(const std::string& why);
  struct RunEnd {
    bool seen = false;
    RunStatus status = RunStatus::OK;
    bool end_snapshot = false;
    bool stop_ok = false;          // END with stop {code null, rule STOP_USER}, or no stop for SCENARIO_END
    bool snapshot_valid = false;   // check_snapshot() of the last snapshot
    std::string snapshot_error;
    bool stores_ok = false;        // ring_head = received + missed for every ring (REQ-GUI-027)
    std::size_t perf_entries = 0;
    std::uint64_t consumed = 0, checksum_errors = 0, seq_decreases = 0;
  };
  RunEnd snapshot_run_end(const ShellCore& core) const;

  Phase phase_ = Phase::OPEN;
  int frame_ = 0;
  int phase_frame_ = 0;
  bool failed_ = false;
  std::string failure_;
  std::size_t steps_reached_ = 0;
  std::vector<std::int64_t> paused_t_disp_;
  RunEnd stopped_, finished_;
  ShellUi::FrameReport running_frame_;
  GuiState running_frame_state_ = GuiState::EMPTY;
  bool hangul_drawn_ = false;
  bool truth_badge_ = false;
  bool truth_status_ = false;
  std::string png_error_ = "not captured";
  bool exit_requested_ = false;
};

}  // namespace sim::gui
