// SPDX-License-Identifier: MIT
// Render-side session of one GUI run (CH13 Algorithm 13.4 steps 2-3, 13.3b.10): starts the engine thread, sends
// commands, takes snapshots in the frame order of 13.3b.10, merges ring increments into the record stores and
// acknowledges them (13.3b.6), and derives the system events START_OK, STEP_REACHED, SCENARIO_END,
// START_REJECTED, START_FOLDER_EXISTS, ENGINE_ERROR and FINALIZED. Render-thread object.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

#include "gui/model/engine_channels.hpp"
#include "gui/model/gui_fsm.hpp"
#include "gui/model/record_store.hpp"

namespace sim::gui {

struct SystemEvent {
  GuiEvent event = GuiEvent::START_OK;
  EventAttrs attrs;
  Time step_time_us = -1;
  bool interrupted = false;
};

class EngineSession {
 public:
  // Executed on the engine thread: run_one(spec, shared, &observer) in the product, the fake run in the pilot.
  using RunFn = std::function<RunOutcome(EngineChannels&)>;

  explicit EngineSession(IWallClock& clock) : clock_(clock) {}
  ~EngineSession();
  EngineSession(const EngineSession&) = delete;
  EngineSession& operator=(const EngineSession&) = delete;

  // Algorithm 13.4 step 2: new channels, new stores (caps from gui), engine thread. raise_timer: timeBeginPeriod(1)
  // on the engine thread for the run (13.3b.1, U-10).
  void start(RunFn fn, const GuiParams& gui, bool raise_timer, std::optional<bool> start_paused = {});
  // Joins a running engine (after STOP) and drops the channels, the last snapshot and the stores (next START, CLOSE).
  void reset();

  bool active() const noexcept { return channels_ != nullptr; }
  bool joined() const noexcept { return joined_; }
  void send(const Command& c);

  // 13.3b.10 frame order. Step (1) and (2): read engine_done, take the latest snapshot and raise START_OK,
  // STEP_REACHED, SCENARIO_END. Returns the engine_done value read in step (1).
  bool poll_snapshot(std::vector<SystemEvent>& out);
  // Step (3), only when poll_snapshot returned true: join, read the RunResult cell, raise the done events.
  // state_now: the state machine after the events of step (2).
  void poll_done(GuiState state_now, std::vector<SystemEvent>& out);

  const Snapshot* snapshot() const noexcept { return current_; }  // last snapshot taken, or nullptr
  const RunOutcome* outcome() const noexcept { return joined_ ? &outcome_ : nullptr; }
  const RecordStores& stores() const noexcept { return stores_; }
  bool display_failed() const noexcept;

  std::uint64_t consumed() const noexcept { return consumed_; }
  std::uint64_t checksum_errors() const noexcept { return checksum_errors_; }
  std::uint64_t seq_decreases() const noexcept { return seq_decreases_; }

 private:
  IWallClock& clock_;
  std::unique_ptr<EngineChannels> channels_;
  std::thread thread_;
  bool joined_ = false;
  const Snapshot* current_ = nullptr;
  RunOutcome outcome_;
  RecordStores stores_;
  bool got_snapshot_ = false;
  bool scenario_end_raised_ = false;
  std::uint64_t last_step_done_ = 0, last_step_interrupt_ = 0;
  std::uint64_t last_seq_ = 0;
  std::uint64_t consumed_ = 0;
  std::uint64_t checksum_errors_ = 0;
  std::uint64_t seq_decreases_ = 0;
};

// Raises the Windows timer resolution to 1 ms for its lifetime (timeBeginPeriod / timeEndPeriod).
class TimerPeriodScope {
 public:
  explicit TimerPeriodScope(bool raise);
  ~TimerPeriodScope();
  TimerPeriodScope(const TimerPeriodScope&) = delete;
  TimerPeriodScope& operator=(const TimerPeriodScope&) = delete;
  // gui_timer_res_us (CH13 13.3b.1): 1000 when the 1 ms period was granted, else the default timer period 15 625 us.
  std::int64_t resolution_us() const noexcept { return raised_ ? 1000 : 15625; }

 private:
  bool raised_ = false;
};

}  // namespace sim::gui
