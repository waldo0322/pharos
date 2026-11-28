// SPDX-License-Identifier: MIT
// src/control/control_api.hpp  (sim_control; compiled with SIM_CONTROL_TU) -- the interfaces of the radar control
// software that other components, the run assembler and test doubles use (CH02 2.4.3).
// The declarations are those of the CH02 2.4.3 block, with one deferred difference: the per-dwell arrays of LookExec
// still have six entries (CH02: five, k <= 5) because tests/unit/tracker/test_alloc.cpp writes six; they shrink when
// it writes k entries.
#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include <pharos/plugin_api.hpp>   // plugin::JobKind, JobView, DispatchKey, L2Mode, TimelineView, ... (CH08 8.6.4)
#include <pharos/track_view.hpp>   // TrackView, LookOutcome, PredictResult, PosCovResult, SnrPlan, EndReason (CH07 7.13.5)
#include <pharos/types.hpp>

#include "core/engine.hpp"            // core::DispatchResult, core::QueueItem (CH02 2.4.1)
#include "core/engine_read_view.hpp"  // core::PluginCounterValue
#include "core/messages.hpp"          // Cue, LookReturn, DwellCommand (no truth; 2.1.3)
#include "core/services.hpp"          // IRecordSink, IEvalTap, IPredictService, IEventSink (2.4.4)

namespace sim::control {
using core::Cue; using core::LookReturn;

struct LookExec {                                 // CH07 7.1.1 "look execution info" (no truth); producer and
  JobId job; plugin::JobKind kind; TrackId track; //   consumers are both in sim_control
  Time t0_us;                                     // job start s_J = dispatch time
  Time ts_us;                                     // first dwell start t0 + t_sw (CH03 EQ-03-010)
  std::uint8_t k;
  std::int8_t waveform[5];                        // per dwell, k <= 5 (all equal in this specification, CH08 8.2.1);
                                                  //   same type as plugin::JobView::waveform
  double threshold_lin;                           // eta or eta_k (CH08 8.10)
  double r_hat_m[5], b_hat_rad[5], e_hat_rad[5];  // pointing per dwell (the k values are equal)
  std::uint8_t combine;                           // code of CH12 12.8.2 combine (BLAIR-OR = 1, NCI = 2) = 1 + the 0-based
                                                  // code of RadarView::look_combine() and CH07 LookCombine (BLAIR-OR = 0, NCI = 1)
};

struct StartedLook {                              // the look that the resource manager started (CH08 Algorithm 8.5)
  LookExec exec;
  std::span<const core::DwellCommand> cmd;        // exec.k commands, dwell order; empty for a SEARCH look (no dwell
                                                  // is computed)
};

enum class InitPhase : std::uint8_t { ACQUIRE = 0, CONFIRMING = 1 };   // phase of an INIT track (CH07 7.7.4)

class ITracker {                                  // CH07 7.2 - 7.6, 7.13.3
 public:
  virtual ~ITracker() = default;
  virtual PredictResult predict_state(TrackId, Time t_us) const = 0;   // pure; REQ-TRK-003
  virtual PosCovResult predict_pos_cov(TrackId, Time t_us) const = 0;
  virtual Vec<3> accel_estimate(TrackId, Time t_us) const = 0;
  // planning functions of CH07 7.13.3 for every live track; the plugin host applies the visibility and
  // argument-domain rules of the ReadContext (CH08 8.6.4)
  virtual SnrPlan expected_snr_db(TrackId, std::int8_t waveform, std::int8_t k, Time t_us) const = 0;
  virtual double plan_pd(TrackId, std::int8_t waveform, std::int8_t k, Time t_us, std::uint8_t basis) const = 0;
};

class IHostJobSink {                              // track management -> resource manager (CH07 7.7, 7.10.3; CH08 8.12)
 public:
  virtual ~IHostJobSink() = default;
  virtual JobId request_host_look(TrackId, plugin::JobKind kind, Time now) = 0;   // INIT or CONFIRM
  virtual void cancel_jobs_of_track(TrackId, Time now) = 0;                       // CH08 Algorithm 8.18 for each unstarted job of the track, ascending JobId; end_cause TRACK_END
  virtual TrackId running_look_track() const = 0;   // TrackId of the RUNNING TRACK, INIT or CONFIRM job; 0 if no look
                                                    // runs or the look is SEARCH (CH07 7.10.3 skips that track)
};

class IDispatchHook {                             // resource manager -> plugin host (CH08 Algorithm 8.4)
 public:
  virtual ~IDispatchHook() = default;
  virtual bool has_l2() const = 0;
  virtual plugin::L2Mode l2_mode() const = 0;     // KEY or SELECT (PluginMeta::l2_mode); meaningful only if has_l2()
  virtual plugin::DispatchKey key(const plugin::JobView&, Time now) = 0;
  virtual std::optional<JobId> select_next(std::span<const plugin::JobView> eligible, Time now) = 0;
  virtual void on_beam_idle(Time now) = 0;
  virtual bool wants_idle() const { return has_l2(); }   // CH03 step (c) is taken only when a plug-in receives it
};

class IHookSink {                                 // track management, resource manager -> plugin host (2.3.2a)
 public:
  virtual ~IHookSink() = default;
  virtual void hook_look_complete(const LookOutcome& outcome, Time now) = 0;   // HOOK_LOOK_COMPLETE (class 4 rank 0);
                                                  // the host adds the JobView of outcome.job_id
  virtual void hook_track_deleted(TrackId, EndReason, Time now) = 0;   // step (5) of the termination order (2.3.2),
                                                  // for every ended track and, with reason SCENARIO_END, for every
                                                  // track live at SCENARIO_END; HOOK_TRACK_DELETED (class 4 rank 1)
                                                  // only for a track plugins see and a reason other than SCENARIO_END
  virtual void hook_track_confirmed(const TrackView& view, Time now) = 0;   // HOOK_TRACK_CONFIRMED (class 4 rank 2)
  virtual void hook_job_discarded(const plugin::JobView& job, Time now) = 0;   // HOOK_JOB_DISCARDED (class 4 rank 3),
                                                  // CH08 Algorithm 8.13; host view with the real TrackId
  // Once per finished look of any kind, from the run assembler at the end of its LOOK_END processing. The host makes
  // a hook item only when a policy-interface plug-in subscribes to LOOK_END and the look has no HOOK_LOOK_COMPLETE.
  virtual void hook_look_end(JobId /*job*/, Time /*now*/) {}
};

class ITrackManager {                             // CH07 7.1.3, 7.7 - 7.13
 public:
  virtual ~ITrackManager() = default;
  virtual void connect(IHostJobSink&, IHookSink&) = 0;                        // RunContext::wire() only (2.4.6)
  virtual void on_cue(const Cue& cue, Time now) = 0;                          // class 5 (CUE)
  virtual void on_track_init(TrackId, Time now) = 0;   // class 5 (TRACK_INIT): events.csv TRACK_INIT row and track/1
                                                  // INIT record, then IEvalTap::track_record(TRACK_INIT); the run
                                                  // assembler calls it before IResourceManager::on_track_init.
                                                  // on_cue only creates the track and enqueues TRACK_INIT
  virtual void on_look_end(const LookExec& exec, const LookReturn& ret, Time now) = 0;   // class 2; every look with
                                                  // dwell commands. Row parts: looks.csv 38 - 97 of the look,
                                                  // detections.csv 24 - 25, updates.csv 2 - 50 of each update before
                                                  // its IEvalTap::track_record call (none for a least-squares fix);
                                                  // closes no row
  virtual void on_track_confirm(TrackId, Time now) = 0;                       // class 5 (TRACK_CONFIRM): CONFIRM
                                                  // record, events.csv row, then IHookSink::hook_track_confirmed
  virtual void on_job_end(const core::JobRecordView&) = 0;   // every JOB record, from RunContext::job_record:
                                                  // tracks.csv n_cancelled, n_discarded (CH12 12.6.1)
  virtual void on_tm_tick(Time now) = 0;                                      // class 6
  virtual void on_scenario_end(Time t_end) = 0;                               // class 9, after the evaluator
  virtual void terminate_by_policy(TrackId, core::PolicyAction, Time now) = 0;   // L3 drop (SHED), reject (REJECT);
                                                  // after the host's checks; termination order of 2.3.2, CH07 7.10.3
  virtual const TrackView* view(TrackId) const = 0;                           // nullptr if not live; `pending` is
                                                  // filled from the job table by whoever hands the view on
  virtual std::span<const TrackId> live_tracks() const = 0;                   // ascending TrackId
  virtual InitPhase init_phase(TrackId) const = 0;                            // ACQUIRE for a track that is not INIT
};

class IResourceManager : public IHostJobSink {    // CH08: timeline, dispatcher, host jobs, search, stops
 public:
  virtual ~IResourceManager() = default;
  virtual void connect(IDispatchHook&, IHookSink&) = 0;                       // RunContext::wire() only (2.4.6)
  virtual void enqueue_initial_items() = 0;       // CH03 3.3.2 step 5 (first FRAME_BOUNDARY or RESERVED_BLOCK_START);
                                                  // once, from RunContext::enqueue_initial_items()
  virtual bool stale(const core::QueueItem&) const = 0;   // JOB_RELEASE: job unknown, other version or not PENDING;
                                                  // JOB_EXPIRE: job unknown, other version or neither PENDING nor
                                                  // RELEASED; false for every other kind
  virtual void on_track_init(TrackId, Time now) = 0;                          // class 5 (TRACK_INIT), host job manager
  virtual void on_job_release(JobId, std::uint32_t version, Time now) = 0;    // class 7
  virtual void on_job_expire(JobId, std::uint32_t version, Time now) = 0;     // class 7 (CH08 Algorithm 8.13)
  virtual core::DispatchResult dispatch(Time now) = 0;                        // CH03 step (b), CH08 Algorithm 8.4
  virtual const StartedLook* started_look() const = 0;   // the look started by the last dispatch() that returned
                                                  // STARTED or NOT_STARTED; nullptr if that call started a stop or
                                                  // nothing, and before the first dispatch(); unchanged until the next
                                                  // such call, so valid at DWELL_START and LOOK_END of the look
  virtual bool idle_hook_due(Time now) = 0;                                   // CH03 step (c); see IEngineHandlers
  virtual void on_look_end_host(JobId, Time now) = 0;                         // host part of CH08 Algorithm 8.6
  virtual void search_next(JobId, Time now) = 0;                              // CH08 Algorithm 8.7
  virtual void on_block_or_frame(std::uint16_t kind, std::uint64_t n, Time now) = 0;   // class 6
  virtual void on_scenario_end(Time t_end) = 0;                               // class 9, after track management
  virtual void fill_look_row(JobId job, Time now) = 0;   // looks.csv 2 - 37 of the JOB record of job, and 38 - 97 empty
                                                  // for a job that is not a DONE TRACK, INIT or CONFIRM look;
                                                  // RunContext, once per JOB record at the CH12 12.5.1 row time,
                                                  // right before IEvaluator::fill_look_row and row_close
  virtual std::optional<plugin::JobView> job(JobId) const = 0;                // any job of the run, finished ones too
  virtual std::span<const plugin::JobView> host_jobs() const = 0;   // RUNNING, PENDING and RELEASED jobs, ascending
                                                  // JobId, real TrackIds; valid until the next non-const call
};

class IPluginHost : public IDispatchHook, public IHookSink {   // CH08 8.6 - 8.6b, CH02 2.7
 public:
  virtual ~IPluginHost() = default;
  virtual void init_all(Time t0) = 0;                                         // CH03 3.3.2 step 6
  virtual void deliver(const core::QueueItem& hook_item) = 0;                 // class 4 and 6 items (CH08 Algorithm
                                                  // 8.12); releases the hook data slot of a class-4 item
  virtual void finalize_all(Time t_end) = 0;                                  // status OK only (Algorithm 2.3)
  virtual bool stale(const core::QueueItem&) const { return false; }          // ADMISSION_TIMEOUT of a track that
                                                  // was decided or ended; false for every other kind
  virtual const plugin::TimelineView& timeline() const = 0;   // plugin view (CH08 8.15.4): INIT and CONFIRM job tracks
                                                  // masked, deleted_tracks of visible tracks only
  virtual std::span<const core::PluginCounterValue> counter_sums() const = 0;   // run sums of the plugin counters,
                                                  // (plugin index, counter index) ascending (CH13 13.3b.4)
};
}  // namespace sim::control
