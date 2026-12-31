// SPDX-License-Identifier: MIT
#include "gui/model/engine_session.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <timeapi.h>

#include <utility>

namespace sim::gui {

TimerPeriodScope::TimerPeriodScope(bool raise) {
  if (raise) raised_ = timeBeginPeriod(1) == TIMERR_NOERROR;
}

TimerPeriodScope::~TimerPeriodScope() {
  if (raised_) timeEndPeriod(1);
}

EngineSession::~EngineSession() { reset(); }

void EngineSession::start(RunFn fn, const GuiParams& gui, bool raise_timer, std::optional<bool> start_paused) {
  reset();
  channels_ = std::make_unique<EngineChannels>(clock_);
  channels_->start_paused = start_paused;
  stores_.reset(gui, true);
  EngineChannels* ch = channels_.get();
  thread_ = std::thread([ch, fn = std::move(fn), raise_timer] {
    const TimerPeriodScope timer(raise_timer);  // STARTING .. FINALIZED
    ch->timer_res_us = timer.resolution_us();
    RunOutcome o;
    try {
      o = fn(*ch);
    } catch (...) {
      // run_one lets no exception out once the bus is open (CH02 Algorithm 2.3); this guards the engine thread only.
      o.result.status = RunStatus::ABORT_RESOURCE;
    }
    ch->outcome = std::move(o);
    ch->engine_done.store(true, std::memory_order_release);  // after the RunResult cell is written (13.3b.10)
  });
}

void EngineSession::reset() {
  if (thread_.joinable()) {
    if (channels_ != nullptr && !channels_->engine_done.load(std::memory_order_acquire)) {
      channels_->commands.send(Command{CommandKind::STOP, 0, StepFilter::ANY});
    }
    thread_.join();
  }
  channels_.reset();
  joined_ = false;
  current_ = nullptr;
  outcome_ = RunOutcome{};
  got_snapshot_ = false;
  scenario_end_raised_ = false;
  last_step_done_ = last_step_interrupt_ = 0;
  last_seq_ = 0;
  consumed_ = 0;
  checksum_errors_ = 0;
  seq_decreases_ = 0;
}

void EngineSession::send(const Command& c) {
  if (channels_ != nullptr && !joined_) channels_->commands.send(c);
}

bool EngineSession::display_failed() const noexcept {
  return channels_ != nullptr && channels_->display_failed.load(std::memory_order_acquire);
}

bool EngineSession::poll_snapshot(std::vector<SystemEvent>& out) {
  if (channels_ == nullptr || joined_) return false;
  EngineChannels& ch = *channels_;
  const bool done = ch.engine_done.load(std::memory_order_acquire);  // (1)
  bool fresh = false;
  const Snapshot* s = ch.snapshots.acquire_latest(&fresh);  // (2)
  if (!fresh) {
    if (done) stores_.strings.close();  // the last publication was already taken, even if there was no END
    return done;
  }
  ++consumed_;
  const SnapshotHeader& h = s->head;
  if (h.checksum != 0 && snapshot_checksum(*s) != h.checksum) ++checksum_errors_;
  if (got_snapshot_ && h.seq < last_seq_) ++seq_decreases_;
  last_seq_ = h.seq;
  for (std::size_t q = 0; q < kRingCount; ++q) {  // 13.3b.6: merge, then acknowledge
    stores_.rings[q].merge(s->rings[q]);
    ch.ack[q].store(stores_.rings[q].last_seq(), std::memory_order_release);
  }
  stores_.strings.merge(s->strings);
  ch.ack_str.store(stores_.strings.acked(), std::memory_order_release);
  if (done) stores_.strings.close();
  current_ = s;

  if (!got_snapshot_) {  // START_OK on the first snapshot of the run, whatever its boundary
    got_snapshot_ = true;
    SystemEvent e{GuiEvent::START_OK, {}};
    e.attrs.start_paused = h.run_state == RunState::PAUSED;
    out.push_back(e);
  }
  if (h.step_done_seq > last_step_done_) {
    last_step_done_ = h.step_done_seq;
    out.push_back(SystemEvent{GuiEvent::STEP_REACHED, {}, h.t_hold_us});
  }
  if (h.step_interrupt_seq > last_step_interrupt_) {
    last_step_interrupt_ = h.step_interrupt_seq;
    out.push_back(SystemEvent{GuiEvent::STEP_REACHED, {}, h.t_hold_us, true});
  }
  if (h.run_state == RunState::FINALIZING && !scenario_end_raised_) {
    scenario_end_raised_ = true;
    if (!h.stop.has_value()) out.push_back(SystemEvent{GuiEvent::SCENARIO_END, {}});
  }
  return done;
}

void EngineSession::poll_done(GuiState state_now, std::vector<SystemEvent>& out) {
  if (channels_ == nullptr || joined_) return;
  thread_.join();  // returns at once: the engine thread has finished
  joined_ = true;
  outcome_ = channels_->outcome;
  const RunStatus st = outcome_.result.status;
  if (st == RunStatus::REJECTED && !got_snapshot_) {
    out.push_back(SystemEvent{outcome_.result.reject == RejectRule::OUTPUT_EXISTS ? GuiEvent::START_FOLDER_EXISTS
                                                                                  : GuiEvent::START_REJECTED,
                              {}});
    return;
  }
  // ENGINE_ERROR for the stop errors (13.3b.10) while the state machine is still in STARTING, RUNNING, PAUSED or
  // STEPPING (no END snapshot, for example after display_failed; 13.3a.2 rows 25, 36, 37), so that FINALIZED is not
  // ignored and the GUI does not stay in an engine state without an engine thread.
  const bool engine_state_left = state_now == GuiState::STARTING || state_now == GuiState::RUNNING ||
                                 state_now == GuiState::PAUSED || state_now == GuiState::STEPPING;
  if (engine_state_left) out.push_back(SystemEvent{GuiEvent::ENGINE_ERROR, {}});
  SystemEvent fin{GuiEvent::FINALIZED, {}};
  fin.attrs.status = st;
  out.push_back(fin);
}

}  // namespace sim::gui
