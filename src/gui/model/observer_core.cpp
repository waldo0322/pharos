// SPDX-License-Identifier: MIT
#include "gui/model/observer_core.hpp"

#include <algorithm>
#include <memory>
#include <string>

namespace sim::gui {

ObserverCore::ObserverCore(EngineChannels& ch, ISnapshotContent& content, const ObserverConfig& cfg)
    : ch_(ch), content_(content), cfg_(cfg), s_pm_(cfg.speed_pm) {}

RunState ObserverCore::run_state() const noexcept {
  if (ending_) return RunState::FINALIZING;
  switch (mode_) {
    case Mode::RUN: return RunState::RUNNING;
    case Mode::PAUSED: return RunState::PAUSED;
    case Mode::STEP_LOOK:
    case Mode::STEP_EVENT: return RunState::STEPPING;
  }
  return RunState::RUNNING;
}

bool ObserverCore::look_matches(const FinishedLook& f) const noexcept {
  switch (filter_) {
    case StepFilter::ANY: return true;
    case StepFilter::TRACK: return f.kind == JobKindCode::TRACK;
    case StepFilter::TRACK_ID:  // the track's own looks (TRACK, INIT, CONFIRM)
      return f.kind != JobKindCode::SEARCH && static_cast<std::int64_t>(f.track) == filter_track_;
  }
  return false;
}

Time ObserverCore::t_disp_now(Time t_cur, std::int64_t w) const {
  if (s_pm_ <= 0) return t_last_;  // RUNNING at maximum speed: t_last
  pacing::Anchor a = anchor_;
  pacing::rebase(a, s_pm_, w);
  return pacing::t_disp_running(pacing::horizon(a, s_pm_, w), t_last_, t_cur);
}

void ObserverCore::on_run_start(const RunStatic& rs) {
  auto run = std::make_unique<RunStatic>(rs);
  for (auto& target : run->targets) {
    if (!target.label.empty()) continue;
    const auto name = ch_.target_names.find(target.target_id);
    if (name != ch_.target_names.end()) target.label = name->second;
  }
  ch_.run_static = std::move(run);
  mode_ = cfg_.start_paused ? Mode::PAUSED : Mode::RUN;
  t_hold_ = 0;
  anchor_ = {0, ch_.clock.now_us()};
  anchored_ = false;
  t_next_ = 0;  // the START header carries t_next_us = 0 (13.3b.4), so t_disp does not run ahead
  publish(Boundary::START, false, t_last_, 0);
}

bool ObserverCore::before_instant(Time t_n) {
  t_next_ = t_n;
  if (!anchored_) {  // after enqueue_initial_items and init_all: start-up time is not lag (13.3b.2)
    anchor_ = {0, ch_.clock.now_us()};
    anchored_ = true;
  }
  const auto stop_here = [this] {
    stop_ = StopInfo{t_last_, std::nullopt, "STOP_USER", "STOP_USER: step=-1"};  // 13.1.3, before_instant
    return true;
  };
  for (;;) {
    drain(t_n, t_last_);
    if (stop_req_) return stop_here();
    if (mode_ == Mode::STEP_LOOK && saw_look_end_) {
      saw_look_end_ = false;
      t_hold_ = t_last_;
      mode_ = Mode::PAUSED;
      ++step_done_seq_;
      publish(Boundary::INSTANT, false, t_last_, 0);
    }
    if (mode_ == Mode::PAUSED && t_last_ > t_hold_) {  // a PAUSE drained inside the instant t_last
      t_hold_ = t_last_;
      dirty_ = true;  // the raised t_hold must reach the screen (Algorithm 13.5 before_instant)
    }
    while (mode_ == Mode::PAUSED) {
      if (dirty_) publish(Boundary::INSTANT, false, t_last_, 0);
      ch_.commands.wait_real(ch_.clock, cfg_.snapshot_period_us);
      drain(t_n, t_last_);
      if (stop_req_) return stop_here();
    }
    if (mode_ != Mode::RUN || s_pm_ == 0) {
      lag_w_last_ = 0;  // no sample at maximum speed or while stepping (13.3b.2)
      return false;
    }
    std::int64_t w = 0;
    bool reevaluate = false;
    for (;;) {
      w = ch_.clock.now_us();
      pacing::rebase(anchor_, s_pm_, w);
      if (pacing::horizon(anchor_, s_pm_, w) >= t_n) break;  // EQ-13-008
      const std::int64_t w_ok = pacing::ok_wall(anchor_, s_pm_, t_n);  // EQ-13-009
      if (dirty_ && (w_ok - w >= cfg_.snapshot_period_us || w - last_pub_w_ >= cfg_.snapshot_period_us)) {
        publish(Boundary::INSTANT, false, t_last_, 0);  // before the pacing wait (13.3b.3)
      }
      ch_.commands.wait_pacing(ch_.clock, w_ok);
      drain(t_n, t_last_);
      if (stop_req_) return stop_here();
      if (mode_ != Mode::RUN || s_pm_ == 0) {
        reevaluate = true;  // re-evaluate after PAUSE or SET_SPEED
        break;
      }
    }
    if (reevaluate) continue;
    const pacing::Lag l = pacing::lag(anchor_, s_pm_, w, t_n, cfg_.max_lag_us);  // EQ-13-010
    lag_w_last_ = l.lag_w;
    lag_w_samples_.add(l.lag_w);
    if (l.reanchor) {  // EQ-13-011
      drop_ += l.lag_s;
      anchor_ = {t_n, w};
      ++reanchors_;
    }
    return false;
  }
}

bool ObserverCore::at_step(bool queue_item, Time t, std::int64_t step_in_instant, const FinishedLook* look_end) {
  ++n_steps_;
  const auto stop_here = [this, t, step_in_instant] {
    stop_ = StopInfo{t, std::nullopt, "STOP_USER", "STOP_USER: step=" + std::to_string(step_in_instant)};
    return true;
  };
  if (mode_ == Mode::STEP_LOOK && queue_item && look_end != nullptr && look_matches(*look_end)) saw_look_end_ = true;
  drain(t, t);
  if (stop_req_) return stop_here();
  if (mode_ == Mode::STEP_EVENT) {
    t_hold_ = t;
    mode_ = Mode::PAUSED;
    ++step_done_seq_;
    publish(Boundary::STEP, false, t, step_in_instant);
    while (mode_ == Mode::PAUSED) {
      if (dirty_) publish(Boundary::STEP, false, t, step_in_instant);  // commands drained in this wait (Algorithm 13.5)
      ch_.commands.wait_real(ch_.clock, cfg_.snapshot_period_us);
      drain(t, t);
      if (stop_req_) return stop_here();
    }
  }
  return false;
}

void ObserverCore::after_instant(Time t, Time t_next_or_minus1) {
  t_last_ = t;
  t_next_ = t_next_or_minus1;
  dirty_ = true;
  ++n_instants_;
  ch_.clock.on_instant_processed();
  if (ch_.clock.now_us() - last_pub_w_ >= cfg_.snapshot_period_us) publish(Boundary::INSTANT, true, t, 0);
}

void ObserverCore::on_run_ending(RunStatus status) {
  end_status_ = status;
  ending_ = true;
  publish(Boundary::END, false, t_last_, 0);
}

void ObserverCore::drain(Time t_cur, Time observed) {
  Command c;
  while (ch_.commands.try_pop(&c)) {
    const std::int64_t w = ch_.clock.now_us();
    // Every command except STOP sets dirty, so the next wait-loop publication carries the new header (Algorithm 13.5
    // drain).
    switch (c.kind) {
      case CommandKind::PAUSE:
        if (mode_ == Mode::RUN) {
          t_hold_ = t_disp_now(t_cur, w);  // EQ-13-012 with t_n := t_cur
          mode_ = Mode::PAUSED;
          dirty_ = true;
        } else if (mode_ == Mode::STEP_LOOK || mode_ == Mode::STEP_EVENT) {
          t_hold_ = std::max(observed, t_hold_);
          ++step_interrupt_seq_;
          mode_ = Mode::PAUSED;
          dirty_ = true;
        }
        break;
      case CommandKind::RESUME:
        if (mode_ == Mode::PAUSED) {
          anchor_ = {t_hold_, w};
          mode_ = Mode::RUN;
          dirty_ = true;
        }
        break;
      case CommandKind::STEP_LOOK:
        if (mode_ == Mode::PAUSED) {
          saw_look_end_ = false;
          filter_ = c.filter;
          filter_track_ = c.arg;
          mode_ = Mode::STEP_LOOK;
          dirty_ = true;
        }
        break;
      case CommandKind::STEP_EVENT:
        if (mode_ == Mode::PAUSED) {
          mode_ = Mode::STEP_EVENT;
          dirty_ = true;
        }
        break;
      case CommandKind::SET_SPEED:
        if (mode_ == Mode::RUN) anchor_ = {t_disp_now(t_cur, w), w};  // else the anchor is set at the next RESUME
        s_pm_ = c.arg;
        dirty_ = true;
        break;
      case CommandKind::STOP:
        stop_req_ = true;
        break;
    }
  }
}

void ObserverCore::publish(Boundary b, bool periodic, Time t_cur, std::int64_t step_in_instant) {
  if (failed_) return;
  if (periodic && ch_.snapshots.unread()) {  // the reader has not taken the last one; dirty stays
    ++periodic_skipped_;
    return;
  }
  Snapshot& s = ch_.snapshots.back();
  try {
    if (ch_.run_static != nullptr && s.rings[ring_index(Ring::DWELL)].cells.capacity() == 0) {
      reserve_slot(s, ch_.run_static->gui);  // each slot is sized on its own first use (13.3b.5)
    }
    content_.fill(s, b, t_cur);
  } catch (...) {
    failed_ = true;  // 13.1.3: stop publishing and tap copying, keep commands and pacing
    ch_.display_failed.store(true, std::memory_order_release);
    return;
  }
  SnapshotHeader& h = s.head;
  h.seq = ++seq_;
  h.boundary = b;
  h.t_us = b == Boundary::STEP ? t_cur : t_last_;
  h.step_in_instant = b == Boundary::STEP ? step_in_instant : 0;
  h.t_next_us = t_next_;
  h.run_state = run_state();
  h.step_done_seq = step_done_seq_;
  h.step_interrupt_seq = step_interrupt_seq_;
  h.speed_pm = s_pm_;
  h.anchor_t_us = anchor_.t_a;
  h.anchor_w_us = anchor_.w_a;
  h.t_hold_us = t_hold_;
  h.lag_w_us = (mode_ == Mode::RUN && s_pm_ > 0) ? lag_w_last_ : 0;
  h.drop_us = drop_;
  h.n_instants = n_instants_;
  h.n_steps = n_steps_;
  if (b == Boundary::END && end_status_ == RunStatus::ABORT_USER && stop_.has_value()) {
    h.stop = stop_;
  } else {
    h.stop.reset();
  }
  h.run_static = ch_.run_static.get();
  h.wall_us = ch_.clock.now_us();
  h.checksum = 0;
  if (cfg_.compute_checksum) h.checksum = snapshot_checksum(s);
  ch_.snapshots.publish();
  ++published_;
  last_pub_w_ = h.wall_us;
  dirty_ = false;
}

PerfEntries ObserverCore::perf() {
  const auto d = [](auto v) { return static_cast<double>(v); };
  return PerfEntries{
      {"gui_lag_w_us_q99", d(lag_w_samples_.quantile(0.99))},  // one Lambda_w sample per eligible instant start
      {"gui_lag_w_us_max", d(lag_w_samples_.max())},
      {"gui_drop_us", d(drop_)},
      {"gui_timer_res_us", d(cfg_.timer_res_us)},
  };
}

}  // namespace sim::gui
