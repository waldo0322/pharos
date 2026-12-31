// SPDX-License-Identifier: MIT
// src/control/rrm/api_adapters.cpp (sim_control). The record side of the resource manager and the plugin host:
// events.csv rows of CH12 12.3.2 / 12.3.3, the dispatcher's looks.csv parts of CH12 12.5.2, the timeline/1 hash
// records of CH12 12.8.3 and the IEvalTap calls.
#include "control/rrm/api_adapters.hpp"

#include <optional>

#include "control/rrm/job.hpp"
#include "core/errors.hpp"
#include "core/records/row_builder.hpp"
#include "core/records/timeline_records.hpp"

namespace sim::control::rrm {

namespace {

using core::Cell;
using core::Source;
namespace rec = core::records;

// Columns of a token's CH12 12.3.2 row beyond t_us, event, qclass and source.
enum Col : std::uint16_t { kJob = 1, kTrack = 2, kReason = 4, kI1 = 8, kI2 = 16, kF1 = 32, kF2 = 64, kTag = 128 };

struct EventSpec {
  std::string_view token;
  std::uint16_t cols;
  std::string_view code = "";             // fixed `code` cell (PLUGIN_ERROR)
  Source warn_src = Source::DISPATCHER;   // the raising component of a warning class
  bool warning = false;
};

constexpr EventSpec kSpecs[] = {
    {"CLAMP_MIN_REVISIT", kJob | kTrack | kI1 | kI2},
    {"DEADLINE_MISS", kJob | kTrack | kI1 | kI2},
    {"JOB_DISCARD", kJob | kTrack | kReason | kI1},
    {"JOB_CANCEL", kJob | kTrack | kReason},
    {"JOB_UNSERVED", kJob | kTrack | kReason},
    {"STOP_START", kReason | kI1},
    {"STOP_END", kReason},
    {"DECISION_REPORT", kI1 | kI2 | kTag | kReason},
    {"BLOCK_START", kI1 | kI2},
    {"BLOCK_END", kI1},
    {"PLAN_REJECT", kI1 | kJob | kReason},
    {"JOB_REQUEST", kJob | kTrack | kTag | kReason | kI1 | kI2 | kF1 | kF2},
    {"JOB_UPDATE", kJob | kTrack | kI1 | kI2 | kF1 | kF2},
    {"PLAN_SUBMIT", kI1 | kI2},
    {"PLAN_UNFIX", kJob | kTrack},
    {"LOOK_START", kJob | kTrack | kI1 | kI2 | kF1 | kTag},
    {"LOOK_END", kJob | kTrack | kI1 | kI2},
    {"JOB_RELEASE", kJob | kTrack | kI1 | kI2 | kTag},
    {"PLUGIN_ERROR", kI1 | kReason | kTag, "E-PLG"},
    {"PLUGIN_COUNT", kI1 | kF1 | kTag},
    {"TRACK_ADMISSION", kTrack | kI1 | kReason},
    // Queue events written by name (CH03 3.2.1): the plugin host at delivery, the search manager at the boundary.
    {"HOOK_LOOK_COMPLETE", kTrack | kJob},
    {"HOOK_TRACK_DELETED", kTrack | kReason},
    {"HOOK_TRACK_CONFIRMED", kTrack},
    {"HOOK_JOB_DISCARDED", kTrack | kJob},
    {"FRAME_BOUNDARY", kI1},
    {"PLUGIN_TIMER", kI1 | kI2},
    // WARNING rows (CH12 12.3.2 WARNING and the bullet on W-POINTRMIN, W-POINTFOV, W-PLG): W-POINTRMIN i1 = t_p;
    // W-POINTFOV f1, f2 = the predicted angles (EQ-08-011 gives the command); W-PLG i1 = plugin index, reason = the
    // ApiStatus token, i2 = its code; tag = MDL-RRM-POINTING-v1, the "<hook>:<action>" of the refused action or
    // "admission_timeout:<TrackId>".
    {"W-POINTRMIN", kJob | kTrack | kI1 | kTag, "", Source::DISPATCHER, true},
    {"W-POINTFOV", kJob | kTrack | kF1 | kF2 | kTag, "", Source::DISPATCHER, true},
    {"W-PLG", kReason | kI1 | kI2 | kTag, "", Source::PLUGIN, true},
};

const EventSpec* spec_of(std::string_view token) noexcept {
  for (const EventSpec& s : kSpecs)
    if (s.token == token) return &s;
  return nullptr;
}

rec::TaskKind task_kind(JobKind k) noexcept { return static_cast<rec::TaskKind>(k); }

// The cells of `s` from the record, on an EventRow or a WarnArgs (same setters).
template <class B>
void put_fields(B& b, const EventSpec& s, const RrmRecord& r) {
  if ((s.cols & kTrack) != 0 && r.track_id != 0) b.track(r.track_id);
  if ((s.cols & kJob) != 0 && r.job_id != 0) b.job(r.job_id);
  if ((s.cols & kReason) != 0) b.reason(r.reason);
  if ((s.cols & kI1) != 0) b.i1(r.i1);
  if ((s.cols & kI2) != 0) b.i2(r.i2);
  if ((s.cols & kF1) != 0) b.f1(r.f1);
  if ((s.cols & kF2) != 0 && r.f2) b.f2(*r.f2);
  if ((s.cols & kTag) != 0) b.tag(r.tag);
}

std::array<Cell, kEventColumns> copy_cells(const core::RowView& v) {
  std::array<Cell, kEventColumns> c{};
  for (std::size_t i = 0; i < kEventColumns && i < v.cells.size(); ++i) c[i] = v.cells[i];
  return c;
}

}  // namespace

bool is_warning(std::string_view token) noexcept {
  const EventSpec* s = spec_of(token);
  return s != nullptr && s->warning;
}

std::array<Cell, kEventColumns> event_cells(const RrmRecord& r) {
  const EventSpec* s = spec_of(r.token);
  const std::optional<rec::Event> ev = rec::find_event(r.token);
  if (s == nullptr || (!s->warning && !ev)) {
    core::abort_run_from(Source::DISPATCHER, core::ErrorClass::RES, r.t_us, "INTERNAL", "record token {} has no row",
                         r.token);
  }
  if (s->warning) {
    rec::WarnArgs w(s->warn_src);
    put_fields(w, *s, r);
    return copy_cells(w.view());
  }
  rec::EventRow e(*ev, r.t_us);   // t_us, event, qclass, source of the 12.3.2 table
  if (!s->code.empty()) e.code(s->code);
  put_fields(e, *s, r);
  if (*ev == rec::Event::TRACK_ADMISSION && r.reason == "DEFER") e.i2(r.i2);
  return copy_cells(e.view());
}

void RrmEventsAdapter::record(const RrmRecord& r) {
  const std::array<Cell, kEventColumns> cells = event_cells(r);
  const core::RowView row{"events.csv", cells};
  if (is_warning(r.token)) {
    bus_.warn(r.token, r.t_us, row);
  } else {
    bus_.row(core::file_id::kEvents, row);
  }
}

void RrmEventsAdapter::admission(TrackId track, Time t, core::PolicyAction action, std::optional<AdmissionDetails> details) {
  if (details) {
    std::string_view reason;
    switch (action) {
      case core::PolicyAction::DEFER: reason = "DEFER"; break;
      case core::PolicyAction::ADMIT: reason = details->automatic ? "AUTO_ADMIT" : "ADMIT"; break;
      case core::PolicyAction::REJECT: reason = "REJECT"; break;
      default: return;
    }
    record({.token = "TRACK_ADMISSION", .t_us = t, .track_id = track,
            .i1 = details->owner, .i2 = details->limit, .reason = reason});
  }
  // Track termination already delivers REJECT to the evaluator.
  if (action != core::PolicyAction::REJECT) tap_.policy_action(track, t, action);
}

void RrmEventsAdapter::look_columns(const LookColumns& v) {
  namespace lk = rec::cols::looks;
  rec::RowCells<rec::cols::Looks> c;
  c.set(lk::job_id, v.job_id);
  c.set(lk::task_kind, task_kind(v.kind));
  c.set_if(lk::track_id, v.track_id != 0, v.track_id);
  c.set(lk::look_no, v.look_no);
  c.set(lk::job_state, state_token(v.state));
  c.set_if(lk::end_cause, v.end_cause != EndCause::NONE, end_cause_token(v.end_cause));
  c.set(lk::t_req_us, v.t_req_us);
  c.set(lk::release_req_us, v.release_req_us);
  c.set(lk::release_us, v.release_us);
  c.set(lk::deadline_us, v.deadline_us);
  c.set(lk::start_us, v.start_us);
  c.set(lk::end_us, v.end_us);
  c.set(lk::t_term_us, v.t_term_us);
  c.set(lk::lateness_us, v.lateness_us);
  c.set(lk::start_delay_us, v.start_delay_us);
  c.set(lk::interval_us, v.interval_us);
  c.set(lk::rel_deadline_us, v.rel_deadline_us);
  c.set(lk::k, v.k);
  c.set(lk::clamped, v.clamped);
  if (v.next) {
    c.set(lk::next_release_us, v.next->release_us);
    c.set(lk::next_deadline_us, v.next->deadline_us);
    c.set(lk::next_k, v.next->k);
    c.set(lk::next_waveform, v.next->waveform);
  } else {
    c.set_missing_range(lk::next_release_us, lk::next_waveform);
  }
  c.set(lk::n_decisions, v.n_decisions);
  constexpr std::array wf{lk::wf0, lk::wf1, lk::wf2, lk::wf3, lk::wf4, lk::wf5};
  for (std::size_t i = 0; i < wf.size(); ++i) c.set(wf[i], v.waveform[i]);
  c.set(lk::combine, static_cast<rec::Combine>(1 + static_cast<int>(v.combine)));   // CH12 code = 1 + CH07 code
  if (v.aim) {
    c.set(lk::aim_t_us, v.aim->t_us);
    c.set(lk::aim_r_m, v.aim->r_m);
    c.set(lk::aim_b_rad, v.aim->b_rad);
    c.set(lk::aim_e_rad, v.aim->e_rad);
    c.set(lk::threshold_lin, v.aim->threshold_lin);
  } else {
    c.set_missing_range(lk::aim_t_us, lk::threshold_lin);
  }
  const core::RowKey key = rec::looks_key(v.job_id, v.track_id);
  bus_.row_part(core::file_id::kLooks, key, c.part(lk::job_id, lk::threshold_lin));
  if (!v.outcome_columns) {
    c.set_missing_range(lk::detected, lk::delete_reason);
    bus_.row_part(core::file_id::kLooks, key, c.part(lk::detected, lk::delete_reason));
  }
  c.set(lk::dwell_us, v.dwell_us);
  bus_.row_part(core::file_id::kLooks, key, c.part(lk::dwell_us, lk::dwell_us));
}

void RrmEventsAdapter::job_record(const JobRecord& j, Time t, EndCause cause) {
  namespace rec = core::records;
  const rec::TimelineJobRec h{t,
                              j.id,
                              task_kind(j.kind),
                              j.track,
                              static_cast<rec::JobState>(j.state),
                              static_cast<rec::JobEndCause>(cause),
                              j.release_us,
                              j.deadline_us,
                              j.start_us,
                              j.end_us,
                              static_cast<std::uint8_t>(j.k),
                              j.clamped};
  bus_.hash_record(rec::TimelineJobRec::kStream, rec::encode(h, buf_));
  core::JobRecordView v{};
  v.job_id = j.id;
  v.kind = j.kind;
  v.track_id = j.track;
  v.request_us = j.request_us;
  v.release_req_us = j.release_req_us;
  v.release_us = j.release_us;
  v.deadline_req_us = j.deadline_req_us;
  v.deadline_us = j.deadline_us;
  v.start_us = j.start_us;
  v.end_us = j.end_us;
  v.k = j.k;
  v.dwell_us = j.dwell_us;
  for (int i = 0; i < j.k; ++i) v.waveform[i] = j.waveform;   // k <= 5 (J1)
  v.state = j.state;
  v.end_cause = static_cast<rec::JobEndCause>(cause);
  v.t_state_us = t;
  v.clamped = j.clamped;
  v.mode = j.mode;
  tap_.job_record(v);
}

void RrmEventsAdapter::clamp_record(JobId job, Time release_req_us, Time release_us) {
  tap_.clamp_record(job, release_req_us, release_us);
}

void RrmEventsAdapter::stop_record(StopKind kind, Time start_us, Time end_us) {
  namespace rec = core::records;
  const rec::TimelineStopRec h{start_us, end_us, static_cast<rec::StopKind>(kind)};
  bus_.hash_record(rec::TimelineStopRec::kStream, rec::encode(h, buf_));
  tap_.stop_record(kind, start_us, end_us);
}

void RrmEventsAdapter::reserved_block(std::uint64_t block, Time start_us, Time end_us) {
  namespace rec = core::records;
  const rec::TimelineReservedRec h{start_us, end_us, block};
  bus_.hash_record(rec::TimelineReservedRec::kStream, rec::encode(h, buf_));
  tap_.reserved_block(block, start_us, end_us);
}

void RrmEventsAdapter::decision_record(std::uint16_t plugin_index, std::uint16_t decision_kind, Time t) {
  tap_.decision_record(plugin_index, decision_kind, t);
}

void RrmEventsAdapter::before_pointing(TrackId track, Time t0, const PredictResult& pred, const Aim& aim,
                                       Time dwell_us) {
  tap_.before_pointing(track, t0, pred, core::DwellAim{aim.r_hat_m, aim.b_hat_rad, aim.e_hat_rad, dwell_us});
}

void RrmEventsAdapter::count_record(std::uint16_t plugin_index, std::string_view counter, double value) {
  namespace rec = core::records;
  const rec::TimelineCountRec h{plugin_index, counter, value};
  bus_.hash_record(rec::TimelineCountRec::kStream, rec::encode(h, buf_));
}

}  // namespace sim::control::rrm
