// SPDX-License-Identifier: MIT
// src/control/rrm/timeline.hpp (sim_control, internal). The resource manager of CH08: job model and state machine
// (8.2), single-beam non-preemptive timeline with its engine procedures (8.3, Algorithms 8.1, 8.3 - 8.11, 8.13, 8.14,
// 8.17, 8.18), pointing (8.3a), default dispatch (8.4), periodic releases (8.5), search load as beam-time
// occupation (8.8, SCHEDULED and RESERVED), thresholds (8.10), host jobs (8.12), decision overhead
// (8.13, ZERO and the experimental HOLD-DECLARED and RESERVE-ONLY) and accounting (8.15). It implements
// control::IResourceManager (CH02 2.4.3). The PLANNED timeline (8.3.5) keeps its code; the registry
// does not offer the variant in this version.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "control/control_api.hpp"
#include "control/rrm/accounting.hpp"
#include "control/rrm/job_table.hpp"
#include "control/rrm/look_slot.hpp"
#include "control/rrm/plan.hpp"
#include "control/rrm/rrm_config.hpp"
#include "control/rrm/rrm_ports.hpp"
#include "control/rrm/threshold.hpp"
#include "core/engine.hpp"

namespace sim::control::rrm {

class TrackSourceAdapter;
class RrmEventsAdapter;

// Values Algorithm 8.1 would give a request, and the first failing status of its own checks (ERR_ALREADY_STARTED
// for a RUNNING basis job, ERR_OUT_OF_RANGE for x <= max(r, t)). The plugin host runs the 8.6a.1 checks in table
// order and reads these where the table needs them.
struct RequestPreview {
  plugin::ApiStatus status = plugin::ApiStatus::OK;
  Time r_req = kNoTime, r = kNoTime, d = kNoTime, x = kNoTime;
};

// Values Algorithm 8.17 would give an update of the unstarted TRACK job of a track.
struct UpdatePreview {
  Time r_req = kNoTime, r = kNoTime, d = kNoTime, x = kNoTime, latest_start = kNoTime;
  int k = 0;
};

// Antenna time of a look: the length of its dwells (EQ-06-092), C_J (EQ-08-001) and the predicted range that the
// length was chosen for. No range: the length was not chosen by a range.
struct LookCost {
  Time dwell_us = 0;
  Time exec_us = 0;
  std::optional<double> range_m;
};

class ResourceManager final : public control::IResourceManager {
 public:
  // Product form (CH02 2.4.6 member 9): the track side and the record side through the CH02 interfaces.
  ResourceManager(const RrmConfig& cfg, core::IEventSink& queue, control::ITracker& tracker,
                  control::ITrackManager& tracks, core::IEvalTap& tap, core::IRecordSink& bus);
  // Over the internal seams (unit tests record through them).
  ResourceManager(const RrmConfig& cfg, core::IEventSink& queue, ITrackSource& tracks, IRrmEvents& events);
  ~ResourceManager() override;
  ResourceManager(const ResourceManager&) = delete;
  ResourceManager& operator=(const ResourceManager&) = delete;

  // ---- control::IResourceManager ----
  void connect(control::IDispatchHook& dispatch_hook, control::IHookSink& hook_sink) override;
  void enqueue_initial_items() override;                                // CH03 3.3.2 step 5
  [[nodiscard]] bool stale(const core::QueueItem& item) const override; // JOB_RELEASE / JOB_EXPIRE version rule
  void on_track_init(TrackId, Time now) override;                       // TRACK_INIT: first INIT job (EQ-08-030)
  void on_job_release(JobId, std::uint32_t version, Time now) override; // Algorithm 8.3
  void on_job_expire(JobId, std::uint32_t version, Time now) override;  // Algorithm 8.13
  core::DispatchResult dispatch(Time now) override;                     // Algorithm 8.4, CH03 step (b)
  [[nodiscard]] const control::StartedLook* started_look() const override;
  [[nodiscard]] bool idle_hook_due(Time now) override;                  // CH03 step (c): sets idle_called
  void on_look_end_host(JobId, Time now) override;                      // Algorithm 8.6 (a)
  void search_next(JobId, Time now) override;                           // Algorithm 8.6 (c) -> Algorithm 8.7
  // RESERVED_BLOCK_START / _END (Algorithms 8.10, 8.11), OVERHEAD_END (8.9), FRAME_BOUNDARY search-manager part (8.8.1).
  void on_block_or_frame(std::uint16_t kind, std::uint64_t n, Time now) override;
  void on_scenario_end(Time t_end) override;                            // CH03 3.3.3 SCENARIO_END step 3
  [[nodiscard]] std::optional<plugin::JobView> job(JobId id) const override;   // host view, track not masked
  [[nodiscard]] std::span<const plugin::JobView> host_jobs() const override;
  // looks.csv (CH12 12.5.1, 12.5.2): the dispatcher's columns 2 - 37 and 126 of the row of `job`, and 38 - 97 empty
  // for a job without a LookOutcome (every job but a DONE TRACK, INIT or CONFIRM look), through IRecordSink::row_part
  // with looks_key(job, its TrackId). The terminal processing of a job runs from its JOB record
  // (IEvalTap::job_record) to this call: next_* is the first job requested for the same track in that span,
  // n_decisions the report_decision calls in it. A job without an open row (none, written already, or left from an
  // earlier microsecond) is E-RES INTERNAL.
  void fill_look_row(JobId job, Time now) override;
  // ---- control::IHostJobSink (host job manager, 8.12) ----
  JobId request_host_look(TrackId, plugin::JobKind kind, Time now) override;   // INIT or CONFIRM
  void cancel_jobs_of_track(TrackId, Time now) override;                // Algorithm 8.18, cause TRACK_END
  [[nodiscard]] TrackId running_look_track() const override;

  // ---- plugin action effects (8.6a.1); the plugin host has run every check of the action table ----
  [[nodiscard]] RequestPreview preview_request(const plugin::LookRequest& req, Time now) const;
  JobId request_look(const plugin::LookRequest& req, Time now);         // Algorithm 8.1
  [[nodiscard]] UpdatePreview preview_update(TrackId, const plugin::PendingUpdate& upd, Time now) const;
  void update_pending(TrackId, const plugin::PendingUpdate& upd, Time now);   // Algorithm 8.17
  // Cost of a look of k dwells with the effective release r, at the time now: the length follows the range of the
  // track predicted for max(r, now). It has no effect on the track, the records or the counters. A search look and a
  // run with one length use the shortest dwell without a prediction. A prediction that gives no range leads to the
  // longest dwell.
  [[nodiscard]] LookCost look_cost(JobKind kind, TrackId track, Time r, int k, Time now) const;
  // The same for the unstarted job j after an update to the effective release r and k dwells: the length changes only
  // with the release.
  [[nodiscard]] LookCost updated_cost(const JobRecord& j, Time r, int k, Time now) const;
  void cancel_pending(TrackId, Time now);                               // Algorithm 8.18, cause PLUGIN
  [[nodiscard]] PlanVerdict plan_conflicts(std::span<const plugin::PlanEntry> entries, Time now) const;   // EQ-08-007
  void submit_plan(std::span<const plugin::PlanEntry> entries, std::uint16_t plugin_index, Time now);   // 8.3.5
  void reject_plan(const PlanVerdict& v, std::uint16_t plugin_index, Time now);                       // PLAN_REJECT
  // report_decision effect (8.13.1): wcet_us is the declared WCET of that decision kind (metadata copy after init).
  void report_decision(std::uint16_t plugin_index, std::uint16_t kind, std::string_view kind_name, Time wcet_us,
                       Time now);

  // Jobs with a JOB record whose looks.csv columns are not written yet (0 between two processings, apart from a DONE
  // look waiting for its HOOK_LOOK_COMPLETE).
  [[nodiscard]] std::size_t open_look_rows() const noexcept { return open_rows_.size(); }

  // ---- read access (TimelineView, plugin host checks) ----
  [[nodiscard]] const RrmConfig& config() const noexcept { return cfg_; }
  [[nodiscard]] const JobTable& jobs() const noexcept { return jobs_; }
  [[nodiscard]] const JobRecord* record(JobId id) const noexcept { return jobs_.find(id); }
  [[nodiscard]] const JobRecord* unstarted_of(const TaskKey& task) const noexcept { return jobs_.unstarted_of(task); }
  [[nodiscard]] const JobRecord* running_job() const noexcept;
  [[nodiscard]] bool track_look_running(TrackId) const noexcept;        // a look of this track is RUNNING
  [[nodiscard]] std::optional<Time> s_prev(TrackId) const;
  [[nodiscard]] BeamState beam() const noexcept { return beam_; }
  [[nodiscard]] Time busy_until(Time now) const noexcept;               // u(t) of 8.3.1
  [[nodiscard]] Time pending_overhead_us() const noexcept { return w_pending_; }
  [[nodiscard]] Time declared_overhead_us() const noexcept { return o_decl_; }   // O^decl of EQ-08-032
  [[nodiscard]] std::uint64_t decision_reports() const noexcept { return n_reports_; }
  [[nodiscard]] plugin::OccupancyUs occupancy(Time now) const { return occ_.at(now); }
  [[nodiscard]] std::span<const plugin::StopRecord> stops() const noexcept { return stops_; }
  [[nodiscard]] Time next_block_start(Time now) const;                  // nominal, not cut at T_end; kNoTime unless RESERVED
  [[nodiscard]] double rho_search() const noexcept { return rrm::rho_search(cfg_); }   // EQ-08-025
  [[nodiscard]] const ThresholdTable& thresholds() const noexcept { return thresholds_; }
  [[nodiscard]] int k_decl(TrackId) const;                              // TrackView.k_decl (8.2.5)

  // Tests can supply a previous start time without dispatching the preceding look.
  void seed_s_prev(TrackId track, Time s_prev_us) { s_prev_[track] = s_prev_us; }

 private:
  struct NewJob {
    JobKind kind = JobKind::TRACK;
    TrackId track = 0;
    std::uint64_t task_id = 0;
    ReleaseMode mode = ReleaseMode::EXPLICIT;
    Time r_req = kNoTime, d = kNoTime, x = kNoTime, latest_start = kNoTime, period = kNoTime;
    int k = 1;
    double weight = 1.0;
    std::int32_t cell = -1;
  };
  JobRecord& create_job(const NewJob& nj, Time now);                    // Algorithm 8.1 from "J <- new JobRecord"
  void revise(JobRecord& j, Time now);                                  // Algorithm 8.14
  void cancel(JobRecord& j, EndCause cause, Time now);                  // Algorithm 8.18
  void unfix(JobRecord& j, Time now);                                   // PLAN_UNFIX part
  void erase_fix(const JobRecord& j);                                   // fixed_ entry of j, if j holds it
  [[nodiscard]] bool eligible(const JobRecord& j, Time t) const;        // EQ-08-004
  [[nodiscard]] Time beta(Time t) const;                                // EQ-08-006, cut at T_end
  [[nodiscard]] Time psi(Time t) const noexcept;                        // next fixed start >= t
  JobRecord* select(const std::vector<JobRecord*>& eligible_jobs, Time t);   // 8.4 SELECT
  void start_look(JobRecord& j, Time t);                                // Algorithm 8.5
  void start_stop(StopKind kind, Time t, Time w);                       // Algorithm 8.8
  void fill_pointing(JobRecord& j, Time t);                             // 8.3a for TRACK, INIT, CONFIRM
  // EQ-08-008 at the prediction time t_p, with the warnings of 8.3a.1 and 8.3a.2 recorded at the processing time now.
  [[nodiscard]] Aim aim_for(const JobRecord& j, Time t_p, Time now, PredictResult* pred_out);
  void search_next_task(std::uint64_t cell_task, const JobRecord* prev, Time now);   // Algorithm 8.7
  void on_frame_boundary(std::uint64_t m, Time now);
  void on_block_start(std::uint64_t m, Time now);                       // Algorithm 8.10
  void rec(RrmRecord r) { events_.record(r); }
  // JOB record and tap call of a terminal (or, at T_end, unserved) job; opens its looks.csv row (look_rows.cpp).
  void job_out(const JobRecord& j, Time t, EndCause cause);
  void note_request(const JobRecord& j, Time now);                      // next_* of the open rows of its track
  void note_decision(Time now);                                         // n_decisions of the open rows
  [[nodiscard]] double class_weight(TrackId) const;

  std::unique_ptr<TrackSourceAdapter> own_tracks_;   // product form only; declared first: the references below bind
  std::unique_ptr<RrmEventsAdapter> own_events_;     // to them
  RrmConfig cfg_;
  core::IEventSink& queue_;
  ITrackSource& tracks_;
  IRrmEvents& events_;
  control::IDispatchHook* hook_ = nullptr;
  control::IHookSink* hook_sink_ = nullptr;
  ThresholdTable thresholds_;
  JobTable jobs_;
  std::map<TrackId, Time> s_prev_;          // most recent started look of the track (INIT, CONFIRM, TRACK)
  std::map<TrackId, Time> last_host_start_; // most recent started host look of the track (EQ-08-030 s_n)
  BeamState beam_ = BeamState::FREE;
  Time busy_until_ = 0;                     // end of the current look, stop or block
  bool idle_called_ = false;
  JobId running_ = 0;
  Time w_pending_ = 0;                      // W (8.13)
  Time o_decl_ = 0;                         // O^decl (EQ-08-032)
  std::uint64_t n_reports_ = 0;
  std::vector<plugin::StopRecord> stops_;
  std::map<Time, JobId> fixed_;             // fixed start -> job (unstarted fixed jobs, PLANNED)
  Occupancy occ_;
  LookSlot slot_;
  bool look_started_ = false;               // the last STARTED / NOT_STARTED dispatch() started a look
  mutable std::vector<plugin::JobView> host_jobs_;   // buffer of host_jobs()
  struct OpenLookRow {                      // a job in its terminal processing (CH12 12.5.1)
    JobId job = 0;
    EndCause cause = EndCause::NONE;        // end_cause of its JOB record
    Time t_term_us = kNoTime;               // time of its JOB record
    JobId next = 0;                         // first job requested for the same track since then
    std::int64_t n_decisions = 0;           // report_decision calls since then
  };
  std::vector<OpenLookRow> open_rows_;      // JOB record order
  std::map<TrackId, std::int64_t> looks_started_;   // executed looks per track (look_no)
};

}  // namespace sim::control::rrm
