// SPDX-License-Identifier: MIT
// src/control/rrm/rrm_ports.hpp (sim_control, internal). The internal seams of the resource manager and the plugin
// host towards the track side and the record side. The product reaches them through the CH02 2.4.3 / 2.4.4
// interfaces (control::ITracker, control::ITrackManager, core::IEvalTap, core::IRecordSink) by the adapters of
// api_adapters.hpp; the unit tests implement them directly and record what passes through them.
#pragma once

#include <cstdint>

#include <pharos/plugin_api.hpp>
#include <pharos/track_view.hpp>

#include "control/rrm/rrm_types.hpp"
#include "core/services.hpp"

namespace sim::control::rrm {

struct JobRecord;

struct AdmissionDetails {
  std::uint16_t owner;
  Time limit = kNoTime;  // absolute timeout for DEFER
  bool automatic = false;
};

using IEventQueue = core::IEventSink;   // the engine queue (CH02 2.4.4); RunContext forwards to Engine::enqueue

// Track side seen by the resource manager and the plugin host: control::ITracker plus ITrackManager::view and
// terminate_by_policy. Host side: INIT tracks are included; the plugin host filters what plugins see (8.6.4).
class ITrackSource {
 public:
  virtual ~ITrackSource() = default;
  virtual const TrackView* view(TrackId) const = 0;                         // nullptr if not live
  virtual PredictResult predict_state(TrackId, Time t_us) const = 0;        // pure; REQ-TRK-003
  virtual PosCovResult predict_pos_cov(TrackId, Time t_us) const = 0;
  virtual Vec<3> accel_estimate(TrackId, Time t_us) const = 0;
  virtual SnrPlan expected_snr_db(TrackId, std::int8_t waveform, std::int8_t k, Time t_us) const = 0;
  virtual double plan_pd(TrackId, std::int8_t waveform, std::int8_t k, Time t_us, std::uint8_t basis) const = 0;
  // L3 drop (SHED) and reject (REJECT) after the host's checks; termination order of CH02 2.3.2. Track management
  // writes the TRACK_DELETE tag and the TRACK_SHED / TRACK_REJECT row from its own configuration (CH12 12.3.2).
  virtual void terminate_by_policy(TrackId, core::PolicyAction, Time now) = 0;
};

// Records of the resource manager and the plugin host: the events.csv rows of CH08 8.5.2 / CH12 12.3.2 (and the
// warnings W-POINTFOV, W-POINTRMIN, W-PLG), the dispatcher's looks.csv columns (CH12 12.5.2), the timeline/1 hash
// records with their IEvalTap calls (CH12 12.8.3, CH02 2.4.4), and the other IEvalTap calls. Default bodies do
// nothing.
class IRrmEvents {
 public:
  virtual ~IRrmEvents() = default;
  virtual void record(const RrmRecord&) {}
  // looks.csv columns 2 - 37 and 126 of one job, and 38 - 97 empty unless track management sends them (LookColumns).
  virtual void look_columns(const LookColumns&) {}
  // timeline/1 JOB record and IEvalTap::job_record; cause = end_cause of the record (SCENARIO_END for JOB_UNSERVED).
  virtual void job_record(const JobRecord&, Time /*t*/, EndCause /*cause*/) {}
  virtual void clamp_record(JobId, Time /*release_req_us*/, Time /*release_us*/) {}
  virtual void stop_record(StopKind, Time /*start_us*/, Time /*end_us*/) {}       // timeline/1 STOP + tap
  virtual void reserved_block(std::uint64_t /*block*/, Time /*start_us*/, Time /*end_us*/) {}   // RESERVED + tap
  virtual void decision_record(std::uint16_t /*plugin_index*/, std::uint16_t /*decision_kind*/, Time) {}
  virtual void before_pointing(TrackId, Time /*t0*/, const PredictResult&, const Aim& /*first dwell aim*/,
                               Time /*dwell_us*/) {}
  // timeline/1 COUNT record of one plugin counter at the normal end of the run (CH12 12.8.4).
  virtual void count_record(std::uint16_t /*plugin_index*/, std::string_view /*counter*/, double /*value*/) {}
  // Committed transitions of a deferred admission. Only DEFER carries an absolute limit.
  virtual void admission(TrackId, Time, core::PolicyAction, std::optional<AdmissionDetails> = {}) {}
};

}  // namespace sim::control::rrm
