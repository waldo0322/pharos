// SPDX-License-Identifier: MIT
// src/control/trackmgmt/track_management.cpp (sim_control). The CH02 2.4.3 / 2.4.4 interfaces of the tracker and track
// management, the record and row output of CH07 7.13.4 (CH12 12.3.2, 12.8.3, 12.8.4) and the row parts of
// CH12 12.4.2, 12.5.2, 12.5.4 and 12.6.1.
#include "control/trackmgmt/track_management.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/errors.hpp"
#include "core/event_queue.hpp"
#include "core/records/codes.hpp"
#include "core/records/log_codes.hpp"
#include "core/records/row_builder.hpp"
#include "core/records/track_records.hpp"

namespace sim::control {

namespace {

namespace rec = core::records;
namespace lk = rec::cols::looks;
namespace dt = rec::cols::detections;
namespace up = rec::cols::updates;
namespace tk = rec::cols::tracks;
using core::Source;
using rec::Event;
using rec::EventRow;

constexpr std::int64_t kGateDim = 3;   // dimension of d2_c, the statistic on the combined prediction (EQ-07-032)

// The handle i columns after `first`, for the runs of columns written in a loop (x .. v, cov_00 .. cov_55, mu_*).
template <class F, class T, bool N>
constexpr rec::Col<F, T, N> nth(rec::Col<F, T, N> first, std::size_t i) noexcept {
  return rec::Col<F, T, N>{static_cast<std::uint16_t>(first.no + i)};
}
static_assert(lk::v_u_mps.no == lk::x_e_m.no + 5 && lk::cov_00.no == lk::v_u_mps.no + 1 &&
                  lk::cov_55.no == lk::cov_00.no + 20 && lk::mu_0.no == lk::cov_55.no + 1 &&
                  lk::mu_2.no == lk::mu_0.no + 2,
              "looks.csv posterior columns are contiguous in EQ-12-005 order");
static_assert(up::v_u_mps.no == up::x_e_m.no + 5 && up::cov_00.no == up::v_u_mps.no + 1 &&
                  up::cov_55.no == up::cov_00.no + 20,
              "updates.csv posterior columns are contiguous in EQ-12-005 order");

std::string_view confirm_token(ConfirmVariant v) noexcept {   // MDL-TRK-CONFIRM-v1 variant names (7.7.5)
  switch (v) {
    case ConfirmVariant::IMMEDIATE: return "IMMEDIATE";
    case ConfirmVariant::M_OF_N: return "M-OF-N";
    case ConfirmVariant::EXISTENCE: return "EXISTENCE";
  }
  return "IMMEDIATE";
}

std::string_view mode_token(ModeId m) noexcept {   // the mode tokens of MDL-TRK-IMM-v1 (CH12 12.3.2 TRACK_UPDATE tag)
  switch (m) {
    case ModeId::CV: return "CV";
    case ModeId::CT: return "CT";
    case ModeId::CA: return "CA";
    case ModeId::NONE: break;
  }
  return "";
}

rec::TrackEndReason end_code(EndReason r) noexcept {   // EndReason codes = CH12 track_end_reason (CH07 7.13.5)
  return static_cast<rec::TrackEndReason>(static_cast<std::uint16_t>(r));
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
// TrackManagement

TrackManagement::TrackManagement(const TrackerConfig& cfg, const plugin::RadarView& radar,
                                 std::span<const ClassParams> classes, core::IEventSink& events, core::IEvalTap& tap,
                                 core::IRecordSink& bus)
    : radar_(radar), out_(cfg, events, tap, bus), tm_(cfg, radar_, classes) {
  tm_.connect(out_);
}

void TrackManagement::connect(IHostJobSink& jobs, IHookSink& hooks) { out_.connect(jobs, hooks); }
void TrackManagement::on_cue(const core::Cue& cue, Time now) { tm_.on_cue(cue, now); }
void TrackManagement::on_track_init(TrackId id, Time now) { tm_.on_track_init(id, now); }
void TrackManagement::on_look_end(const LookExec& exec, const core::LookReturn& ret, Time now) {
  tm_.on_look_end(exec, ret, now);
}
void TrackManagement::on_track_confirm(TrackId id, Time now) { tm_.on_track_confirm(id, now); }
void TrackManagement::on_tm_tick(Time now) { tm_.on_tm_tick(now); }
void TrackManagement::on_scenario_end(Time t_end) { tm_.on_scenario_end(t_end); }
void TrackManagement::terminate_by_policy(TrackId id, core::PolicyAction action, Time now) {
  tm_.terminate_by_policy(id, action == core::PolicyAction::SHED ? EndReason::SHED : EndReason::REJECT, now);
}
const TrackView* TrackManagement::view(TrackId id) const { return tm_.view(id); }
std::span<const TrackId> TrackManagement::live_tracks() const { return tm_.live_tracks(); }
InitPhase TrackManagement::init_phase(TrackId id) const { return tm_.init_phase(id); }

PredictResult TrackManagement::predict_state(TrackId id, Time t_us) const { return tm_.predict_state(id, t_us); }
PosCovResult TrackManagement::predict_pos_cov(TrackId id, Time t_us) const { return tm_.predict_pos_cov(id, t_us); }
Vec<3> TrackManagement::accel_estimate(TrackId id, Time t_us) const { return tm_.accel_estimate(id, t_us); }
SnrPlan TrackManagement::expected_snr_db(TrackId id, std::int8_t waveform, std::int8_t k, Time t_us) const {
  return tm_.expected_snr_db(id, waveform, k, t_us);
}
double TrackManagement::plan_pd(TrackId id, std::int8_t waveform, std::int8_t k, Time t_us, std::uint8_t basis) const {
  return tm_.plan_pd(id, waveform, k, t_us, basis);
}

std::optional<PredictResult> TrackManagement::predict(TrackId id, Time t_us) const {
  if (tm_.track(id) == nullptr) return std::nullopt;
  return tm_.predict_state(id, t_us);
}
std::optional<Vec<3>> TrackManagement::accel(TrackId id, Time t_us) const {
  if (tm_.track(id) == nullptr) return std::nullopt;
  return tm_.accel_estimate(id, t_us);
}

// ---------------------------------------------------------------------------------------------------------------------
// Outputs: TrackManagerSink of the product

IHostJobSink& TrackManagement::Outputs::jobs(Time t) const {
  if (jobs_ == nullptr)
    core::abort_run_from(Source::TRACK_MGMT, core::ErrorClass::RES, t, "INTERNAL", "track management not connected");
  return *jobs_;
}

IHookSink& TrackManagement::Outputs::hooks(Time t) const {
  if (hooks_ == nullptr)
    core::abort_run_from(Source::TRACK_MGMT, core::ErrorClass::RES, t, "INTERNAL", "track management not connected");
  return *hooks_;
}

template <class R>
void TrackManagement::Outputs::hash(const R& r) {
  const rec::EncodedRecord e = rec::encode_record(r, buf_);
  bus_.hash_record(e.stream, e.bytes);
}

void TrackManagement::Outputs::enqueue_track_init(TrackId id, Time t) {
  events_.enqueue(core::make_item(core::EventKind::TRACK_INIT, t, id));
}

void TrackManagement::Outputs::enqueue_track_confirm(TrackId id, Time t) {
  events_.enqueue(core::make_item(core::EventKind::TRACK_CONFIRM, t, id));
}

void TrackManagement::Outputs::enqueue_hook_look_complete(const LookOutcome& o, Time t) {
  hooks(t).hook_look_complete(o, t);
}

void TrackManagement::Outputs::enqueue_hook_track_confirmed(const TrackView& v, Time t) {
  hooks(t).hook_track_confirmed(v, t);
}

void TrackManagement::Outputs::enqueue_hook_track_deleted(TrackId id, EndReason r, Time t) {
  hooks(t).hook_track_deleted(id, r, t);
}

JobId TrackManagement::Outputs::request_host_look(TrackId id, LookKind k, Time t) {
  // LookKind and plugin::JobKind have the same codes (TRACK 1, INIT 2, CONFIRM 3; CH07 7.13.5).
  return jobs(t).request_host_look(id, static_cast<plugin::JobKind>(static_cast<std::uint8_t>(k)), t);
}

void TrackManagement::Outputs::cancel_jobs_of_track(TrackId id, Time t) { jobs(t).cancel_jobs_of_track(id, t); }

void TrackManagement::Outputs::update_rows(const TrackRecord& r) {
  // CH12 12.3.2 TRACK_UPDATE: one row per detection the update used, dwell order; i2 empty for an ACQUIRE fix; f1 =
  // d2_c. f2 = d2_g and tag = the deciding mode only when the gate form is not COMBINED and the track has two or more
  // modes (the record then names a deciding mode); both empty otherwise.
  for (std::size_t i = 0; i < r.det_ids.size(); ++i) {
    EventRow row(Event::TRACK_UPDATE, r.proc_us);
    row.track(r.track).det(r.det_ids[i]).i1(r.opportunistic ? 1 : 0).f1(r.det_d2[i]);
    if (!r.ls_fix) row.i2(r.t_post_us);
    if (r.det_mode[i] != ModeId::NONE) row.f2(r.det_d2g[i]).tag(mode_token(r.det_mode[i]));
    bus_.row(core::file_id::kEvents, row.view());
  }
}

void TrackManagement::Outputs::track_record(const TrackRecord& r) {
  switch (r.kind) {
    case TrackRecordKind::INIT: {
      const rec::InitCause cause = rec::InitCause::CUE;   // 7.13.4: the cause of TRACK_INIT is CUE
      EventRow row(Event::TRACK_INIT, r.proc_us);
      row.track(r.track).reason(rec::token(cause)).i1(static_cast<std::int64_t>(r.source_id));
      bus_.row(core::file_id::kEvents, row.view());
      hash(rec::TrackInitRec{r.track, r.proc_us, cause, r.source_id});
      core::TrackRecordView v{};
      v.kind = core::TrackRecordKind::TRACK_INIT;
      v.track_id = r.track;
      v.t_us = r.proc_us;
      v.cause = cause;
      v.source_id = r.source_id;
      tap_.track_record(v);
      return;
    }
    case TrackRecordKind::CONFIRM: {
      EventRow row(Event::TRACK_CONFIRM, r.proc_us);
      row.track(r.track).f1(r.p_exist).tag(confirm_token(r.confirm));
      bus_.row(core::file_id::kEvents, row.view());
      hash(rec::TrackConfirmRec{r.track, r.proc_us, r.p_exist});
      return;
    }
    case TrackRecordKind::CONFIRM_DECIDED: {
      core::TrackRecordView v{};
      v.kind = core::TrackRecordKind::TRACK_CONFIRM;
      v.track_id = r.track;
      v.t_us = r.proc_us;
      tap_.track_record(v);
      return;
    }
    case TrackRecordKind::UPDATE: {
      update_rows(r);
      // CH12 12.5.4, 12.8.3: an ACQUIRE least-squares fix is not an IMM update and makes no record and no updates.csv
      // row.
      if (!r.ls_fix) {
        update_part(r);
        rec::TrackUpdateRec u{};
        u.track_id = r.track;
        u.t_post_us = r.t_post_us;
        u.det_id = r.det_ids.empty() ? rec::kNoDetection : r.det_ids.front();
        u.opportunistic = r.opportunistic;
        u.x = r.x_upd;
        u.p_ut = rec::upper_triangle(r.p_upd);
        u.mu = std::span<const double>(r.mu, r.n_modes);
        u.has_p = r.has_p;
        u.p_exist = r.p_exist;
        u.nis = r.det_d2.empty() ? r.d2 : r.det_d2.front();   // 3-D d2_c of the first detection (every gate form)
        hash(u);
      }
      core::TrackRecordView v{};
      v.kind = core::TrackRecordKind::TRACK_UPDATE;
      v.track_id = r.track;
      v.t_us = r.proc_us;
      v.proc_us = r.proc_us;
      v.job_id = r.job_id;
      v.opportunistic = r.opportunistic;
      v.ls_fix = r.ls_fix;   // no updates.csv columns were sent above; nobody sends or closes any for this call
      v.t_post_us = r.t_post_us;
      v.x_pre_pos = r.x_pre_pos;
      v.det_ids = std::span<const DetectionId>(r.det_ids);
      v.x_upd = r.x_upd;
      v.p_upd = r.p_upd;
      v.d2 = r.d2;
      v.m_dim = r.m_dim;
      tap_.track_record(v);
      return;
    }
    case TrackRecordKind::INIT_STATE:
      hash(rec::TrackInitStateRec{r.track, r.t_post_us, r.x_upd, rec::upper_triangle(r.p_upd)});
      return;
  }
}

void TrackManagement::Outputs::before_track_removed(TrackId id, Time t, EndReason r) {
  // EndReason 1 - 9 = core::TerminationReason (static_assert in core/services.hpp); SCENARIO_END never comes here.
  tap_.before_track_removed(id, t, static_cast<core::TerminationReason>(static_cast<std::uint8_t>(r)));
}

void TrackManagement::Outputs::policy_action(TrackId id, Time t, EndReason r) {
  tap_.policy_action(id, t, r == EndReason::SHED ? core::PolicyAction::SHED : core::PolicyAction::REJECT);
}

void TrackManagement::Outputs::track_end(const TrackEndRecord& r) {
  // Termination step (3) (CH07 7.10.3): the TRACK_DELETE or COVERAGE_EXIT row, the track/1 END record, and after an
  // L3 action the TRACK_SHED / TRACK_REJECT row.
  {
    const bool cov = r.reason == EndReason::COVERAGE_EXIT;
    EventRow row(cov ? Event::COVERAGE_EXIT : Event::TRACK_DELETE, r.t_us);
    row.track(r.track);
    // CH12 12.3.2: the predicted (r, b, e) of COVERAGE_EXIT and sigma_r, sigma_ang of TRACK_DELETE are empty outside
    // the CH04 4.4.5 domain (range below 1 m or zenith).
    if (cov) {
      row.reason(rec::token(static_cast<rec::CovReason>(static_cast<std::uint16_t>(r.cov_reason))));
      if (!std::isnan(r.r_m)) row.f1(r.r_m).f2(r.b_rad).f3(r.e_rad);
    } else {
      row.reason(rec::token(end_code(r.reason))).i1(r.consecutive_misses).f1_nan_missing(r.p_exist);
      if (!std::isnan(r.sigma_r_m)) row.f2(r.sigma_r_m);
      if (!std::isnan(r.sigma_ang)) row.f3(r.sigma_ang);
      if ((r.reason == EndReason::SHED || r.reason == EndReason::REJECT) && !cfg_.l3_alg_id.empty())
        row.tag(cfg_.l3_alg_id);
    }
    bus_.row(core::file_id::kEvents, row.view());
  }
  hash(rec::TrackEndRec{r.track, r.t_us, end_code(r.reason)});
  if (r.reason == EndReason::SHED || r.reason == EndReason::REJECT) {
    EventRow row(r.reason == EndReason::SHED ? Event::TRACK_SHED : Event::TRACK_REJECT, r.t_us);
    row.track(r.track);
    if (cfg_.l3_plugin_index != 0xFFFF) row.i1(cfg_.l3_plugin_index);
    bus_.row(core::file_id::kEvents, row.view());
  }
  // A track still live at SCENARIO_END: the host lists the ones plug-ins saw in TimelineView::deleted_tracks; no hook
  // item (control::IHookSink).
  if (r.reason == EndReason::SCENARIO_END) hooks(r.t_us).hook_track_deleted(r.track, EndReason::SCENARIO_END, r.t_us);
}

void TrackManagement::Outputs::look_outcome(const LookOutcome& o, const LookFacts& f) {
  // looks.csv columns 38 - 97 (CH12 12.5.1, 12.5.2) from the LookOutcome, its view_after and the look's facts.
  rec::RowCells<rec::cols::Looks> c;
  c.set(lk::detected, o.detected);
  c.set(lk::n_det_assigned, f.n_det_assigned);
  const std::array y = {lk::y0_lin, lk::y1_lin, lk::y2_lin, lk::y3_lin, lk::y4_lin, lk::y5_lin};
  for (std::size_t i = 0; i < y.size(); ++i) c.set_nan_missing(y[i], o.y_dwell[i]);
  if (f.det != nullptr && f.gate != nullptr) {
    const core::Detection& d = *f.det;
    c.set(lk::det_id, d.id);
    c.set(lk::snr_lin, d.snr_lin);
    c.set_nan_missing(lk::nis, o.nis);
    // SPEC-GAP: nis_dim is not defined for looks.csv; it is the dimension of d2_c, always 3 (EQ-07-032),
    // as updates.csv nis_dim.
    c.set(lk::nis_dim, kGateDim);
    c.set(lk::meas_t_us, d.t_meas_us);
    c.set(lk::meas_r_m, d.range_m);
    c.set(lk::meas_b_rad, d.b_rad);
    c.set(lk::meas_e_rad, d.e_rad);
    c.set(lk::sigma_r_m, d.sigma_r_m);
    c.set(lk::sigma_b_rad, d.sigma_b_rad);
    c.set(lk::sigma_e_rad, d.sigma_e_rad);
    c.set(lk::rho_be, d.rho_be);
    c.set(lk::innov_r_m, f.gate->nu.v[0]);   // EQ-12-006: nu_c of d2_c (every gate form), bearing wrapped
    c.set(lk::innov_b_rad, f.gate->nu.v[1]);
    c.set(lk::innov_e_rad, f.gate->nu.v[2]);
  }
  c.set_missing_range(lk::det_id, lk::innov_e_rad);
  if (f.has_post) {
    // The track's posterior after this LOOK_END (12.5.1): view_after; t_post of an IMM initialisation is t_ref.
    const TrackView& v = o.view_after;
    c.set(lk::t_post_us, v.t_last_update_us);
    for (std::size_t i = 0; i < 6; ++i) c.set(nth(lk::x_e_m, i), v.x_upd.v[i]);
    const rec::UpperTriangle6 p = rec::upper_triangle(v.p_upd);
    for (std::size_t i = 0; i < p.size(); ++i) c.set(nth(lk::cov_00, i), p[i]);
    for (std::size_t j = 0; j < 3; ++j) c.set_if(nth(lk::mu_0, j), j < v.n_modes, v.mu[j]);
  }
  c.set_missing_range(lk::t_post_us, lk::mu_2);
  c.set_nan_missing(lk::p_exist, o.p_exist_after);
  c.set_nan_missing(lk::pd_hat_used, o.pd_hat_used);
  c.set(lk::cons_miss, o.consecutive_misses_after);
  c.set(lk::n_opp_updates, o.n_opp_updates);
  c.set(lk::deleted, o.deleted);
  c.set_if(lk::delete_reason, o.deleted, end_code(o.delete_reason));
  bus_.row_part(core::file_id::kLooks, rec::looks_key(o.job_id, o.track_id), c.part(lk::detected, lk::delete_reason));
  if (o.detected) return;
  // track/1 MISS of an own look, INIT and CONFIRM looks included (CH12 12.8.4).
  rec::TrackMissRec m{};
  m.track_id = o.track_id;
  m.t_us = o.t_end_us;
  m.job_id = o.job_id;
  m.has_p = !std::isnan(o.p_exist_after);
  m.p_exist = o.p_exist_after;
  m.pd_hat_used = o.pd_hat_used;
  m.cons_miss = o.consecutive_misses_after;
  hash(m);
}

void TrackManagement::Outputs::unassociated(DetectionId det, JobId job, Time t) {
  EventRow row(Event::UNASSOCIATED_DETECTION, t);
  row.det(det).job(job);
  bus_.row(core::file_id::kEvents, row.view());
}

void TrackManagement::Outputs::look_of_ended_track(JobId job, TrackId id, Time) {
  // SPEC-GAP: CH12 12.5.2 gives the dispatcher columns 38 - 97 of "a look for which track management makes no
  // LookOutcome", which the dispatcher cannot tell at its LOOK_END step. Track management sends the empty cells of
  // every TRACK, INIT and CONFIRM look it is handed, this one included; the dispatcher those of every other job.
  rec::RowCells<rec::cols::Looks> c;
  c.set_missing_range(lk::detected, lk::delete_reason);
  bus_.row_part(core::file_id::kLooks, rec::looks_key(job, id), c.part(lk::detected, lk::delete_reason));
}

void TrackManagement::Outputs::detection_use(DetectionId det, rec::Assoc assoc, TrackId id, Time) {
  // detections.csv 24 - 25 (CH12 12.4.2); RECORD_CONSUMED (CH07 7.1.3) is assoc = CONSUMED and has no events.csv row.
  rec::RowCells<rec::cols::Detections> c;
  c.set(dt::assoc, assoc);
  c.set_if(dt::assoc_track_id, assoc != rec::Assoc::NO_ASSOC, id);
  bus_.row_part(core::file_id::kDetections, rec::detection_key(det), c.part(dt::assoc, dt::assoc_track_id));
}

void TrackManagement::Outputs::update_part(const TrackRecord& r) {
  // updates.csv 2 - 50 (CH12 12.5.4), before the evaluator's TRACK_UPDATE notification of the same update.
  const DetectionId first = r.det_ids.empty() ? DetectionId{0} : r.det_ids.front();
  rec::RowCells<rec::cols::Updates> c;
  c.set(up::t_us, r.proc_us);
  c.set(up::track_id, r.track);
  c.set(up::job_id, r.job_id);
  c.set(up::det_id, first);
  c.set(up::n_det, r.det_ids.size());
  c.set(up::opportunistic, r.opportunistic);
  c.set(up::t_post_us, r.t_post_us);
  c.set(up::nis, r.det_d2.empty() ? r.d2 : r.det_d2.front());
  c.set(up::nis_dim, kGateDim);
  c.set(up::innov_r_m, r.nu_first.v[0]);
  c.set(up::innov_b_rad, r.nu_first.v[1]);
  c.set(up::innov_e_rad, r.nu_first.v[2]);
  // SPEC-GAP: S_c of d2_c is not symmetrised (EQ-07-032 order) and its Cholesky factorisation reads the
  // lower triangle; innov_cov_ij (i <= j) is written from S_ji, the element the statistic used, so that nis is
  // recomputed from the logged cells (REQ-LOG-028).
  const Mat<3, 3>& s = r.s_first;
  c.set(up::innov_cov_00, s.m[0][0]);
  c.set(up::innov_cov_01, s.m[1][0]);
  c.set(up::innov_cov_02, s.m[2][0]);
  c.set(up::innov_cov_11, s.m[1][1]);
  c.set(up::innov_cov_12, s.m[2][1]);
  c.set(up::innov_cov_22, s.m[2][2]);
  for (std::size_t i = 0; i < 6; ++i) c.set(nth(up::x_e_m, i), r.x_upd.v[i]);
  const rec::UpperTriangle6 p = rec::upper_triangle(r.p_upd);
  for (std::size_t i = 0; i < p.size(); ++i) c.set(nth(up::cov_00, i), p[i]);
  c.set(up::mu_0, r.mu[0]);
  c.set_if(up::mu_1, r.n_modes > 1, r.mu[1]);
  c.set_if(up::mu_2, r.n_modes > 2, r.mu[2]);
  c.set_if(up::p_exist, r.has_p, r.p_exist);
  bus_.row_part(core::file_id::kUpdates, rec::update_key(r.track, first), c.part(up::t_us, up::p_exist));
}

void TrackManagement::Outputs::track_closed(const Track& c, EndReason reason, Time t) {
  // tracks.csv 2 - 20 and 32 (CH12 12.6.1) at the end of the termination.
  rec::RowCells<rec::cols::Tracks> row;
  const bool confirmed = c.status == TrackStatus::CONFIRMED;
  row.set(tk::track_id, c.id);
  row.set(tk::init_cause, rec::InitCause::CUE);
  row.set(tk::t_create_us, c.t_created_us);
  row.set_if(tk::t_confirm_us, confirmed, c.t_confirmed_us);
  row.set(tk::t_end_us, t);
  row.set(tk::end_reason, end_code(reason));
  row.set(tk::end_status, confirmed ? rec::TrackStatus::CONFIRMED : rec::TrackStatus::INIT);
  row.set(tk::n_looks, c.n_looks);
  row.set(tk::n_hits, c.n_hits);
  row.set(tk::n_misses, c.n_looks - c.n_hits);
  row.set(tk::n_opp, c.n_opp);
  row.set(tk::n_cancelled, c.n_cancelled);
  row.set(tk::n_discarded, c.n_discarded);
  row.set(tk::max_cons_miss, c.max_cons_miss);
  row.set_if(tk::max_interval_us, c.max_interval_us >= 0, c.max_interval_us);
  // The mean of the n_looks - 1 intervals: their exact int64 sum, the last start minus the first, divided once.
  if (c.n_looks >= 2) {
    row.set(tk::mean_interval_us,
            static_cast<double>(c.t_last_start_us - c.t_first_start_us) / static_cast<double>(c.n_looks - 1));
  } else {
    row.set_missing(tk::mean_interval_us);
  }
  row.set(tk::beam_us, c.beam_us);
  row.set(tk::energy_j, c.energy_j);
  row.set_if(tk::p_exist_end, c.has_p, c.p_exist);
  row.set(tk::class_id, std::string_view(c.cls.id.name));
  const core::RowKey key = rec::tracks_key(c.id);
  bus_.row_part(core::file_id::kTracks, key, row.part(tk::track_id, tk::p_exist_end));
  bus_.row_part(core::file_id::kTracks, key, row.part(tk::class_id));
}

void TrackManagement::Outputs::pdest_update(TrackId id, Time t, std::int32_t n_window, double u_hat_db, double u_lb_db,
                                            std::int64_t iterations) {
  EventRow row(Event::PDEST_UPDATE, t);
  row.track(id).i1(n_window).i2(iterations).f1(u_hat_db).f2(u_lb_db);
  bus_.row(core::file_id::kEvents, row.view());
}

void TrackManagement::Outputs::warn(std::string_view w_class, TrackId id, Time t) {
  // W-BACKPRED comes from a prediction of the tracker; W-CUEDUP, W-PDEST and W-NUMBOUND from track management.
  rec::WarnArgs a(w_class == "W-BACKPRED" ? Source::TRACKER : Source::TRACK_MGMT);
  a.track(id);
  bus_.warn(w_class, t, a.view());
}

bool TrackManagement::Outputs::look_running(TrackId id) const {
  return jobs_ != nullptr && jobs_->running_look_track() == id;
}

}  // namespace sim::control
