// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/engine_read_view.hpp (sim_core). EngineReadView: the read-only view of the run objects that the kernel
// hands to the step observer (CH02 2.4.1) and run_one hands to IRunObserver::on_run_ending (CH13 13.1.3). The
// accessors are the table of CH13 13.3b.4; all are const and none allocates in the steady state. Every returned
// reference, pointer and span is valid only during the observer call that received the view, and within that call
// only until the next call of the same accessor (track() hands out one buffer: copy what must outlive the next
// track() call).
//
// CH02 2.4.1: an abstract interface of sim_core, so that the kernel tests, the harness and the GUI observer share one
// declaration; the run assembler (sim_app) is the one implementation. eval() gives the evaluator's read view
// (sim_eval, behind the truth firewall); next_time() supplies the t_next_us of the STEP snapshot header.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include <pharos/plugin_api.hpp>   // plugin::TimelineView, plugin::JobView, plugin::JobKind (CH08 8.6.4)
#include <pharos/track_view.hpp>   // TrackView (CH07 7.13.1)
#include <pharos/types.hpp>

namespace sim::eval {
class IEvalReadView;   // src/eval/evaluator_api.hpp; names truth types, so only WORLD/EVAL-side code can use it
}

namespace sim::core {

struct RunningDwell {              // one started dwell of the running look (CH08 Algorithm 8.5)
  double r_hat_m;                  // gate centre
  double b_hat_rad;                // beam pointing, bearing (BE)
  double e_hat_rad;                // beam pointing, elevation (BE)
  Time start_us;                   // dwell start
};

struct FinishedLook {              // the look whose LOOK_END was processed last
  plugin::JobKind kind;
  TrackId track;                   // real TrackId; 0 for SEARCH
};

struct CounterValue {              // one count row of summary.csv (CH12 12.6.4) with its value so far
  std::string_view name;           // row token, e.g. N_LOOKS
  std::int64_t value;
};

struct PluginCounterValue {        // run sum of one plug-in counter (CH08 8.6.4 count)
  std::uint16_t plugin_index;
  std::uint16_t counter;           // index into PluginMeta::counters
  double sum;
};

class EngineReadView {
 public:
  virtual ~EngineReadView() = default;

  virtual Time next_time() const = 0;   // time of the minimum queue key; -1 if the queue is empty
  virtual const plugin::TimelineView& timeline() const = 0;        // plug-in view: INIT and CONFIRM job tracks are 0
  virtual std::span<const plugin::JobView> host_jobs() const = 0;  // RUNNING, PENDING and RELEASED jobs, ascending
                                                                   // JobId, real TrackId (CH08 8.15.4)
  virtual std::span<const TrackId> tracks() const = 0;             // live tracks, ascending TrackId
  // nullptr if not live. `pending` is the unstarted TRACK job of the track in the job table at the time of the
  // call. Every other member is the stored view: `pd_hat` and the other look results are the values as of the
  // track's last look (CH13 13.3b.4).
  virtual const TrackView* track(TrackId) const = 0;
  virtual std::uint8_t init_phase(TrackId) const = 0;              // 0 ACQUIRE, 1 CONFIRMING (control::InitPhase);
                                                                   // 0 for a track that is not INIT
  virtual std::span<const RunningDwell> running_dwells() const = 0;   // started dwells of the running look, in
                                                                      // start order; empty if no look is running
  virtual const eval::IEvalReadView* eval() const = 0;             // evaluator state for display; never nullptr in a
                                                                   // run of run_one
  virtual std::span<const CounterValue> counters() const = 0;      // count rows known during the run, summary.csv
                                                                   // order, then DEADLINE_MISS; run totals over
                                                                   // the groups of CH12 12.6.4 (task kinds, stop
                                                                   // kinds): the per-group values are the
                                                                   // summary.csv rows of the finished run
  virtual std::span<const PluginCounterValue> plugin_counters() const = 0;   // (plug-in index, counter) ascending
  // Kind code of the queue item handled just before at_step(QUEUE_ITEM). Meaningful only inside that call: at
  // at_step(DISPATCH) and at_step(IDLE_HOOK) it is 0, and at before_instant, after_instant and on_run_ending it
  // still holds the kind of the last item or step (the handlers get no call at an instant boundary).
  virtual std::uint16_t last_queue_item_kind() const = 0;
  virtual std::optional<FinishedLook> last_finished_look() const = 0;   // nullopt before the first LOOK_END
};

}  // namespace sim::core
