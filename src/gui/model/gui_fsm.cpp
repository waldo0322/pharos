// SPDX-License-Identifier: MIT
#include "gui/model/gui_fsm.hpp"

#include <array>
#include <utility>

namespace sim::gui {

namespace {

constexpr std::array<std::string_view, kGuiStateCount> kStateTokens{
    "EMPTY", "EDIT", "READY", "STARTING", "RUNNING", "PAUSED", "STEPPING", "FINALIZING", "FINISHED", "ABORTED",
    "REPLAY", "COMPARE"};

constexpr std::array<std::string_view, kGuiEventCount> kEventTokens{
    "NEW", "OPEN_SCENARIO", "OPEN_RUN", "OPEN_PAIR", "EDIT_VALUE", "SAVE", "START", "PAUSE", "RESUME", "STEP_LOOK",
    "STEP_EVENT", "STOP", "RERUN_SAME", "NEXT_SEED", "NEXT_RUN", "BACK_TO_EDIT", "REPLAY_THIS", "COMPARE_WITH",
    "CLOSE", "VALIDATION_DONE", "FILES_CHANGED", "START_OK", "START_REJECTED", "START_FOLDER_EXISTS",
    "STEP_REACHED", "SCENARIO_END", "ENGINE_ERROR", "FINALIZED"};

using S = GuiState;
using E = GuiEvent;

constexpr bool home(S s) noexcept {  // rows 1-4
  return s == S::EMPTY || s == S::EDIT || s == S::READY || s == S::FINISHED || s == S::ABORTED;
}

struct Rule {
  int row = 0;         // 0: pair not defined
  S next = S::EMPTY;
  bool stay = false;   // the condition keeps the state
  bool back = false;   // row 35: return to the remembered state
};

constexpr Rule go(int row, S next) noexcept { return Rule{row, next, false, false}; }
constexpr Rule stay(int row, S s) noexcept { return Rule{row, s, true, false}; }

// The table of 13.3a.2 with its conditions evaluated on a.
Rule rule(S s, E e, const EventAttrs& a) noexcept {
  if (home(s)) {
    switch (e) {
      case E::NEW: return go(1, S::EDIT);
      case E::OPEN_SCENARIO: return a.s0_ok ? go(2, S::EDIT) : stay(2, s);
      case E::OPEN_RUN: return a.checks_ok ? go(3, S::REPLAY) : stay(3, s);
      case E::OPEN_PAIR: return a.checks_ok ? go(4, S::COMPARE) : stay(4, s);
      default: break;
    }
  }
  switch (s) {
    case S::EDIT:
      switch (e) {
        case E::EDIT_VALUE: return go(5, S::EDIT);
        case E::SAVE: return (a.valid && a.same_bytes && a.same_folder) ? go(6, S::READY) : go(7, S::EDIT);
        case E::VALIDATION_DONE: return (a.valid && a.saved) ? go(8, S::READY) : go(9, S::EDIT);
        case E::FILES_CHANGED: return go(38, S::EDIT);
        case E::CLOSE: return a.cancelled ? stay(34, s) : go(34, S::EMPTY);
        default: return {};
      }
    case S::READY:
      switch (e) {
        case E::EDIT_VALUE:
        case E::FILES_CHANGED: return go(10, S::EDIT);
        case E::START: return a.hashes_match ? go(11, S::STARTING) : go(12, S::EDIT);
        case E::SAVE: return a.same_path ? go(39, S::READY) : go(40, S::EDIT);
        case E::CLOSE: return a.cancelled ? stay(34, s) : go(34, S::EMPTY);
        default: return {};
      }
    case S::STARTING:
      switch (e) {
        case E::START_OK: return a.start_paused ? go(14, S::PAUSED) : go(13, S::RUNNING);
        case E::START_REJECTED: return go(15, S::EDIT);
        case E::START_FOLDER_EXISTS: return go(16, S::READY);
        case E::ENGINE_ERROR: return go(37, S::FINALIZING);
        default: return {};
      }
    case S::RUNNING:
      switch (e) {
        case E::PAUSE: return go(17, S::PAUSED);
        case E::STOP: return a.confirmed ? go(22, S::FINALIZING) : stay(23, s);
        case E::SCENARIO_END: return go(24, S::FINALIZING);
        case E::ENGINE_ERROR: return go(25, S::FINALIZING);
        default: return {};
      }
    case S::PAUSED:
      switch (e) {
        case E::RESUME: return go(18, S::RUNNING);
        case E::STEP_LOOK:
        case E::STEP_EVENT: return go(19, S::STEPPING);
        case E::STOP: return a.confirmed ? go(22, S::FINALIZING) : stay(23, s);
        case E::SCENARIO_END:
        case E::ENGINE_ERROR: return go(36, S::FINALIZING);
        default: return {};
      }
    case S::STEPPING:
      switch (e) {
        case E::STEP_REACHED: return go(20, S::PAUSED);
        case E::PAUSE: return go(21, S::PAUSED);
        case E::STOP: return a.confirmed ? go(22, S::FINALIZING) : stay(23, s);
        case E::SCENARIO_END: return go(24, S::FINALIZING);
        case E::ENGINE_ERROR: return go(25, S::FINALIZING);
        default: return {};
      }
    case S::FINALIZING:
      if (e == E::FINALIZED) return a.status == RunStatus::OK ? go(26, S::FINISHED) : go(27, S::ABORTED);
      return {};
    case S::FINISHED:
    case S::ABORTED:
      switch (e) {
        case E::RERUN_SAME:
          if (s != S::FINISHED) return {};
          return a.hashes_match ? go(28, S::STARTING) : go(29, S::EDIT);
        case E::NEXT_SEED: return go(30, S::EDIT);
        case E::NEXT_RUN: return go(31, S::EDIT);
        case E::BACK_TO_EDIT: return go(32, S::EDIT);
        case E::REPLAY_THIS: return a.checks_ok ? go(33, S::REPLAY) : stay(33, s);
        case E::COMPARE_WITH: return a.checks_ok ? go(33, S::COMPARE) : stay(33, s);
        case E::CLOSE: return a.cancelled ? stay(34, s) : go(34, S::EMPTY);
        default: return {};
      }
    case S::COMPARE:
      if (e == E::OPEN_RUN) return a.checks_ok ? go(3, S::REPLAY) : stay(3, s);
      [[fallthrough]];
    case S::REPLAY:
      if (e == E::CLOSE) return Rule{35, s, false, true};
      return {};
    case S::EMPTY:
      return {};
  }
  return {};
}

}  // namespace

std::string_view to_token(GuiState s) noexcept { return kStateTokens[static_cast<std::size_t>(s)]; }
std::string_view to_token(GuiEvent e) noexcept { return kEventTokens[static_cast<std::size_t>(e)]; }

std::optional<GuiState> state_from_token(std::string_view token) noexcept {
  for (std::size_t i = 0; i < kStateTokens.size(); ++i) {
    if (kStateTokens[i] == token) return static_cast<GuiState>(i);
  }
  return std::nullopt;
}

std::optional<GuiEvent> event_from_token(std::string_view token) noexcept {
  for (std::size_t i = 0; i < kEventTokens.size(); ++i) {
    if (kEventTokens[i] == token) return static_cast<GuiEvent>(i);
  }
  return std::nullopt;
}

std::string_view to_token(RunStatus s) noexcept {
  switch (s) {
    case RunStatus::OK: return "OK";
    case RunStatus::REJECTED: return "REJECTED";
    case RunStatus::ABORT_PLUGIN: return "ABORT_PLUGIN";
    case RunStatus::ABORT_NUMERIC: return "ABORT_NUMERIC";
    case RunStatus::ABORT_RESOURCE: return "ABORT_RESOURCE";
    case RunStatus::ABORT_IO: return "ABORT_IO";
    case RunStatus::ABORT_USER: return "ABORT_USER";
  }
  return "?";
}

std::string result_hash_hex(const RunResult& r) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(64);
  for (std::uint8_t b : r.result_hash) {
    out.push_back(kHex[b >> 4]);
    out.push_back(kHex[b & 15u]);
  }
  return out;
}

bool GuiFsm::defined(GuiState s, GuiEvent e) noexcept {
  // Attributes do not change whether a row exists, only which branch applies.
  return rule(s, e, EventAttrs{}).row != 0;
}

FsmStep GuiFsm::apply(GuiEvent e, const EventAttrs& a) {
  FsmStep step;
  step.from = state_;
  step.to = state_;
  step.event = e;
  const Rule r = rule(state_, e, a);
  if (r.row == 0) {
    step.outcome = StepOutcome::IGNORED;
    return step;
  }
  step.row = r.row;
  if (r.stay) {
    step.outcome = StepOutcome::STAY;
    return step;
  }
  step.outcome = StepOutcome::TRANSITION;
  if (r.back) {  // row 35
    step.to = remembered_.value_or(GuiState::EMPTY);
    remembered_ = std::exchange(pair_parent_, {});
  } else {
    step.to = r.next;
    const bool entering_view = (r.next == GuiState::REPLAY || r.next == GuiState::COMPARE) &&
                               state_ != GuiState::REPLAY && state_ != GuiState::COMPARE;
    if (state_ == GuiState::COMPARE && r.next == GuiState::REPLAY) {
      pair_parent_ = remembered_;
      remembered_ = state_;
    }
    if (entering_view) remembered_ = state_;  // rows 3, 4, 33: remember the previous state
  }
  state_ = step.to;
  return step;
}

ExitRule::Action ExitRule::request(GuiState s) {
  requested_ = true;
  if (s == GuiState::RUNNING || s == GuiState::PAUSED || s == GuiState::STEPPING) return Action::RAISE_CONFIRMED_STOP;
  return Action::NONE;  // STARTING: wait for START_OK; FINALIZING: wait for FINALIZED; others: no engine
}

ExitRule::Action ExitRule::on_step(const FsmStep& step) const {
  if (!requested_ || step.outcome != StepOutcome::TRANSITION) return Action::NONE;
  // STARTING with the exit flag: when START_OK arrives, raise the confirmed STOP at once (13.3a.2).
  if (step.event == GuiEvent::START_OK) return Action::RAISE_CONFIRMED_STOP;
  return Action::NONE;
}

}  // namespace sim::gui
