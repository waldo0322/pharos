// SPDX-License-Identifier: MIT
// src/control/rrm/dispatcher.cpp (sim_control). CH08 Algorithm 8.4 DISPATCH (CH03 step (b)), the eligibility test
// EQ-08-004, SELECT (8.4), Algorithm 8.5 START_LOOK with the pointing of 8.3a and the dwell commands of 8.3a.3,
// Algorithm 8.8 START_STOP, Algorithms 8.9 - 8.11 (stop end, reserved blocks) and the idle-hook step (c).
#include <algorithm>
#include <limits>

#include <pharos/geo.hpp>

#include "control/rrm/dispatch.hpp"
#include "control/rrm/pointing.hpp"
#include "control/rrm/timeline.hpp"
#include "core/errors.hpp"

namespace sim::control::rrm {

using core::ErrorClass;
using core::EventKind;
using core::make_item;
using core::Source;
using core::time_add_or_abort;
using core::time_mul_or_abort;

namespace {

constexpr Time kInf = std::numeric_limits<Time>::max();   // +inf of EQ-08-006 and psi(t)
constexpr std::string_view kPointingModel = "MDL-RRM-POINTING-v1";   // tag of W-POINTRMIN, W-POINTFOV

// Start b_m = phi_s + m P_s of the first reserved block at or after t (not cut at T_end).
Time first_block_at_or_after(const SearchConfig& s, Time t) {
  std::int64_t m = 0;
  if (t > s.phase_us) {
    const std::int64_t d = t - s.phase_us;   // block index: ceil(d / P_s)
    m = d / s.block_period_us + (d % s.block_period_us != 0 ? 1 : 0);
  }
  return time_add_or_abort(s.phase_us, time_mul_or_abort(m, s.block_period_us, t), t);
}

}  // namespace

Time ResourceManager::beta(Time t) const {   // EQ-08-006, blocks b_m < T_end only (EQ-08-005)
  if (cfg_.search.variant != SearchVariant::RESERVED) return kInf;
  const Time b = first_block_at_or_after(cfg_.search, t);
  return b < cfg_.t_end_us ? b : kInf;
}

Time ResourceManager::next_block_start(Time now) const {   // 8.15.4: nominal, not cut at T_end
  if (cfg_.search.variant != SearchVariant::RESERVED) return kNoTime;
  return first_block_at_or_after(cfg_.search, now);
}

Time ResourceManager::psi(Time t) const noexcept {
  const auto it = fixed_.lower_bound(t);
  return it == fixed_.end() ? kInf : it->first;
}

bool ResourceManager::eligible(const JobRecord& j, Time t) const {   // EQ-08-004
  if (j.state != JobState::RELEASED) return false;                   // (1)
  if (t < j.release_us) return false;                                // (2)
  if (j.expiry_us != kNoTime && !(t < j.expiry_us)) return false;    // (3)
  const Time end = time_add_or_abort(t, j.exec_us, t);
  if (end > cfg_.t_end_us) return false;                             // (4), CH03 EQ-03-010
  if (end > beta(t)) return false;                                   // (5)
  if (j.fixed_start_us == kNoTime) return end <= psi(t);             // (6): PLANNED only, always true in v1
  return j.fixed_start_us == t;
}

bool ResourceManager::idle_hook_due(Time now) {
  (void)now;
  if (idle_called_) return false;
  idle_called_ = true;   // also without an L2 plugin (CH03 3.3.3)
  return hook_ != nullptr && hook_->wants_idle();
}

core::DispatchResult ResourceManager::dispatch(Time t) {
  if (beam_ != BeamState::FREE) return core::DispatchResult::BEAM_BUSY;   // started_look() unchanged
  look_started_ = false;
  if (w_pending_ > 0) {   // pending decision-overhead stop (8.13, HOLD-DECLARED only), split at the next reserved
                          // block (EQ-08-031)
    const Time b = beta(t);
    const Time w = b == kInf ? w_pending_ : std::min(w_pending_, b - t);
    w_pending_ -= w;
    start_stop(StopKind::DECISION, t, w);
    return core::DispatchResult::STARTED;
  }
  const auto fx = fixed_.find(t);
  if (fx != fixed_.end()) {   // a fixed job of this microsecond (PLANNED: not offered in this version)
    JobRecord& f = *jobs_.find(fx->second);
    if (f.state == JobState::RELEASED) {
      if (time_add_or_abort(t, f.exec_us, t) <= cfg_.t_end_us) {
        start_look(f, t);
        return core::DispatchResult::STARTED;
      }
      return core::DispatchResult::NOT_STARTED;   // stays unstarted, JOB_UNSERVED at T_end (8.3.5)
    }
  }
  std::vector<JobRecord*> e;
  for (JobId id : jobs_.ready()) {   // ascending JobId
    JobRecord* j = jobs_.find(id);
    if (eligible(*j, t)) e.push_back(j);
  }
  if (e.empty()) return core::DispatchResult::NOT_STARTED;   // step (c) follows
  JobRecord* chosen = select(e, t);
  if (chosen == nullptr) {   // allowed only in PLANNED
    if (cfg_.timeline == TimelineVariant::WORK_CONSERVING) {
      // REQ-RRM-021, CH08 8.6b: E-PLG with rule PLUGIN_SELECT.
      core::abort_run_from(Source::PLUGIN, ErrorClass::PLG, t, "PLUGIN_SELECT",
                           "select_next chose no job from {} eligible jobs in WORK-CONSERVING",
                           static_cast<std::uint64_t>(e.size()));
    }
    return core::DispatchResult::NOT_STARTED;
  }
  start_look(*chosen, t);
  return core::DispatchResult::STARTED;
}

JobRecord* ResourceManager::select(const std::vector<JobRecord*>& e, Time t) {
  if (hook_ == nullptr || !hook_->has_l2()) {   // host NP-EDF, EQ-08-012
    JobRecord* best = e.front();
    for (JobRecord* j : e)
      if (npedf_before(*j, *best)) best = j;
    return best;
  }
  if (hook_->l2_mode() == plugin::L2Mode::KEY) {   // EQ-08-013, keys recomputed at every dispatch
    JobRecord* best = nullptr;
    for (JobRecord* j : e) {
      const plugin::DispatchKey k = hook_->key(to_view(*j, true), t);
      if (!key_finite(k)) {
        core::abort_run_from(Source::PLUGIN, ErrorClass::NUM, t, "NONFINITE", "L2 key of job {} is not finite", j->id);
      }
      j->priority_key = k;
      if (best == nullptr || key_before(k, *j, best->priority_key, *best)) best = j;
    }
    return best;
  }
  std::vector<plugin::JobView> views;   // SELECT: eligible list in ascending JobId
  views.reserve(e.size());
  for (const JobRecord* j : e) views.push_back(to_view(*j, true));
  const std::optional<JobId> pick = hook_->select_next(views, t);
  if (!pick) return nullptr;
  for (JobRecord* j : e)
    if (j->id == *pick) return j;
  core::abort_run_from(Source::PLUGIN, ErrorClass::PLG, t, "PLUGIN_SELECT",
                       "select_next returned job {}, which is not eligible", *pick);
}

Aim ResourceManager::aim_for(const JobRecord& j, Time t_p, Time now, PredictResult* pred_out) {
  const PredictResult pr = tracks_.predict_state(j.track, t_p);
  if (pr.status != PlanStatus::OK) {
    // SPEC-GAP: 8.3a says the pointing accepts every prediction, but not what to do when the track source has no
    // prediction for a job's track (status NO_TRACK / NO_ESTIMATE). A job of an ended track is cancelled before it
    // can start, so this is treated as an internal error.
    core::abort_run_from(Source::DISPATCHER, ErrorClass::RES, now, "INTERNAL",
                         "no prediction for track {} of job {} (status {})", j.track, j.id,
                         static_cast<int>(pr.status));
  }
  if (pred_out != nullptr) *pred_out = pr;
  const PointingResult p = point_at(cfg_.geo, pr.x_pred);
  // The command must pass the sensor's own field-of-view test (CH06 6.13.1 SENSOR_CMD).
  if (!geo::fov_angle_inside(cfg_.geo, p.aim.b_hat_rad, p.aim.e_hat_rad)) {
    core::abort_run_from(Source::DISPATCHER, ErrorClass::RES, now, "INTERNAL",
                         "pointing of job {} outside the field of view after the cut", j.id);
  }
  // Records carry the time of the processing instant (CH03 3.2.1); the prediction time t_p is a field.
  if (p.near_site) {
    rec({.token = "W-POINTRMIN", .t_us = now, .job_id = j.id, .track_id = j.track, .i1 = t_p,
         .tag = kPointingModel});
  }
  if (p.clamped) {   // the predicted angles; EQ-08-011 gives the command (8.3a.2)
    rec({.token = "W-POINTFOV", .t_us = now, .job_id = j.id, .track_id = j.track, .f1 = p.b_pred_rad,
         .f2 = p.e_pred_rad, .tag = kPointingModel});
  }
  return p.aim;
}

void ResourceManager::fill_pointing(JobRecord& j, Time t) {
  const Time ts = time_add_or_abort(t, cfg_.beam_switch_us, t);
  Aim aims[core::kMaxLookDwells];
  slot_.pred0 = PredictResult{};
  switch (cfg_.pointing) {
    case PointingVariant::LOOK_START: {   // one prediction at the first dwell start, for every dwell
      const Aim a = aim_for(j, ts, t, &slot_.pred0);
      for (int i = 0; i < j.k; ++i) aims[i] = a;
      break;
    }
    case PointingVariant::REQUEST_TIME: {   // experimental: stored at the request or the last revision (EQ-08-010)
      // SPEC-GAP: the evaluator call before pointing takes "the prediction"; for REQUEST-TIME the prediction behind
      // aim_req is not stored by Algorithm 8.1, so the call gets the prediction at t_s from the current estimate.
      slot_.pred0 = tracks_.predict_state(j.track, ts);
      for (int i = 0; i < j.k; ++i) aims[i] = j.aim_req;
      break;
    }
  }
  for (int i = 0; i < j.k; ++i) {
    slot_.started.exec.r_hat_m[i] = aims[i].r_hat_m;
    slot_.started.exec.b_hat_rad[i] = aims[i].b_hat_rad;
    slot_.started.exec.e_hat_rad[i] = aims[i].e_hat_rad;
    core::DwellCommand& c = slot_.cmd[static_cast<std::size_t>(i)];
    c.b_hat_rad = aims[i].b_hat_rad;
    c.e_hat_rad = aims[i].e_hat_rad;
    c.r_hat_m = aims[i].r_hat_m;
    c.gate_half_m = cfg_.track_gate_half_m;
    c.rdot_hat_mps = aims[i].rdot_hat_mps;
  }
}

void ResourceManager::start_look(JobRecord& j, Time t) {
  erase_fix(j);
  jobs_.set_state(j, JobState::RUNNING, t);   // leaves READY; basis job of its task
  j.start_us = t;
  j.end_us = time_add_or_abort(t, j.exec_us, t);
  running_ = j.id;
  if (j.kind != JobKind::SEARCH) {
    const auto prev = s_prev_.find(j.track);
    j.prev_start_us = prev == s_prev_.end() ? kNoTime : prev->second;
    s_prev_[j.track] = t;
    j.look_no = ++looks_started_[j.track];
  }
  if (j.kind == JobKind::INIT || j.kind == JobKind::CONFIRM) last_host_start_[j.track] = t;
  const Time ts = time_add_or_abort(t, cfg_.beam_switch_us, t);
  const bool commands = j.kind != JobKind::SEARCH;   // a search look makes no dwell command (8.3a.3)
  j.first_dwell_us = ts;

  slot_ = LookSlot{};
  slot_.job = j.id;
  LookExec& x = slot_.started.exec;
  x.job = j.id;
  x.kind = j.kind;
  x.track = j.track;
  x.t0_us = t;
  x.ts_us = ts;
  x.k = static_cast<std::uint8_t>(j.k);
  for (int i = 0; i < j.k; ++i) x.waveform[i] = j.waveform;
  x.threshold_lin = std::numeric_limits<double>::quiet_NaN();   // a search look has no threshold (8.10)
  x.combine = static_cast<std::uint8_t>(1 + static_cast<int>(cfg_.look_combine));   // CH12 code (CH02 2.4.3)
  if (commands) {
    const double eta = thresholds_.threshold(j.kind, j.k);   // 8.10, EQ-08-028
    x.threshold_lin = eta;
    j.threshold_lin = eta;
    for (int i = 0; i < j.k; ++i) {
      core::DwellCommand& c = slot_.cmd[static_cast<std::size_t>(i)];
      c.key = DwellKey{time_add_or_abort(ts, time_mul_or_abort(i, cfg_.dwell_us, t), t), static_cast<std::uint8_t>(i)};
      c.look_start_us = ts;
      c.look_k = static_cast<std::uint8_t>(j.k);
      c.kind = j.kind;
      c.waveform = j.waveform;
      c.threshold_lin = eta;
      c.job_id = j.id;
      c.track_id = j.track;
    }
    fill_pointing(j, t);   // 8.3a, EQ-08-008 .. EQ-08-011
    j.aim0 = Aim{slot_.cmd[0].r_hat_m, slot_.cmd[0].b_hat_rad, slot_.cmd[0].e_hat_rad, slot_.cmd[0].rdot_hat_mps};
    // CH03 Algorithm 3.4 step 4 (read-only): every look with a track (TRACK, INIT, CONFIRM), CH08 Algorithm 8.5.
    events_.before_pointing(j.track, t, slot_.pred0, j.aim0);
  }
  rec({.token = "LOOK_START", .t_us = t, .job_id = j.id, .track_id = j.track, .i1 = j.k, .i2 = ts,
       .tag = kind_token(j.kind)});
  // The run assembler calls sensor.begin_look(ts, k) for this look after dispatch() returns, through started_look()
  // (CH02 Algorithm 2.1, CH06 6.13.2). A search look occupies the beam only: no command, no sensor call.
  if (commands) {
    slot_.started.cmd = std::span<const core::DwellCommand>(slot_.cmd.data(), static_cast<std::size_t>(j.k));
    for (int i = 0; i < j.k; ++i)
      queue_.enqueue(make_item(EventKind::DWELL_START, slot_.cmd[static_cast<std::size_t>(i)].key.start_us,
                               static_cast<std::uint64_t>(i), 0, static_cast<std::uint64_t>(i)));
  }
  look_started_ = true;
  const std::uint64_t target = j.kind == JobKind::SEARCH ? j.id : j.track;   // CH03 3.2.2
  queue_.enqueue(make_item(EventKind::LOOK_END, j.end_us, target, 0, j.id, static_cast<std::uint64_t>(ts)));
  occ_.add(OccKind::SW, t, ts);
  occ_.add(occ_of(j.kind), ts, j.end_us);
  beam_ = BeamState::LOOK;
  busy_until_ = j.end_us;
  idle_called_ = false;
}

void ResourceManager::start_stop(StopKind kind, Time t, Time w) {   // Algorithm 8.8, w >= 1; HOLD-DECLARED only
  const Time end = time_add_or_abort(t, w, t);
  beam_ = BeamState::OVERHEAD;
  idle_called_ = false;
  rec({.token = "STOP_START", .t_us = t, .i1 = end, .reason = stop_token(kind)});
  stops_.push_back(plugin::StopRecord{kind, t, end});
  events_.stop_record(kind, t, end);
  occ_.add(OccKind::STOP_DECISION, t, end);   // O_stop,dec (EQ-08-038); DECISION is the one stop kind
  queue_.enqueue(make_item(EventKind::OVERHEAD_END, end, 0, 0, static_cast<std::uint64_t>(kind)));
  busy_until_ = end;
}

void ResourceManager::on_block_start(std::uint64_t m, Time now) {   // Algorithm 8.10
  const SearchConfig& s = cfg_.search;
  const Time bm = time_add_or_abort(s.phase_us, time_mul_or_abort(static_cast<Time>(m), s.block_period_us, now), now);
  if (beam_ != BeamState::FREE || bm != now) {
    core::abort_run_from(Source::SEARCH_MGR, ErrorClass::RES, now, "INTERNAL",
                         "reserved block {} at {} starts while the beam is not FREE", m, bm);
  }
  const Time end = time_add_or_abort(bm, s.block_us, now);
  beam_ = BeamState::RESERVED;
  idle_called_ = false;
  rec({.token = "BLOCK_START", .t_us = now, .i1 = static_cast<std::int64_t>(m), .i2 = end});
  events_.reserved_block(m, bm, end);
  occ_.add(OccKind::RESERVED, bm, end);
  busy_until_ = end;
  queue_.enqueue(make_item(EventKind::RESERVED_BLOCK_END, end, 0, 0, m));
  const Time next = time_add_or_abort(bm, s.block_period_us, now);
  if (next < cfg_.t_end_us) queue_.enqueue(make_item(EventKind::RESERVED_BLOCK_START, next, 0, 0, m + 1));
}

void ResourceManager::on_block_or_frame(std::uint16_t kind, std::uint64_t n, Time now) {
  switch (static_cast<EventKind>(kind)) {
    case EventKind::OVERHEAD_END:   // Algorithm 8.9
      beam_ = BeamState::FREE;
      busy_until_ = now;
      rec({.token = "STOP_END", .t_us = now, .reason = stop_token(static_cast<StopKind>(n))});
      return;
    case EventKind::RESERVED_BLOCK_START:
      on_block_start(n, now);
      return;
    case EventKind::RESERVED_BLOCK_END:   // Algorithm 8.11
      beam_ = BeamState::FREE;
      busy_until_ = now;
      rec({.token = "BLOCK_END", .t_us = now, .i1 = static_cast<std::int64_t>(n)});
      return;
    case EventKind::FRAME_BOUNDARY:
      on_frame_boundary(n, now);
      return;
    default:
      core::abort_run_from(Source::DISPATCHER, ErrorClass::RES, now, "INTERNAL", "on_block_or_frame: kind {}", kind);
  }
}

}  // namespace sim::control::rrm
