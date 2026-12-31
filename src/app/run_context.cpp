// SPDX-License-Identifier: MIT
// src/app/run_context.cpp (sim_app). See run_context.hpp: construction and wiring (CH02 2.4.6), the queue-item table
// (CH02 2.3.2a), the look data flow (CH02 Algorithm 2.1), the evaluator tap (CH02 2.3.2) and the run-end stage
// (CH12 Algorithm 12.1b).
#include "app/run_context.hpp"

#include <algorithm>
#include <utility>

#include "app/run_observer.hpp"
#include "core/errors.hpp"
#include "core/event_queue.hpp"
#include "core/records/row_builder.hpp"
#include "core/rng/key.hpp"
#include "world/scenario/resolver.hpp"

namespace sim::app {

namespace {

namespace cfg = core::config;
namespace ph = control::plugin_host;
namespace rec = core::records;
namespace fid = core::file_id;
using core::EventKind;
using core::make_item;

[[noreturn]] void internal(Time t, std::string_view what) {
  core::abort_run(core::ErrorClass::RES, t, "INTERNAL", "run assembly: {}", what);
}

world::target::TargetSimConfig target_config(const world::scenario::ResolvedScenario& s, RngService& rng) {
  world::target::TargetSimConfig c = world::scenario::target_sim_config(s, rng.master(), rng.run());
  c.cue_slot = rng.slot(rng::Purpose::Cue);
  return c;
}

world::radar::RadarSensorSetup sensor_setup(const UnitConfigs& u, RngService& rng,
                                            const world::radar::AntennaPattern& pattern) {
  world::radar::RadarSensorSetup s{};
  s.radar = u.radar;
  s.geo = u.geo;
  s.master = rng.master();
  s.run = rng.run();
  s.rx_noise_slot = rng.slot(rng::Purpose::RxNoise);
  s.phase_slot = rng.slot(rng::Purpose::Phase);
  s.fa_slot = rng.slot(rng::Purpose::FalseAlarm);
  s.t_start_us = 0;
  s.prebuilt_pattern = &pattern;   // the beamwidth tables stage S3 built for this configuration
  return s;
}

WorldRecorder::Setup recorder_setup(const UnitConfigs& u) {
  WorldRecorder::Setup s;
  s.geo = u.geo;
  s.tau_e_s = u.rrm.waveform_tau_e_s;
  s.waveform_id = u.rrm.waveform_id;
  return s;
}

// The plug-ins of the run in plug-in index order (CH02 Algorithm 2.6, run part): the registration of the build, the
// ParamSet over alg.<s>.* of C (kept in `params` for the run: the host reads it in init()) and m_id.
std::vector<ph::PluginSpec> plugin_specs(const UnitConfigs& u, const cfg::ResolvedConfig& c, const SharedData& shared,
                                         std::vector<std::unique_ptr<cfg::ConfigParamSet>>& params) {
  std::vector<ph::PluginSpec> specs;
  for (const PluginUnit& p : u.plugins) {
    const plugin::detail::Registration* reg = shared.find_plugin(p.alg_id);
    if (reg == nullptr) internal(-1, "a plug-in of policy.plugins is not in the registration table");
    params.push_back(std::make_unique<cfg::ConfigParamSet>(c.tree, shared.schema(), p.config_prefix, c.classes));
    cfg::ConfigParamSet& set = *params.back();
    ph::PluginSpec spec;
    spec.reg = reg;
    spec.params = &set;
    spec.access = &set;
    spec.alg_variant = p.variant;
    // m_id of stage S2 (Algorithm 2.6): the same static function on the same parameters gives the same mask.
    spec.requires_may_change = reg->requires_may_change_of(set);
    set.clear();
    specs.push_back(std::move(spec));
  }
  return specs;
}

}  // namespace

// =====================================================================================================================
// Construction and wiring (CH02 2.4.6)

RunContext::RunContext(const UnitConfigs& units, const cfg::ResolvedConfig& c,
                       const world::scenario::ResolvedScenario& s, const SharedData& shared, log::ILogSink& bus,
                       IRunObserver* observer_or_null)
    : bus_(bus),
      shared_(shared),
      observer_(observer_or_null),
      config_(c),
      scenario_(s),
      units_(units),
      env_(s.env),
      rng_(static_cast<std::uint64_t>(units.master_seed), units.run_index),
      radar_(units_.rrm, units_.radar, s.env->pattern, units_.host.may_change),
      targets_impl_(target_config(s, rng_), world::scenario::target_specs(s), target_findings_),
      rcs_(units_.rcs, rng_.master(), rng_.run(), rng_.slot(rng::Purpose::Rcs)),
      sensor_impl_(sensor_setup(units_, rng_, radar_.pattern()), targets_impl_, rcs_, bus),
      tracks_impl_(units_.tracker, radar_.view(), units_.classes, *this, *this, bus),
      evaluator_impl_(units_.eval, targets_impl_, tracks_impl_, bus),
      oracle_(units_.host.oracle_enabled ? std::make_unique<OracleAccessImpl>(evaluator_impl_, targets_impl_)
                                         : nullptr),
      rrm_impl_(units_.rrm, *this, tracks_impl_, tracks_impl_, *this, bus),
      plugins_impl_(units_.host, plugin_specs(units_, c, shared, plugin_params_), rrm_impl_, tracks_impl_,
                    tracks_impl_, radar_.view(), rng_, oracle_.get(), *this, *this, bus),
      engine_(core::kEngineLimits, *this, observer_or_null),
      view_(engine_, plugins_impl_, rrm_impl_, tracks_impl_, evaluator_impl_, live_),
      recorder_(bus, recorder_setup(units_)) {
  // Stage S3 accepted these targets with the same truth; an error here is a defect of the assembly.
  if (world::target::has_error(target_findings_)) internal(-1, "the target simulation refused the resolved scenario");
  const std::span<const world::TargetId> ids = targets_.target_ids();
  if (ids.size() != units_.eval.targets.size()) internal(-1, "evaluator target list differs from the target simulation");
  for (std::size_t i = 0; i < ids.size(); ++i)
    if (ids[i] != units_.eval.targets[i].id) internal(-1, "evaluator target list differs from the target simulation");

  // target.rcs.* of every target (CH05 5.8.3), as build_unit_configs read and checked them.
  if (units_.rcs_targets.size() != ids.size()) internal(-1, "RCS target list differs from the target simulation");
  for (std::size_t i = 0; i < ids.size(); ++i) {
    if (units_.rcs_targets[i].id != ids[i]) internal(-1, "RCS target list differs from the target simulation");
    rcs_.set_target(units_.rcs_targets[i].id, units_.rcs_targets[i].params);
  }
}

RunContext::~RunContext() = default;

void RunContext::wire() {
  tracks_.connect(rrm_, plugins_);     // IHostJobSink, IHookSink
  rrm_.connect(plugins_, plugins_);    // IDispatchHook, IHookSink
}

RunStatic RunContext::run_static() const {
  RunStatic r = build_run_static(config_, scenario_, units_);
  r.policy_name = plugins_impl_.policy_name();
  for (std::size_t i = 0; i < r.plugins.size() && i < plugins_impl_.plugin_count(); ++i) {
    const auto& meta = plugins_impl_.meta_of(i);
    r.plugins[i].short_name = meta.short_name;
    for (const ph::MetaCopy::Counter& k : meta.counters) r.plugins[i].counter_names.push_back(k.name);
  }
  return r;
}

void RunContext::write_run_start(std::span<const cfg::Message> validation) {
  recorder_.run_start(units_.scenario_id, validation);
}

void RunContext::enqueue_initial_items() {   // CH03 3.3.2 steps 1 - 5; the order fixes the creation sequence numbers
  const Time t_end = units_.t_end_us;
  engine_.enqueue(make_item(EventKind::SCENARIO_END, t_end, 0));                               // 1
  for (const world::TargetId id : targets_.target_ids())                                       // 2, TargetId order
    engine_.enqueue(make_item(EventKind::TRUTH_SPAWN, targets_.lifetime(id).t_spawn_us, id));
  engine_.enqueue(make_item(EventKind::EVAL_TICK, 0, 0));                                      // 3
  const Time tick = control::kCheckPeriodUs;                                                   // 4
  if (tick <= t_end) engine_.enqueue(make_item(EventKind::TM_TICK, tick, 0, 0, /*check number*/ 1));
  rrm_.enqueue_initial_items();                                                                // 5
}

void RunContext::init_plugins() { plugins_.init_all(0); }

void RunContext::finish_run() {
  const Time t_end = units_.t_end_us;
  ++live_.generation;
  plugins_.finalize_all(t_end);   // step 5: PLUGIN_COUNT rows and timeline COUNT records (plug-in host)
  // Step 6: TARGET records and targets.csv rows, the evaluator's tracks.csv columns; then the tracks.csv rows close
  // in TrackId order, the METRIC records are made from the summary rows as the evaluator returns them (a defined
  // QUANT row carries Q_p in y, eval::RunEvalSummary), and the QUANT records follow.
  const eval::RunEvalSummary summary = evaluator_.finish();
  std::sort(track_ids_.begin(), track_ids_.end());
  for (const TrackId id : track_ids_) bus_.row_close(fid::kTracks, rec::tracks_key(id));
  bus_.emit_run_metrics(summary.rows);
  evaluator_.emit_quant();
}

// =====================================================================================================================
// core::IEngineHandlers

bool RunContext::stale(const core::QueueItem& e) const {
  const auto kind = static_cast<EventKind>(e.kind);
  if (kind == EventKind::ADMISSION_TIMEOUT) return plugins_.stale(e);
  return (kind == EventKind::JOB_RELEASE || kind == EventKind::JOB_EXPIRE) && rrm_.stale(e);
}

bool RunContext::wakes_control(const core::QueueItem& e) const { return core::wakes_control_class(e.key.cls); }

void RunContext::handle(const core::QueueItem& e) {   // the table of CH02 2.3.2a
  const auto kind = static_cast<EventKind>(e.kind);
  const Time t = e.key.t_us;
  const std::uint64_t target = core::target_of(e.key);
  live_.last_kind = e.kind;
  ++live_.generation;
  in_truth_item_ = e.key.cls == 1 || e.key.cls == 3;   // truth items and EVAL_TICK reach no control code
  switch (kind) {
    case EventKind::TRUTH_SPAWN:
      on_truth_spawn(static_cast<world::TargetId>(target), t);
      break;
    case EventKind::TRUTH_END: {
      const auto id = static_cast<world::TargetId>(target);
      const auto why = static_cast<world::TruthEndReason>(e.a);
      recorder_.truth_end(id, t, why);
      evaluator_.on_truth_end(id, t, why);
      --live_targets_;
      break;
    }
    case EventKind::LOOK_END:
      on_look_end(e.a, t);
      break;
    case EventKind::EVAL_TICK:
      on_eval_tick(t);
      break;
    case EventKind::HOOK_LOOK_COMPLETE:
      plugins_.deliver(e);
      // The look's row waits for its hook (CH12 12.5.1): it closes with the other rows at the end of this item.
      // Payload word b != 0: a look-end item made by IHookSink::hook_look_end; word c is its JobId.
      for (LookRow& r : look_rows_)
        if (r.after_hook && (e.b != 0 ? r.job == e.c : r.track == static_cast<TrackId>(target))) r.after_hook = false;
      break;
    case EventKind::HOOK_TRACK_DELETED:
    case EventKind::HOOK_TRACK_CONFIRMED:
    case EventKind::HOOK_JOB_DISCARDED:
    case EventKind::PLUGIN_TIMER:
    case EventKind::ADMISSION_TIMEOUT:
      plugins_.deliver(e);
      break;
    case EventKind::CUE:
      on_cue(static_cast<world::TargetId>(target), t);
      break;
    case EventKind::TRACK_INIT:
      tracks_.on_track_init(static_cast<TrackId>(target), t);   // row, track INIT record, evaluator notification
      rrm_.on_track_init(static_cast<TrackId>(target), t);      // first INIT job (CH08 EQ-08-030)
      break;
    case EventKind::TRACK_CONFIRM:
      tracks_.on_track_confirm(static_cast<TrackId>(target), t);
      break;
    case EventKind::RESERVED_BLOCK_END:
    case EventKind::OVERHEAD_END:
    case EventKind::RESERVED_BLOCK_START:
      rrm_.on_block_or_frame(e.kind, e.a, t);
      break;
    case EventKind::FRAME_BOUNDARY:
      rrm_.on_block_or_frame(e.kind, e.a, t);
      plugins_.deliver(e);
      break;
    case EventKind::TM_TICK: {
      tracks_.on_tm_tick(t);
      const Time next = core::time_add_or_abort(t, control::kCheckPeriodUs, t);
      if (next <= units_.t_end_us) engine_.enqueue(make_item(EventKind::TM_TICK, next, 0, 0, e.a + 1));
      break;
    }
    case EventKind::JOB_RELEASE:
      rrm_.on_job_release(e.a, e.version, t);
      break;
    case EventKind::JOB_EXPIRE:
      rrm_.on_job_expire(e.a, e.version, t);
      break;
    case EventKind::DWELL_START:
      on_dwell_start(e.a, t);
      break;
    case EventKind::SCENARIO_END:
      on_scenario_end(t);
      break;
    default:
      internal(t, "unknown queue item kind");
  }
  in_truth_item_ = false;
  close_pending_look_rows(t);
}

core::DispatchResult RunContext::dispatch(Time now) {
  live_.last_kind = 0;
  ++live_.generation;
  const core::DispatchResult r = rrm_.dispatch(now);
  if (r == core::DispatchResult::STARTED) {
    // CH02 Algorithm 2.1: the resource manager started a look and enqueued its DWELL_START and LOOK_END items; the
    // sensor call belongs to the run assembler. A SEARCH look has no dwell commands (CH08 8.3a.3).
    if (const control::StartedLook* look = rrm_.started_look()) {
      live_.n_running_dwells = 0;
      if (!look->cmd.empty())
        sensor_.begin_look(look->exec.ts_us, look->exec.k, look->exec.dwell_us, target_of(look->exec.track));
    }
  }
  close_pending_look_rows(now);
  return r;
}

world::TargetId RunContext::target_of(TrackId track) const noexcept {
  return track < track_target_.size() ? track_target_[track] : world::kNoTarget;
}

bool RunContext::idle_hook_due(Time now) { return rrm_.idle_hook_due(now); }

void RunContext::call_idle_hook(Time now) {
  live_.last_kind = 0;
  ++live_.generation;
  plugins_.on_beam_idle(now);
  close_pending_look_rows(now);
}

// =====================================================================================================================
// Queue-item handlers

void RunContext::on_truth_spawn(world::TargetId id, Time t) {
  recorder_.truth_spawn(targets_.query_enu(id, t), t);
  evaluator_.on_truth_spawn(id, t);
  ++live_targets_;
  // TRUTH_END, CUE in this order (CH03 3.3.2); both times are functions of the truth alone. The truth item comes
  // from the lifetime of ITargetSim (CH03 3.2.4): t_stop = min(t_spawn + L_decl, T_end), TRUTH_END only when
  // t_stop < T_end, with reason DECLARED_END.
  const world::Lifetime life = targets_.lifetime(id);
  if (life.t_stop_us < units_.t_end_us)
    engine_.enqueue(make_item(EventKind::TRUTH_END, life.t_stop_us, id, 0,
                              static_cast<std::uint64_t>(world::TruthEndReason::DECLARED_END)));
  if (const std::optional<world::CueEvent> cue = targets_.cue(id))
    engine_.enqueue(make_item(EventKind::CUE, cue->t_us, id));
}

void RunContext::on_eval_tick(Time t) {
  // truth/1 SAMPLE and truth.csv of the targets alive at t, TargetId ascending (CH12 12.8.4), then the evaluator.
  for (const world::TargetId id : targets_.target_ids()) {
    const world::TruthStateEnu s = targets_.query_enu(id, t);
    if (s.alive) recorder_.truth_sample(s, t);
  }
  evaluator_.on_eval_tick(t);
  const Time next = core::time_add_or_abort(t, eval::kEvalGridUs, t);
  if (next <= units_.t_end_us) engine_.enqueue(make_item(EventKind::EVAL_TICK, next, 0));
}

void RunContext::on_cue(world::TargetId id, Time t) {
  std::optional<world::CueEvent> ev = targets_.cue(id);
  if (!ev || ev->t_us != t) internal(t, "CUE item without the target's cue");
  ev->cue.cue_id = cue_counter_++;   // run cue counter, in processing order (CH05 5.9.2)
  cue_target_.push_back(id);
  recorder_.cue(*ev);
  evaluator_.on_cue(*ev);            // (TargetId, cue_id) for the evaluator
  tracks_.on_cue(ev->cue, t);        // the Cue alone for the control software: no target identity
}

void RunContext::on_dwell_start(std::uint64_t index, Time t) {   // CH02 Algorithm 2.1, DWELL_START
  const control::StartedLook* look = rrm_.started_look();
  if (look == nullptr || index >= look->cmd.size()) internal(t, "DWELL_START outside the started look");
  const core::DwellCommand& cmd = look->cmd[static_cast<std::size_t>(index)];
  recorder_.dwell_start(look->exec, cmd);   // timeline DWELL record, before the sensor runs
  sensor_.execute_dwell(cmd);
  if (live_.n_running_dwells < live_.running_dwells.size())
    live_.running_dwells[live_.n_running_dwells++] = core::RunningDwell{cmd.r_hat_m, cmd.b_hat_rad, cmd.e_hat_rad, t};
}

void RunContext::on_look_end(JobId job, Time t) {   // CH02 Algorithm 2.1, LOOK_END
  const control::StartedLook* look = rrm_.started_look();
  if (look == nullptr || look->exec.job != job) internal(t, "LOOK_END of a job that is not the started look");
  const bool computed = !look->cmd.empty();
  in_look_end_ = true;
  look_hook_enqueued_ = false;
  rrm_.on_look_end_host(job, t);   // beam FREE, DONE, LOOK_END and DEADLINE_MISS rows, timeline JOB, job_record
  if (computed) {
    sensor_.finish_look(ret_, side_);                // fills the slot buffers in place
    recorder_.look_returned(*look, ret_, side_, t);   // meas DET then TRUTH_ROW, before association
    evaluator_.on_sidecar(side_);                     // truth path before the control path (REQ-ARC-004)
  }
  if (look->exec.kind == plugin::JobKind::SEARCH) rrm_.search_next(job, t);   // CH08 Algorithm 8.7
  if (computed) {
    tracks_.on_look_end(look->exec, ret_, t);         // control path: LookReturn only
    recorder_.look_closed(*look, side_, evaluator_, targets_);
  }
  plugins_.hook_look_end(job, t);   // LOOK_END of every job kind for policy-interface plug-ins; nothing otherwise
  // The DONE look's row waits for the HOOK_LOOK_COMPLETE that this processing enqueued, if any (CH12 12.5.1).
  if (look_hook_enqueued_)
    for (LookRow& r : look_rows_)
      if (r.job == job) r.after_hook = true;
  in_look_end_ = false;
  live_.last_look = core::FinishedLook{look->exec.kind, look->exec.track};
  live_.n_running_dwells = 0;
  ret_.clear();
  side_.clear();
}

void RunContext::on_scenario_end(Time t) {   // CH03 3.3.3, CH12 Algorithm 12.1b steps 1 - 4
  recorder_.scenario_end(t, live_targets_, static_cast<std::int64_t>(tracks_.live_tracks().size()));
  evaluator_.on_scenario_end(t);   // last F1 judgements, censoring of the live targets
  tracks_.on_scenario_end(t);      // remaining tracks end in TrackId order; no job cancelled, no hook
  rrm_.on_scenario_end(t);         // JOB_UNSERVED rows and timeline JOB records, JobId order
}

// =====================================================================================================================
// looks.csv row closes (CH12 12.5.1, 12.5.2): at the row time of a job, the dispatcher's columns (the terminal
// processing of the job ends here: next_*, n_decisions), then the evaluator's columns, then the close. Track
// management sent its columns inside the LOOK_END processing.

void RunContext::close_look_row(JobId job, TrackId track, Time now) {
  rrm_.fill_look_row(job, now);                  // 2 - 37 and 126, and 38 - 97 empty unless track management sent them
  evaluator_.fill_look_row(job, track, now);     // 98 - 125
  bus_.row_close(fid::kLooks, rec::looks_key(job, track));
}

void RunContext::close_pending_look_rows(Time now) {
  if (look_rows_.empty()) return;
  std::size_t kept = 0;
  for (std::size_t i = 0; i < look_rows_.size(); ++i) {
    if (look_rows_[i].after_hook) {
      look_rows_[kept++] = look_rows_[i];
    } else {
      close_look_row(look_rows_[i].job, look_rows_[i].track, now);
    }
  }
  look_rows_.resize(kept);
}

// =====================================================================================================================
// core::IEvalTap and core::IEventSink: the calls of the control software

void RunContext::note_control_call() noexcept {
  if (in_truth_item_) ++control_calls_in_truth_items_;
}

void RunContext::before_pointing(TrackId track, Time t0, const PredictResult& x, const core::DwellAim& aim) {
  note_control_call();
  evaluator_.check_before_pointing(track, t0, x, aim);
}

void RunContext::track_record(const core::TrackRecordView& r) {
  note_control_call();
  // An ACQUIRE least-squares fix is notified as an update and has no updates.csv row (CH12 12.5.4): neither track
  // management nor the evaluator sends columns for it, so no row is closed.
  const bool fix = r.kind == core::TrackRecordKind::TRACK_UPDATE && r.ls_fix;
  evaluator_.on_track_record(r);
  if (r.kind == core::TrackRecordKind::TRACK_INIT) {
    track_ids_.push_back(r.track_id);
    if (r.cause != core::records::InitCause::CUE || r.source_id >= cue_target_.size())
      internal(r.t_us, "TRACK_INIT without a cue of this run");
    track_target_.resize(std::size_t{r.track_id} + 1, world::kNoTarget);   // track IDs ascend in creation order
    track_target_[r.track_id] = cue_target_[r.source_id];
    live_.add(LiveState::N_TRACKS);
  } else if (r.kind == core::TrackRecordKind::TRACK_UPDATE && !fix) {
    // updates.csv (CH12 12.5.4): the tracker's and the evaluator's columns are in; the row closes right away.
    const DetectionId first = r.det_ids.empty() ? DetectionId{0} : r.det_ids.front();
    bus_.row_close(fid::kUpdates, rec::update_key(r.track_id, first));
  }
}

void RunContext::before_track_removed(TrackId track, Time t, core::TerminationReason why) {
  note_control_call();
  evaluator_.check_at_termination(track, t, why);
}

void RunContext::job_record(const core::JobRecordView& r) {
  note_control_call();
  evaluator_.on_job_record(r);
  tracks_.on_job_end(r);   // tracks.csv n_cancelled, n_discarded; before the track's columns of a termination
  switch (r.state) {
    case plugin::JobState::DONE:
      live_.add(LiveState::N_LOOKS);
      if (r.end_us > r.deadline_us) live_.add(LiveState::DEADLINE_MISS);
      break;
    case plugin::JobState::DISCARDED: live_.add(LiveState::N_JOBS_DISCARDED); break;
    case plugin::JobState::CANCELLED: live_.add(LiveState::N_JOBS_CANCELLED); break;
    case plugin::JobState::PENDING:
    case plugin::JobState::RELEASED: live_.add(LiveState::N_JOBS_UNSERVED); break;
    case plugin::JobState::RUNNING: break;
  }
  look_rows_.push_back(LookRow{r.job_id, r.track_id, false});   // one looks.csv row per job (CH12 12.5.1)
}

void RunContext::policy_action(TrackId track, Time t, core::PolicyAction action) {
  note_control_call();
  evaluator_.on_policy_action(track, t, action);
}

void RunContext::stop_record(core::StopKind kind, Time start_us, Time end_us) {
  note_control_call();
  evaluator_.on_stop(kind, start_us, end_us);
  live_.add(LiveState::N_STOPS);
}

void RunContext::reserved_block(std::uint64_t block, Time start_us, Time end_us) {
  note_control_call();
  evaluator_.on_reserved_block(block, start_us, end_us);
}

void RunContext::clamp_record(JobId job, Time release_req_us, Time release_us) {
  note_control_call();
  evaluator_.on_clamp(job, release_req_us, release_us);
  live_.add(LiveState::N_CLAMP);
}

void RunContext::decision_record(std::uint16_t plugin_index, std::uint16_t decision_kind, Time t) {
  note_control_call();
  evaluator_.on_decision(plugin_index, decision_kind, t);
  live_.add(LiveState::N_DECISIONS);
}

void RunContext::enqueue(const core::QueueItem& item) {
  note_control_call();
  if (in_look_end_ && static_cast<EventKind>(item.kind) == EventKind::HOOK_LOOK_COMPLETE) look_hook_enqueued_ = true;
  engine_.enqueue(item);
}

}  // namespace sim::app
