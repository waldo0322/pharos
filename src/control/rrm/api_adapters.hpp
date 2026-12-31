// SPDX-License-Identifier: MIT
// src/control/rrm/api_adapters.hpp (sim_control, internal). The internal seams of rrm_ports.hpp over the CH02
// interfaces: TrackSourceAdapter over control::ITracker and control::ITrackManager (CH02 2.4.3), RrmEventsAdapter
// over core::IEvalTap and core::IRecordSink (CH02 2.4.4). The product forms of ResourceManager and PluginHost build
// and own one of each.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "control/control_api.hpp"
#include "control/rrm/rrm_ports.hpp"
#include "core/records/record_writer.hpp"
#include "core/records/row_view.hpp"
#include "core/services.hpp"

namespace sim::control::rrm {

class TrackSourceAdapter final : public ITrackSource {
 public:
  TrackSourceAdapter(control::ITracker& tracker, control::ITrackManager& tracks) : tracker_(tracker), tracks_(tracks) {}
  const TrackView* view(TrackId id) const override { return tracks_.view(id); }
  PredictResult predict_state(TrackId id, Time t) const override { return tracker_.predict_state(id, t); }
  PosCovResult predict_pos_cov(TrackId id, Time t) const override { return tracker_.predict_pos_cov(id, t); }
  Vec<3> accel_estimate(TrackId id, Time t) const override { return tracker_.accel_estimate(id, t); }
  SnrPlan expected_snr_db(TrackId id, std::int8_t wf, std::int8_t k, Time t) const override {
    return tracker_.expected_snr_db(id, wf, k, t);
  }
  double plan_pd(TrackId id, std::int8_t wf, std::int8_t k, Time t, std::uint8_t basis) const override {
    return tracker_.plan_pd(id, wf, k, t, basis);
  }
  void terminate_by_policy(TrackId id, core::PolicyAction action, Time now) override {
    tracks_.terminate_by_policy(id, action, now);
  }

 private:
  control::ITracker& tracker_;
  control::ITrackManager& tracks_;
};

inline constexpr std::size_t kEventColumns = 17;   // events.csv (CH12 12.3.3)

// True for the warning classes this unit raises (W-POINTFOV, W-POINTRMIN, W-PLG): they go to IRecordSink::warn.
[[nodiscard]] bool is_warning(std::string_view token) noexcept;

// The 17 events.csv cells of one record, made with the log unit's row builders (core/records/row_builder.hpp): t_us,
// event, qclass and source from the CH12 12.3.2 table (core::records::kEvents), the other columns that the table
// fills for the token, every other cell missing. A JobId or TrackId of 0 (none: a SEARCH job has no track) is a
// missing cell. For a warning the cells are the warn() arguments (core::records::WarnArgs): source, IDs and fields;
// the bus sets run, t_us, event and code. Column 1 (run) is left empty: the bus fills it (CH12 12.0.3).
// Text cells refer to the record's text members and to static tables. Ends the run E-RES INTERNAL for a token this
// unit does not make.
[[nodiscard]] std::array<core::Cell, kEventColumns> event_cells(const RrmRecord& r);

class RrmEventsAdapter final : public IRrmEvents {
 public:
  RrmEventsAdapter(core::IEvalTap& tap, core::IRecordSink& bus) : tap_(tap), bus_(bus) {}
  // events.csv row, or IRecordSink::warn for a warning class.
  void record(const RrmRecord& r) override;
  // looks.csv parts with looks_key(job, track): columns 2 - 37, 38 - 97 (all empty) unless outcome_columns, and 126.
  void look_columns(const LookColumns& v) override;
  // timeline/1 JOB record, then IEvalTap::job_record.
  void job_record(const JobRecord& j, Time t, EndCause cause) override;
  void clamp_record(JobId job, Time release_req_us, Time release_us) override;
  // timeline/1 STOP record, then IEvalTap::stop_record.
  void stop_record(StopKind kind, Time start_us, Time end_us) override;
  // timeline/1 RESERVED record, then IEvalTap::reserved_block.
  void reserved_block(std::uint64_t block, Time start_us, Time end_us) override;
  void decision_record(std::uint16_t plugin_index, std::uint16_t decision_kind, Time t) override;
  void before_pointing(TrackId track, Time t0, const PredictResult& pred, const Aim& aim, Time dwell_us) override;
  // timeline/1 COUNT record.
  void count_record(std::uint16_t plugin_index, std::string_view counter, double value) override;
  void admission(TrackId track, Time t, core::PolicyAction action, std::optional<AdmissionDetails> details = {}) override;

 private:
  core::IEvalTap& tap_;
  core::IRecordSink& bus_;
  core::records::RecordBuffer buf_;
};

}  // namespace sim::control::rrm
