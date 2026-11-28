// SPDX-License-Identifier: MIT
// GUI state machine of CH13 13.3a: 12 states, 28 events (19 user, 9 system), transition rows 1-40 of 13.3a.2,
// the remembered state of REPLAY / COMPARE, the edit lock of 13.3.1 and the exit rules of 13.3a.2.
// Render-thread object; no Win32, no Dear ImGui.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "gui/model/run_result.hpp"

namespace sim::gui {

enum class GuiState : std::uint8_t {
  EMPTY, EDIT, READY, STARTING, RUNNING, PAUSED, STEPPING, FINALIZING, FINISHED, ABORTED, REPLAY, COMPARE
};
inline constexpr int kGuiStateCount = 12;

enum class GuiEvent : std::uint8_t {
  // user events (13.3a.4), in the order of the spec list
  NEW, OPEN_SCENARIO, OPEN_RUN, OPEN_PAIR, EDIT_VALUE, SAVE, START, PAUSE, RESUME, STEP_LOOK, STEP_EVENT, STOP,
  RERUN_SAME, NEXT_SEED, NEXT_RUN, BACK_TO_EDIT, REPLAY_THIS, COMPARE_WITH, CLOSE,
  // system events
  VALIDATION_DONE, FILES_CHANGED, START_OK, START_REJECTED, START_FOLDER_EXISTS, STEP_REACHED, SCENARIO_END,
  ENGINE_ERROR, FINALIZED
};
inline constexpr int kGuiEventCount = 28;
inline constexpr int kUserEventCount = 19;

std::string_view to_token(GuiState s) noexcept;
std::string_view to_token(GuiEvent e) noexcept;
std::optional<GuiState> state_from_token(std::string_view token) noexcept;
std::optional<GuiEvent> event_from_token(std::string_view token) noexcept;
constexpr bool is_user_event(GuiEvent e) noexcept { return static_cast<int>(e) < kUserEventCount; }

// Condition attributes of 13.3a.2 (the "Condition" column). Unused attributes are ignored by the row.
struct EventAttrs {
  bool s0_ok = false;        // row 2: the file passed stage S0 (CH10 10.1.5)
  bool checks_ok = false;    // rows 3, 4, 33: the replay / compare open checks (13.2.15, 13.2.13) passed
  bool valid = false;        // rows 6, 8: the last finished validation has no E-CFG
  bool saved = false;        // row 8: the validated input is the saved file
  bool same_bytes = true;    // row 6: bytes of the last finished validation = saved bytes
  bool same_folder = true;   // row 6: save folder = folder of that validation input
  bool same_path = false;    // rows 39, 40: READY SAVE to the same path
  bool hashes_match = false; // rows 11, 12, 28, 29: file hash = H_in
  bool start_paused = false; // rows 13, 14: first snapshot run_state = PAUSED (13.3b.10)
  bool confirmed = false;    // rows 22, 23: Stop confirmed
  bool cancelled = false;    // row 34: the unsaved-edit confirmation was cancelled
  RunStatus status = RunStatus::OK;  // rows 26, 27: RunResult status of FINALIZED
};

enum class StepOutcome : std::uint8_t {
  TRANSITION,  // a row applied; `to` may equal `from` (for example row 5, or row 2 when S0 failed)
  STAY,        // a row applied but its condition keeps the state (rows 23, 34 cancelled)
  IGNORED      // the (state, event) pair is not in the table: shown as one status line (13.3a.2)
};

struct FsmStep {
  GuiState from = GuiState::EMPTY;
  GuiState to = GuiState::EMPTY;
  GuiEvent event = GuiEvent::NEW;
  StepOutcome outcome = StepOutcome::IGNORED;
  int row = 0;  // row of the 13.3a.2 table that applied (1-40); 0 when ignored
};

class GuiFsm {
 public:
  GuiState state() const noexcept { return state_; }
  std::optional<GuiState> remembered() const noexcept { return remembered_; }  // set while in REPLAY / COMPARE
  FsmStep apply(GuiEvent e, const EventAttrs& a);

  // 13.3a.4: 65 pairs are defined; every other pair is ignored.
  static bool defined(GuiState s, GuiEvent e) noexcept;

 private:
  GuiState state_ = GuiState::EMPTY;
  std::optional<GuiState> remembered_, pair_parent_;
};

// Engine thread present (13.3a.1, "engine thread"): STARTING to FINALIZING.
constexpr bool engine_alive(GuiState s) noexcept {
  return s == GuiState::STARTING || s == GuiState::RUNNING || s == GuiState::PAUSED || s == GuiState::STEPPING ||
         s == GuiState::FINALIZING;
}
// "Run states" of 13.2.0: RUNNING, PAUSED, STEPPING, FINALIZING, FINISHED, ABORTED.
constexpr bool run_display_state(GuiState s) noexcept {
  return s == GuiState::RUNNING || s == GuiState::PAUSED || s == GuiState::STEPPING || s == GuiState::FINALIZING ||
         s == GuiState::FINISHED || s == GuiState::ABORTED;
}

// Edit lock of 13.3.1 (what may change in which state). Display choices (layers, zoom, truth, row mode,
// theme) may change in every state.
constexpr bool can_edit_scenario(GuiState s) noexcept { return s == GuiState::EDIT || s == GuiState::READY; }
constexpr bool can_edit_seed(GuiState s) noexcept { return s == GuiState::EDIT || s == GuiState::READY; }
constexpr bool can_edit_out_root(GuiState s) noexcept {
  return s == GuiState::EMPTY || s == GuiState::EDIT || s == GuiState::READY || s == GuiState::FINISHED ||
         s == GuiState::ABORTED;
}
constexpr bool can_change_speed(GuiState) noexcept { return true; }  // REPLAY / COMPARE: the replay clock speed

// Exit while an engine thread exists (13.3a.2, the exit bullets). The shell asks first (13.3.7), then calls
// request(); afterwards it feeds every event the state machine processed and quits when quit_now() is true.
class ExitRule {
 public:
  enum class Action : std::uint8_t { NONE, RAISE_CONFIRMED_STOP };
  // The user confirmed the exit in state s. Returns RAISE_CONFIRMED_STOP for RUNNING, PAUSED, STEPPING.
  Action request(GuiState s);
  // After each state-machine step: in STARTING the confirmed STOP follows START_OK at once.
  Action on_step(const FsmStep& step) const;
  bool requested() const noexcept { return requested_; }
  // Quit when no engine state is left and the engine thread (if any) has been joined: after FINALIZED for a run
  // that was stopped or failed, after the join for START_REJECTED and START_FOLDER_EXISTS.
  bool quit_now(GuiState s, bool engine_joined) const noexcept { return requested_ && !engine_alive(s) && engine_joined; }

 private:
  bool requested_ = false;
};

}  // namespace sim::gui
