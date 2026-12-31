// SPDX-License-Identifier: MIT
// Engine-thread side of INF-GUI-v1 without the snapshot content: Algorithm 13.5 GUI_OBSERVER (pacing, commands,
// publication rules of 13.3b.3, single steps, lag and re-anchoring, observer failure) and the pacing entries of
// env.perf (13.3b.2). The product GuiObserver (src/app/gui_observer.cpp) forwards the IRunObserver calls here and
// fills the slot from EngineReadView and GuiTap through ISnapshotContent; the fake run source does the same with a
// synthetic world. Every member runs on the engine thread.
#pragma once

#include <cstdint>
#include <optional>

#include <pharos/types.hpp>

#include "gui/command_queue.hpp"
#include "gui/model/engine_channels.hpp"
#include "gui/model/pacing.hpp"
#include "gui/model/sample_histogram.hpp"
#include "gui/model/snapshot.hpp"

namespace sim::gui {

// Writes the content of a slot at a publication: state tables, open bins, ring and string increments after the
// acknowledged sequence numbers (13.3b.6). The header is written by ObserverCore afterwards. An exception is an
// observer failure (display_failed, 13.1.3).
class ISnapshotContent {
 public:
  virtual ~ISnapshotContent() = default;
  // b: boundary of this publication; t_cur: the instant in progress for STEP, else the last processed instant.
  virtual void fill(Snapshot& slot, Boundary b, Time t_cur) = 0;
};

struct FinishedLook {          // view.last_finished_look() after a LOOK_END queue item
  JobKindCode kind = JobKindCode::TRACK;
  TrackId track = 0;
};

struct ObserverConfig {
  std::int64_t speed_pm = 1000;        // the status-bar speed at Start
  std::int64_t max_lag_us = 250000;    // L_max = GuiParams::pacing_max_lag_us
  std::int64_t snapshot_period_us = 4000;   // P_snap = GuiParams::snapshot_period_us
  bool start_paused = false;           // GuiParams::pacing_start_paused
  bool compute_checksum = true;        // test hooks; the fake source always computes it
  std::int64_t timer_res_us = 1000;    // gui_timer_res_us: what the session thread achieved
};

class ObserverCore {
 public:
  ObserverCore(EngineChannels& ch, ISnapshotContent& content, const ObserverConfig& cfg);

  // Algorithm 13.1 call points. The bool results are true for STOP_USER.
  void on_run_start(const RunStatic& rs);  // copies rs, reserves the slots, publishes START
  bool before_instant(Time t_n);
  // queue_item: kind = QUEUE_ITEM; look_end: set when this step processed a LOOK_END (last_finished_look()).
  bool at_step(bool queue_item, Time t, std::int64_t step_in_instant, const FinishedLook* look_end);
  void after_instant(Time t, Time t_next_or_minus1);
  void on_run_ending(RunStatus status);    // END snapshot, run_state FINALIZING
  PerfEntries perf();                      // the four pacing entries of env.perf (13.3b.2)

  // For content providers and tests.
  Time t_last() const noexcept { return t_last_; }
  std::uint64_t published() const noexcept { return published_; }
  std::uint64_t periodic_skipped() const noexcept { return periodic_skipped_; }
  bool failed() const noexcept { return failed_; }
  const pacing::Anchor& anchor() const noexcept { return anchor_; }
  std::int64_t speed_pm() const noexcept { return s_pm_; }
  std::int64_t drop_us() const noexcept { return drop_; }
  std::uint64_t reanchors() const noexcept { return reanchors_; }

 private:
  enum class Mode : std::uint8_t { RUN, PAUSED, STEP_LOOK, STEP_EVENT };

  void drain(Time t_cur, Time observed);
  Time t_disp_now(Time t_cur, std::int64_t w) const;  // EQ-13-012 RUNNING case with t_n := t_cur
  void publish(Boundary b, bool periodic, Time t_cur, std::int64_t step_in_instant);
  bool look_matches(const FinishedLook& f) const noexcept;
  RunState run_state() const noexcept;

  EngineChannels& ch_;
  ISnapshotContent& content_;
  ObserverConfig cfg_;

  Mode mode_ = Mode::RUN;
  StepFilter filter_ = StepFilter::ANY;
  std::int64_t filter_track_ = 0;
  std::int64_t s_pm_ = 1000;
  pacing::Anchor anchor_;
  bool anchored_ = false;
  std::int64_t drop_ = 0;
  std::int64_t lag_w_last_ = 0;
  Time t_last_ = -1;
  Time t_next_ = 0;
  Time t_hold_ = 0;
  std::int64_t last_pub_w_ = 0;
  bool dirty_ = false;
  bool saw_look_end_ = false;
  bool stop_req_ = false;
  bool ending_ = false;
  bool failed_ = false;
  std::uint64_t step_done_seq_ = 0;
  std::uint64_t step_interrupt_seq_ = 0;
  std::uint64_t seq_ = 0;
  std::uint64_t n_instants_ = 0;
  std::uint64_t n_steps_ = 0;
  std::optional<StopInfo> stop_;          // where STOP_USER was returned (13.1.3)
  RunStatus end_status_ = RunStatus::OK;

  std::uint64_t published_ = 0;
  std::uint64_t periodic_skipped_ = 0;
  std::uint64_t reanchors_ = 0;
  SampleHistogram lag_w_samples_{std::int64_t{1} << 20};
};

}  // namespace sim::gui
