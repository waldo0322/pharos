// SPDX-License-Identifier: MIT
// src/control/rrm/timeline.cpp (sim_control). MDL-RRM-JOB-v1 / MDL-RRM-TIMELINE-v1 engine procedures of CH08 8.3.6:
// Algorithm 8.1 REQUEST, 8.3 ON_JOB_RELEASE, 8.13 ON_JOB_EXPIRE, 8.14 REVISE, 8.17 UPDATE_PENDING, 8.18 CANCEL,
// 8.6 (a) ON_LOOK_END host part, the SCENARIO_END step, PLANNED plan application (8.3.5), relook (8.11) and the
// configuration rules of 8.16.3 that this unit can check. Dispatch is in dispatcher.cpp, search in
// search_manager.cpp, host jobs in host_jobs.cpp, decision overhead in decision_overhead.cpp.
#include "control/rrm/timeline.hpp"

#include <algorithm>
#include <limits>

#include "control/rrm/api_adapters.hpp"
#include "control/rrm/relook.hpp"
#include "control/rrm/release_rule.hpp"
#include "core/errors.hpp"

namespace sim::control::rrm {

using core::ErrorClass;
using core::EventKind;
using core::make_item;
using core::Source;
using core::time_add_or_abort;

namespace {
template <class... Args>
[[noreturn]] void internal(Time t, std::string_view tmpl, const Args&... args) {
  core::abort_run_from(Source::DISPATCHER, ErrorClass::RES, t, "INTERNAL", tmpl, args...);
}
}  // namespace

std::optional<std::string> check_config(const RrmConfig& c) {
  const Time td = c.dwell_us;
  if (c.max_dwells_per_look < 1 || c.max_dwells_per_look > static_cast<int>(core::kMaxLookDwells))
    return std::string("radar.max_dwells_per_look outside [1, 5]");
  if (c.beam_switch_us < 0 || c.beam_switch_us > 10000) return std::string("radar.beam_switch_us outside [0, 10000]");
  if (!(c.pfa >= 1e-12 && c.pfa <= 1e-2)) return std::string("radar_control.pfa_lin outside [1e-12, 1e-2]");
  if (c.timeline == TimelineVariant::PLANNED && c.decision_overhead == DecisionOverheadVariant::HOLD_DECLARED)
    return std::string("PLANNED + HOLD-DECLARED");   // with PLANNED, not offered in this version (8.16.3)
  const SearchConfig& s = c.search;
  if (s.variant == SearchVariant::SCHEDULED) {
    if (s.dwells_per_frame < 1 || s.frame_us <= 0) return std::string("search.frame_us / search.dwells_per_frame");
    if (s.frame_us % s.dwells_per_frame != 0) return std::string("SCHEDULED: T_f / n_s is not an integer");
    const Time ts = s.frame_us / s.dwells_per_frame;
    const Time cs = core::time_add(td, c.beam_switch_us);
    if (cs == core::kTimeOverflow || ts <= cs) return std::string("SCHEDULED: T_s <= C_s");
    // rho_s = n_s C_s / T_f < 1 (EQ-08-025), in integers
    const Time load = core::time_mul(s.dwells_per_frame, cs);
    if (load == core::kTimeOverflow || load >= s.frame_us) return std::string("SCHEDULED: rho_s >= 1");
  }
  if (s.variant == SearchVariant::RESERVED) {
    if (s.block_us <= 0 || s.block_period_us <= 0 || s.block_us % td != 0 || s.block_period_us % td != 0)
      return std::string("RESERVED: B_s or P_s is not a multiple of t_d");
    if (s.block_us >= s.block_period_us) return std::string("RESERVED: B_s >= P_s");
  }
  return std::nullopt;
}

double rho_search(const RrmConfig& c) noexcept {   // EQ-08-025
  const SearchConfig& s = c.search;
  switch (s.variant) {
    case SearchVariant::SCHEDULED:   // n_s C_s < T_f for a validated configuration (check_config)
      return static_cast<double>(core::time_mul(s.dwells_per_frame, core::time_add(c.dwell_us, c.beam_switch_us))) /
             static_cast<double>(s.frame_us);
    case SearchVariant::RESERVED:
      return static_cast<double>(s.block_us) / static_cast<double>(s.block_period_us);
    case SearchVariant::NONE: return 0.0;
  }
  return 0.0;
}

ResourceManager::ResourceManager(const RrmConfig& cfg, core::IEventSink& queue, control::ITracker& tracker,
                                 control::ITrackManager& tracks, core::IEvalTap& tap, core::IRecordSink& bus)
    : own_tracks_(std::make_unique<TrackSourceAdapter>(tracker, tracks)),
      own_events_(std::make_unique<RrmEventsAdapter>(tap, bus)),
      cfg_(cfg),
      queue_(queue),
      tracks_(*own_tracks_),
      events_(*own_events_),
      thresholds_(cfg.pfa, cfg.look_combine, cfg.max_dwells_per_look) {}

ResourceManager::ResourceManager(const RrmConfig& cfg, core::IEventSink& queue, ITrackSource& tracks,
                                 IRrmEvents& events)
    : cfg_(cfg),
      queue_(queue),
      tracks_(tracks),
      events_(events),
      thresholds_(cfg.pfa, cfg.look_combine, cfg.max_dwells_per_look) {}

ResourceManager::~ResourceManager() = default;

void ResourceManager::connect(control::IDispatchHook& dispatch_hook, control::IHookSink& hook_sink) {
  hook_ = &dispatch_hook;
  hook_sink_ = &hook_sink;
}

void ResourceManager::enqueue_initial_items() {
  const SearchConfig& s = cfg_.search;
  if (s.phase_us >= cfg_.t_end_us) return;  // first boundary only if before T_end (CH03 3.3.2)
  if (s.variant == SearchVariant::SCHEDULED) queue_.enqueue(make_item(EventKind::FRAME_BOUNDARY, s.phase_us, 0, 0, 0));
  if (s.variant == SearchVariant::RESERVED)
    queue_.enqueue(make_item(EventKind::RESERVED_BLOCK_START, s.phase_us, 0, 0, 0));
}

// ------------------------------------------------------------------------------------------------ queries

const JobRecord* ResourceManager::running_job() const noexcept { return running_ == 0 ? nullptr : jobs_.find(running_); }

bool ResourceManager::track_look_running(TrackId track) const noexcept {
  const JobRecord* r = running_job();
  return r != nullptr && r->kind != JobKind::SEARCH && r->track == track;
}

TrackId ResourceManager::running_look_track() const {
  const JobRecord* r = running_job();
  return (r == nullptr || r->kind == JobKind::SEARCH) ? TrackId{0} : r->track;
}

const control::StartedLook* ResourceManager::started_look() const { return look_started_ ? &slot_.started : nullptr; }

std::optional<plugin::JobView> ResourceManager::job(JobId id) const {
  const JobRecord* j = jobs_.find(id);
  if (j == nullptr) return std::nullopt;
  return to_view(*j, false);
}

std::span<const plugin::JobView> ResourceManager::host_jobs() const {
  host_jobs_.clear();
  const JobRecord* run = running_job();
  bool run_done = run == nullptr;
  for (JobId id : jobs_.unstarted_ids()) {   // ascending JobId, the running job at its place
    if (!run_done && run->id < id) {
      host_jobs_.push_back(to_view(*run, false));
      run_done = true;
    }
    host_jobs_.push_back(to_view(*jobs_.find(id), false));
  }
  if (!run_done) host_jobs_.push_back(to_view(*run, false));
  return host_jobs_;
}

std::optional<Time> ResourceManager::s_prev(TrackId track) const {
  const auto it = s_prev_.find(track);
  if (it == s_prev_.end()) return std::nullopt;
  return it->second;
}

Time ResourceManager::busy_until(Time now) const noexcept { return beam_ == BeamState::FREE ? now : busy_until_; }

int ResourceManager::k_decl(TrackId track) const {
  const TrackView* v = tracks_.view(track);
  // SPEC-GAP: the declared k of a track is track_class.<class>.dwells (8.2.5); the resource manager reads it from
  // the host-side TrackView.k_decl (CH07 7.13.1). A request for a track without a view cannot pass the host checks;
  // the fallback 1 (the key default) is only reached by host requests of a track the source does not know.
  return v != nullptr ? v->k_decl : 1;
}

double ResourceManager::class_weight(TrackId track) const {
  const TrackView* v = tracks_.view(track);
  return v != nullptr ? v->cls.weight : 1.0;  // track_class.<class>.weight default 1.0
}

bool ResourceManager::stale(const core::QueueItem& item) const {
  if (item.kind == static_cast<std::uint16_t>(EventKind::JOB_RELEASE)) {
    const JobRecord* j = jobs_.find(item.a);
    return j == nullptr || item.version != j->version || j->state != JobState::PENDING;
  }
  if (item.kind == static_cast<std::uint16_t>(EventKind::JOB_EXPIRE)) {
    const JobRecord* j = jobs_.find(item.a);
    return j == nullptr || item.version != j->version || !is_unstarted(j->state);
  }
  return false;
}

// ------------------------------------------------------------------------------------------------ Algorithm 8.1

RequestPreview ResourceManager::preview_request(const plugin::LookRequest& req, Time now) const {
  RequestPreview p;
  if (req.mode == ReleaseMode::PERIODIC) {
    const JobRecord* basis = jobs_.basis_of(TaskKey{JobKind::TRACK, req.track});
    if (basis != nullptr && basis->state == JobState::RUNNING) {
      p.status = plugin::ApiStatus::ERR_ALREADY_STARTED;
      return p;
    }
    const ReleaseResult rr =
        periodic_release(cfg_.overload, req.period_us, basis, now, s_prev(req.track), cfg_.min_revisit_us);
    p.r_req = rr.r_req;
    p.d = rr.d;
    p.x = rr.x;
  } else {
    p.r_req = req.release_us;
    p.d = req.deadline_us;
    p.x = kNoTime;  // track EXPLICIT requests expire only through latest_start
  }
  if (req.latest_start_us != kNoTime) {
    const Time xl = time_add_or_abort(req.latest_start_us, 1, now);
    p.x = (p.x == kNoTime) ? xl : std::min(p.x, xl);
  }
  p.r = clamp_release(p.r_req, s_prev(req.track), cfg_.min_revisit_us, now);   // EQ-08-002
  if (p.x != kNoTime && p.x <= std::max(p.r, now)) p.status = plugin::ApiStatus::ERR_OUT_OF_RANGE;
  return p;
}

JobId ResourceManager::request_look(const plugin::LookRequest& req, Time now) {
  const RequestPreview p = preview_request(req, now);
  if (p.status != plugin::ApiStatus::OK) {
    internal(now, "request_look effect called for a failing request of track {}", req.track);
  }
  NewJob nj;
  nj.kind = JobKind::TRACK;
  nj.track = req.track;
  nj.task_id = req.track;
  nj.mode = req.mode;
  nj.r_req = p.r_req;
  nj.d = p.d;
  nj.x = p.x;
  nj.latest_start = req.latest_start_us;
  nj.period = req.mode == ReleaseMode::PERIODIC ? req.period_us : kNoTime;
  nj.k = req.k == 0 ? k_decl(req.track) : req.k;   // the stored k is never 0 (8.2.1)
  nj.weight = class_weight(req.track);
  return create_job(nj, now).id;
}

JobRecord& ResourceManager::create_job(const NewJob& nj, Time now) {
  JobRecord j;
  j.id = jobs_.next_id();
  j.kind = nj.kind;
  j.track = nj.track;
  j.task_id = nj.task_id;
  j.state = JobState::PENDING;
  j.mode = nj.mode;
  j.request_us = now;
  j.release_req_us = nj.r_req;
  j.release_us = nj.kind == JobKind::SEARCH
                     ? nj.r_req
                     : clamp_release(nj.r_req, s_prev(nj.track), cfg_.min_revisit_us, now);   // EQ-08-002
  if (nj.x != kNoTime && nj.x <= std::max(j.release_us, now)) {
    // Plugin requests were checked by the host (ERR_OUT_OF_RANGE); host requests are valid by construction.
    internal(now, "job of task ({}, {}) expires at {} before its release {}", static_cast<int>(nj.kind), nj.task_id,
             nj.x, j.release_us);
  }
  j.deadline_us = nj.d;
  j.deadline_req_us = nj.d;
  j.expiry_us = nj.x;
  j.latest_start_us = nj.latest_start;
  j.period_us = nj.period;
  j.k = static_cast<std::int8_t>(nj.k);
  j.waveform = cfg_.waveform_id;   // radar.waveform.id for every dwell (REQ-RRM-038)
  j.exec_us = exec_time(nj.k, cfg_.dwell_us, cfg_.beam_switch_us);
  j.weight = nj.weight;
  j.search_cell = nj.cell;
  j.clamped = j.release_us > j.release_req_us;
  j.version = 0;
  j.t_state_us = now;
  JobRecord& J = jobs_.add(j);
  note_request(J, now);
  if (cfg_.pointing == PointingVariant::REQUEST_TIME && J.kind != JobKind::SEARCH) {
    PredictResult pr{};
    J.aim_req = aim_for(J, std::max(J.release_us, now), now, &pr);   // EQ-08-010 at the request time
    J.request_time_aim = true;
  }
  if (J.clamped) {
    rec({.token = "CLAMP_MIN_REVISIT", .t_us = now, .job_id = J.id, .track_id = J.track, .i1 = J.release_req_us,
         .i2 = J.release_us});
    events_.clamp_record(J.id, J.release_req_us, J.release_us);
  }
  queue_.enqueue(make_item(EventKind::JOB_RELEASE, std::max(J.release_us, now), J.id, J.version, J.id));
  if (J.expiry_us != kNoTime) queue_.enqueue(make_item(EventKind::JOB_EXPIRE, J.expiry_us, J.id, J.version, J.id));
  rec({.token = "JOB_REQUEST", .t_us = now, .job_id = J.id, .track_id = J.track, .i1 = J.release_us,
       .i2 = J.deadline_us, .reason = mode_token(J.mode), .tag = kind_token(J.kind)});
  return J;
}

// ------------------------------------------------------------------------------------------------ 8.3, 8.13, 8.14

void ResourceManager::on_job_release(JobId id, std::uint32_t version, Time now) {
  JobRecord* j = jobs_.find(id);
  if (j == nullptr || version != j->version || j->state != JobState::PENDING) return;   // stale
  jobs_.set_state(*j, JobState::RELEASED, now);
  jobs_.ready_add(j->id);
  rec({.token = "JOB_RELEASE", .t_us = now, .job_id = j->id, .track_id = j->track, .i1 = j->deadline_us,
       .i2 = j->k, .tag = kind_token(j->kind)});
}

void ResourceManager::on_job_expire(JobId id, std::uint32_t version, Time now) {
  JobRecord* j = jobs_.find(id);
  if (j == nullptr || version != j->version || !is_unstarted(j->state)) return;   // stale
  erase_fix(*j);
  jobs_.set_state(*j, JobState::DISCARDED, now);
  j->end_reason = EndCause::EXPIRY;
  rec({.token = "JOB_DISCARD", .t_us = now, .job_id = j->id, .track_id = j->track, .i1 = j->deadline_us,
       .reason = "EXPIRY"});
  job_out(*j, now, EndCause::EXPIRY);
  if (j->kind == JobKind::SEARCH) {
    search_next_task(j->task_id, j, now);
  } else if (j->kind == JobKind::TRACK && hook_sink_ != nullptr) {
    hook_sink_->hook_job_discarded(to_view(*j, false), now);   // L1 on_job_discarded (Algorithm 8.13)
  }
}

void ResourceManager::revise(JobRecord& j, Time now) {
  ++j.version;   // every queued item of j is stale now (Algorithms 8.3, 8.13)
  if (j.fixed_start_us != kNoTime || j.release_us > now) {
    if (j.state == JobState::RELEASED) jobs_.set_state(j, JobState::PENDING, now);   // leaves READY
  }
  if (j.state == JobState::PENDING) {
    const Time e = j.fixed_start_us != kNoTime ? j.fixed_start_us : std::max(j.release_us, now);
    queue_.enqueue(make_item(EventKind::JOB_RELEASE, e, j.id, j.version, j.id));
  }
  if (j.expiry_us != kNoTime) queue_.enqueue(make_item(EventKind::JOB_EXPIRE, j.expiry_us, j.id, j.version, j.id));
}

void ResourceManager::erase_fix(const JobRecord& j) {
  if (j.fixed_start_us == kNoTime) return;
  const auto it = fixed_.find(j.fixed_start_us);
  if (it != fixed_.end() && it->second == j.id) fixed_.erase(it);
}

void ResourceManager::unfix(JobRecord& j, Time now) {
  erase_fix(j);
  j.fixed_start_us = kNoTime;
  rec({.token = "PLAN_UNFIX", .t_us = now, .job_id = j.id, .track_id = j.track});
}

void ResourceManager::cancel(JobRecord& j, EndCause cause, Time now) {
  if (j.fixed_start_us != kNoTime) unfix(j, now);
  jobs_.set_state(j, JobState::CANCELLED, now);   // leaves READY; queued items become stale
  j.end_reason = cause;
  rec({.token = "JOB_CANCEL", .t_us = now, .job_id = j.id, .track_id = j.track, .reason = end_cause_token(cause)});
  job_out(j, now, cause);
}

// ------------------------------------------------------------------------------------------------ Algorithm 8.17

UpdatePreview ResourceManager::preview_update(TrackId track, const plugin::PendingUpdate& upd, Time now) const {
  UpdatePreview p;
  const JobRecord* j = jobs_.unstarted_of(TaskKey{JobKind::TRACK, track});
  if (j == nullptr) return p;
  p.k = upd.k ? (*upd.k == 0 ? k_decl(track) : *upd.k) : j->k;
  p.d = upd.deadline_us ? *upd.deadline_us : j->deadline_us;
  p.r_req = upd.release_us ? *upd.release_us : j->release_req_us;
  p.latest_start = upd.latest_start_us ? *upd.latest_start_us : j->latest_start_us;
  p.r = clamp_release(p.r_req, s_prev(track), cfg_.min_revisit_us, now);
  const bool skip_periodic = j->mode == ReleaseMode::PERIODIC && cfg_.overload == OverloadVariant::SKIP;
  Time x = skip_periodic ? p.d : kNoTime;
  if (p.latest_start != kNoTime) {
    const Time xl = time_add_or_abort(p.latest_start, 1, now);
    x = x == kNoTime ? xl : std::min(x, xl);
  }
  p.x = x;
  return p;
}

void ResourceManager::update_pending(TrackId track, const plugin::PendingUpdate& upd, Time now) {
  JobRecord* jp = jobs_.unstarted_of(TaskKey{JobKind::TRACK, track});
  if (jp == nullptr) internal(now, "update_pending effect without a pending job");
  JobRecord& j = *jp;
  if (j.fixed_start_us != kNoTime) unfix(j, now);
  if (upd.k) {
    j.k = static_cast<std::int8_t>(*upd.k == 0 ? k_decl(track) : *upd.k);
    j.exec_us = exec_time(j.k, cfg_.dwell_us, cfg_.beam_switch_us);
  }
  if (upd.deadline_us) j.deadline_us = *upd.deadline_us;
  if (upd.release_us) j.release_req_us = *upd.release_us;
  if (upd.latest_start_us) j.latest_start_us = *upd.latest_start_us;
  j.release_us = clamp_release(j.release_req_us, s_prev(track), cfg_.min_revisit_us, now);   // EQ-08-002
  j.clamped = j.release_us > j.release_req_us;
  if (j.clamped) {
    rec({.token = "CLAMP_MIN_REVISIT", .t_us = now, .job_id = j.id, .track_id = j.track, .i1 = j.release_req_us,
         .i2 = j.release_us});
    events_.clamp_record(j.id, j.release_req_us, j.release_us);
  }
  const bool skip_periodic = j.mode == ReleaseMode::PERIODIC && cfg_.overload == OverloadVariant::SKIP;
  Time x = skip_periodic ? j.deadline_us : kNoTime;
  if (j.latest_start_us != kNoTime) {
    const Time xl = time_add_or_abort(j.latest_start_us, 1, now);
    x = x == kNoTime ? xl : std::min(x, xl);
  }
  j.expiry_us = x;
  if (cfg_.pointing == PointingVariant::REQUEST_TIME) {
    PredictResult pr{};
    j.aim_req = aim_for(j, std::max(j.release_us, now), now, &pr);
    j.request_time_aim = true;
  }
  revise(j, now);
  rec({.token = "JOB_UPDATE", .t_us = now, .job_id = j.id, .track_id = j.track, .i1 = j.release_us,
       .i2 = j.deadline_us});
}

void ResourceManager::cancel_pending(TrackId track, Time now) {
  JobRecord* j = jobs_.unstarted_of(TaskKey{JobKind::TRACK, track});
  if (j == nullptr) internal(now, "cancel_pending effect without a pending job");
  cancel(*j, EndCause::PLUGIN, now);
}

// ------------------------------------------------------------------------------------------------ PLANNED (8.3.5)

PlanVerdict ResourceManager::plan_conflicts(std::span<const plugin::PlanEntry> entries, Time now) const {
  std::vector<std::optional<PlanJobFacts>> facts(entries.size());
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const JobRecord* j = jobs_.find(entries[i].job);
    if (j == nullptr) continue;
    PlanJobFacts f;
    f.unstarted = is_unstarted(j->state);
    f.release_us = j->release_us;
    f.expiry_us = j->expiry_us;
    f.exec_us = j->exec_us;
    if (j->kind != JobKind::SEARCH) f.s_prev = s_prev(j->track);
    facts[i] = f;
  }
  std::optional<PlanBlocks> blocks;
  if (cfg_.search.variant == SearchVariant::RESERVED)
    blocks = PlanBlocks{cfg_.search.phase_us, cfg_.search.block_us, cfg_.search.block_period_us};
  return check_plan(entries, facts, now, busy_until(now), blocks, cfg_.min_revisit_us);
}

void ResourceManager::submit_plan(std::span<const plugin::PlanEntry> entries, std::uint16_t plugin_index, Time now) {
  rec({.token = "PLAN_SUBMIT", .t_us = now, .i1 = plugin_index, .i2 = static_cast<std::int64_t>(entries.size())});
  // SPEC-GAP: 8.3.5 says the new plan clears every earlier fix that has not started and fixes the new entries, but
  // not in which order the records come. Earlier fixes that the new plan does not renew are released first (JobId
  // order, PLAN_UNFIX, REVISE); then the entries are fixed in list order, each with one REVISE.
  std::vector<JobId> old;
  for (const auto& kv : fixed_) old.push_back(kv.second);
  std::sort(old.begin(), old.end());
  for (JobId id : old) {
    const bool renewed = std::any_of(entries.begin(), entries.end(), [&](const plugin::PlanEntry& e) { return e.job == id; });
    if (renewed) continue;
    JobRecord& j = *jobs_.find(id);
    unfix(j, now);
    revise(j, now);
  }
  // Every fix left belongs to a job the new plan renews. All of them go before any new start is entered: a new start
  // may be the old start of another entry of the plan (8.3.5 replaces the whole plan, REQ-RRM-008).
  fixed_.clear();
  for (const plugin::PlanEntry& e : entries) {
    JobRecord& j = *jobs_.find(e.job);
    j.fixed_start_us = e.start_us;
    fixed_[e.start_us] = j.id;   // starts are distinct: the plan passed P6
    revise(j, now);   // back to PENDING, JOB_RELEASE at the fixed start (Algorithm 8.14)
  }
}

void ResourceManager::reject_plan(const PlanVerdict& v, std::uint16_t plugin_index, Time now) {
  rec({.token = "PLAN_REJECT", .t_us = now, .job_id = v.failed_job, .i1 = plugin_index, .reason = v.condition});
}

// ------------------------------------------------------------------------------------------------ relook (8.11)

void ResourceManager::apply_relook(TrackId track, std::int32_t consecutive_misses_after, JobId look_job, Time now) {
  const JobRecord* look = jobs_.find(look_job);
  if (look == nullptr || look->start_us == kNoTime) {
    core::abort_run_from(Source::HOST_JOB, ErrorClass::RES, now, "INTERNAL", "relook for job {} that did not start",
                         look_job);
  }
  JobRecord* pending = jobs_.unstarted_of(TaskKey{JobKind::TRACK, track});
  const RelookDecision d =
      relook_decide(cfg_.relook, consecutive_misses_after, look->start_us, pending, cfg_.min_revisit_us, now);
  if (d.action == RelookAction::ADVANCE) {
    JobRecord& j = *pending;
    if (j.fixed_start_us != kNoTime) unfix(j, now);
    const Time r_old = j.release_us;
    j.release_req_us = d.release_us;
    j.release_us = d.release_us;
    j.deadline_us = d.deadline_us;
    j.clamped = false;
    const bool skip_periodic = j.mode == ReleaseMode::PERIODIC && cfg_.overload == OverloadVariant::SKIP;
    Time x = skip_periodic ? j.deadline_us : kNoTime;            // SKIP expiry moves to the new deadline
    if (j.latest_start_us != kNoTime) {                           // the latest_start expiry stays
      const Time xl = time_add_or_abort(j.latest_start_us, 1, now);
      x = x == kNoTime ? xl : std::min(x, xl);
    }
    j.expiry_us = x;
    if (cfg_.pointing == PointingVariant::REQUEST_TIME) {
      PredictResult pr{};
      j.aim_req = aim_for(j, std::max(j.release_us, now), now, &pr);
      j.request_time_aim = true;
    }
    revise(j, now);
    rec({.token = "RELOOK_ADVANCE", .t_us = now, .job_id = j.id, .track_id = track, .i1 = r_old, .i2 = d.release_us});
  } else if (d.action == RelookAction::CREATE) {
    NewJob nj;
    nj.kind = JobKind::TRACK;
    nj.track = track;
    nj.task_id = track;
    nj.mode = ReleaseMode::EXPLICIT;
    nj.r_req = d.release_us;
    nj.d = d.deadline_us;
    nj.k = k_decl(track);
    nj.weight = class_weight(track);
    // SPEC-GAP: 8.5.2 lists RELOOK_CREATE but not its order against the JOB_REQUEST of the new job; JOB_REQUEST
    // (written by Algorithm 8.1) comes first.
    const JobRecord& j = create_job(nj, now);
    rec({.token = "RELOOK_CREATE", .t_us = now, .job_id = j.id, .track_id = track});
  }
}

// ------------------------------------------------------------------------------------------------ 8.6 (a), end

void ResourceManager::on_look_end_host(JobId id, Time now) {
  JobRecord* jp = jobs_.find(id);
  if (jp == nullptr || jp->state != JobState::RUNNING || jp->end_us != now) {
    internal(now, "LOOK_END for job {} that is not running to {}", id, now);
  }
  JobRecord& j = *jp;
  beam_ = BeamState::FREE;
  busy_until_ = now;
  running_ = 0;
  jobs_.set_state(j, JobState::DONE, now);
  rec({.token = "LOOK_END", .t_us = now, .job_id = j.id, .track_id = j.track, .i1 = j.start_us,
       .i2 = now - j.deadline_us});
  job_out(j, now, EndCause::NONE);
  if (now > j.deadline_us) {
    rec({.token = "DEADLINE_MISS", .t_us = now, .job_id = j.id, .track_id = j.track, .i1 = now - j.deadline_us,
         .i2 = j.deadline_us});
  }
}

void ResourceManager::on_scenario_end(Time t_end) {
  const std::vector<JobId> left(jobs_.unstarted_ids().begin(), jobs_.unstarted_ids().end());   // ascending JobId
  for (JobId id : left) {
    const JobRecord& j = *jobs_.find(id);
    rec({.token = "JOB_UNSERVED", .t_us = t_end, .job_id = j.id, .track_id = j.track, .reason = state_token(j.state)});
    job_out(j, t_end, EndCause::SCENARIO_END);   // state unchanged (ADR-0051)
  }
}

}  // namespace sim::control::rrm
