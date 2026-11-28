// SPDX-License-Identifier: MIT
// src/control/trackmgmt/track_management.hpp (sim_control). The tracker and track management of the product as one
// object: it implements control::ITrackManager, control::ITracker and core::IPredictService
// (CH02 2.4.3, 2.4.4) over the unit's TrackManager, and is the one implementation of TrackManagerSink that turns the
// manager's outputs into queue items (core::IEventSink), plug-in host hooks (control::IHookSink), host jobs
// (control::IHostJobSink), evaluator notifications (core::IEvalTap), track/1 hash records, events.csv rows and its
// parts of the multi-producer CSV rows (core::IRecordSink, CH12 12.4.2, 12.5.2, 12.5.4, 12.6.1):
//   looks.csv 38 - 97        key looks_key(job, track), in the LOOK_END of every TRACK, INIT and CONFIRM look
//   detections.csv 24 - 25   key detection_key(det), at the end of on_look_end, every detection of the LookReturn
//   updates.csv 2 - 50       key update_key(track, first det), in APPLY_UPDATE before IEvalTap::track_record(UPDATE)
//   tracks.csv 2 - 20, 32    key tracks_key(track), as the last output of the track's termination
// It never closes a row: RunContext does.
// It is built as member 5 of RunContext (CH02 2.4.6), which is also member 8; connect() is called by RunContext::wire().
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include <pharos/plugin_api.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "control/control_api.hpp"
#include "control/tracker/tracker_config.hpp"
#include "control/trackmgmt/track_manager.hpp"
#include "core/records/record_writer.hpp"
#include "core/services.hpp"

namespace sim::control {

class TrackManagement final : public ITrackManager, public ITracker, public core::IPredictService {
 public:
  TrackManagement(const TrackerConfig& cfg, const plugin::RadarView& radar, std::span<const ClassParams> classes,
                  core::IEventSink& events, core::IEvalTap& tap, core::IRecordSink& bus);
  TrackManagement(const TrackManagement&) = delete;
  TrackManagement& operator=(const TrackManagement&) = delete;

  // ITrackManager
  void connect(IHostJobSink& jobs, IHookSink& hooks) override;
  void on_cue(const core::Cue& cue, Time now) override;
  void on_track_init(TrackId id, Time now) override;
  void on_look_end(const LookExec& exec, const core::LookReturn& ret, Time now) override;
  void on_track_confirm(TrackId id, Time now) override;
  // tracks.csv n_cancelled and n_discarded (CH12 12.6.1): CANCELLED and DISCARDED records of a live track are
  // counted, including those of the cancellations at its termination (control::ITrackManager::on_job_end).
  void on_job_end(const core::JobRecordView& r) override { tm_.on_job_end(r.track_id, r.state); }
  void on_tm_tick(Time now) override;
  void on_scenario_end(Time t_end) override;
  void terminate_by_policy(TrackId id, core::PolicyAction action, Time now) override;
  const TrackView* view(TrackId id) const override;
  std::span<const TrackId> live_tracks() const override;
  InitPhase init_phase(TrackId id) const override;

  // ITracker
  PredictResult predict_state(TrackId id, Time t_us) const override;
  PosCovResult predict_pos_cov(TrackId id, Time t_us) const override;
  Vec<3> accel_estimate(TrackId id, Time t_us) const override;
  SnrPlan expected_snr_db(TrackId id, std::int8_t waveform, std::int8_t k, Time t_us) const override;
  double plan_pd(TrackId id, std::int8_t waveform, std::int8_t k, Time t_us, std::uint8_t basis) const override;

  // core::IPredictService
  std::optional<PredictResult> predict(TrackId id, Time t_us) const override;
  std::optional<Vec<3>> accel(TrackId id, Time t_us) const override;

  // The concrete manager: the gate threshold gamma3, set_k_decl, tests.
  [[nodiscard]] TrackManager& manager() noexcept { return tm_; }
  [[nodiscard]] const TrackManager& manager() const noexcept { return tm_; }

 private:
  class Outputs final : public TrackManagerSink {
   public:
    Outputs(const TrackerConfig& cfg, core::IEventSink& events, core::IEvalTap& tap, core::IRecordSink& bus) noexcept
        : cfg_(cfg), events_(events), tap_(tap), bus_(bus) {}
    void connect(IHostJobSink& jobs, IHookSink& hooks) noexcept {
      jobs_ = &jobs;
      hooks_ = &hooks;
    }

    void enqueue_track_init(TrackId id, Time t) override;
    void enqueue_track_confirm(TrackId id, Time t) override;
    void enqueue_hook_look_complete(const LookOutcome& o, Time t) override;
    void enqueue_hook_track_confirmed(const TrackView& v, Time t) override;
    void enqueue_hook_track_deleted(TrackId id, EndReason r, Time t) override;
    JobId request_host_look(TrackId id, LookKind k, Time t) override;
    void cancel_jobs_of_track(TrackId id, Time t) override;
    void track_record(const TrackRecord& r) override;
    void before_track_removed(TrackId id, Time t, EndReason r) override;
    void policy_action(TrackId id, Time t, EndReason r) override;
    void track_end(const TrackEndRecord& r) override;
    void track_closed(const Track& c, EndReason reason, Time t) override;
    void look_outcome(const LookOutcome& o, const LookFacts& f) override;
    void look_of_ended_track(JobId job, TrackId id, Time t) override;
    void detection_use(DetectionId det, core::records::Assoc assoc, TrackId id, Time t) override;
    void unassociated(DetectionId det, JobId job, Time t) override;
    void pdest_update(TrackId id, Time t, std::int32_t n_window, double u_hat_db, double u_lb_db,
                      std::int64_t iterations) override;
    void warn(std::string_view w_class, TrackId id, Time t) override;
    bool look_running(TrackId id) const override;

   private:
    [[nodiscard]] IHostJobSink& jobs(Time t) const;
    [[nodiscard]] IHookSink& hooks(Time t) const;
    template <class R>
    void hash(const R& rec);
    void update_rows(const TrackRecord& r);
    void update_part(const TrackRecord& r);

    const TrackerConfig& cfg_;
    core::IEventSink& events_;
    core::IEvalTap& tap_;
    core::IRecordSink& bus_;
    IHostJobSink* jobs_ = nullptr;
    IHookSink* hooks_ = nullptr;
    core::records::RecordBuffer buf_;
  };

  RadarInfoOverView radar_;
  Outputs out_;
  TrackManager tm_;
};

}  // namespace sim::control
