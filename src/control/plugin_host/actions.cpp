// SPDX-License-Identifier: MIT
// src/control/plugin_host/actions.cpp (sim_control). CH08 8.6a.1: every check of the action table in table order (the
// first failure is returned), then the effect function of the resource manager or the track management (CH02 2.4.3).
// report_decision and count are in accounting.cpp.
#include <algorithm>

#include "control/plugin_host/host.hpp"
#include "core/errors.hpp"

namespace sim::control::plugin_host {

using plugin::ApiStatus;
using plugin::Layer;
using plugin::MayChange;
using plugin::ReleaseMode;

namespace {
constexpr Time kPeriodMax = 3600000000;   // J5: 3.6e9 us

bool permitted(plugin::MayChangeMask mask, MayChange item) noexcept {
  return (mask & static_cast<plugin::MayChangeMask>(item)) != 0;
}
}  // namespace

plugin::ApiStatus PluginHost::check_request_look(const plugin::LookRequest& req, rrm::RequestPreview& p) const {
  const Time t = now_;
  const TrackId trk = req.track;
  // A confirmed track without its admission: deferred, or still inside its confirmation hook (only a plug-in of the
  // policy interface that owns L1 and L3 can ask there).
  if (trk != 0 && (deferred(trk) || (trk == in_confirm_of_ && accepted_.count(trk) == 0)))
    return ApiStatus::ERR_NOT_ADMITTED;
  if (!visible_to(Layer::L1, trk)) return ApiStatus::ERR_NO_TRACK;
  if (rrm_.unstarted_of(rrm::TaskKey{plugin::JobKind::TRACK, trk}) != nullptr) return ApiStatus::ERR_PENDING_EXISTS;
  const bool periodic = req.mode == ReleaseMode::PERIODIC;
  if ((!periodic && req.mode != ReleaseMode::EXPLICIT) ||
      (periodic && (req.release_us != plugin::kNoTime || req.deadline_us != plugin::kNoTime)) ||
      (!periodic && req.period_us != plugin::kNoTime))
    return ApiStatus::ERR_OUT_OF_RANGE;
  if (req.k < 0 || req.k > radar_.max_dwells_per_look()) return ApiStatus::ERR_OUT_OF_RANGE;
  const int kd = rrm_.k_decl(trk);
  if (req.k != 0 && req.k != kd && !permitted(cfg_.may_change, MayChange::K)) return ApiStatus::ERR_NOT_PERMITTED;
  if (!periodic && !(req.release_us >= 0 && req.release_us <= req.deadline_us && req.deadline_us < kTimeEnd))
    return ApiStatus::ERR_OUT_OF_RANGE;   // J4
  if (periodic && !(req.period_us >= radar_.min_revisit_us() && req.period_us <= kPeriodMax))
    return ApiStatus::ERR_OUT_OF_RANGE;   // J5
  if (periodic) {   // basis job (Algorithm 8.1's L) RUNNING
    const rrm::JobRecord* basis = rrm_.jobs().basis_of(rrm::TaskKey{plugin::JobKind::TRACK, trk});
    if (basis != nullptr && basis->state == plugin::JobState::RUNNING) return ApiStatus::ERR_ALREADY_STARTED;
  }
  // J7: l >= max(r_J, t_now); l + 1 must stay inside the time domain for the expiry.
  if (req.latest_start_us != plugin::kNoTime && !(req.latest_start_us >= 0 && req.latest_start_us < kTimeEnd - 1))
    return ApiStatus::ERR_OUT_OF_RANGE;
  p = rrm_.preview_request(req, t);
  if (req.latest_start_us != plugin::kNoTime && req.latest_start_us < std::max(p.r, t))
    return ApiStatus::ERR_OUT_OF_RANGE;
  return p.status;   // expiry <= max(r, t)
}

plugin::RequestResult PluginHost::act_request_look(const plugin::LookRequest& req) {
  rrm::RequestPreview p;
  const ApiStatus st = check_request_look(req, p);
  if (st != ApiStatus::OK) return {fail("request_look", st), 0};
  return {ApiStatus::OK, rrm_.request_look(req, now_)};
}

plugin::LookPreview PluginHost::read_preview(const plugin::LookRequest& req) const {
  rrm::RequestPreview p;
  const ApiStatus st = check_request_look(req, p);
  if (st != ApiStatus::OK) return {.status = st};
  const int k = req.k == 0 ? rrm_.k_decl(req.track) : req.k;
  const rrm::LookCost c = rrm_.look_cost(plugin::JobKind::TRACK, req.track, p.r, k, now_);
  return {ApiStatus::OK, p.r, static_cast<std::int8_t>(k), c.dwell_us, c.exec_us};
}

plugin::ApiStatus PluginHost::check_update_pending(TrackId trk, const plugin::PendingUpdate& upd,
                                                   rrm::UpdatePreview& p) const {
  const Time t = now_;
  if (!visible_to(Layer::L1, trk)) return ApiStatus::ERR_NO_TRACK;
  if (rrm_.unstarted_of(rrm::TaskKey{plugin::JobKind::TRACK, trk}) == nullptr)
    return rrm_.track_look_running(trk) ? ApiStatus::ERR_ALREADY_STARTED : ApiStatus::ERR_NO_PENDING;
  if (upd.k) {   // same rules and order as request_look
    if (*upd.k < 0 || *upd.k > radar_.max_dwells_per_look()) return ApiStatus::ERR_OUT_OF_RANGE;
    if (*upd.k != 0 && *upd.k != rrm_.k_decl(trk) && !permitted(cfg_.may_change, MayChange::K))
      return ApiStatus::ERR_NOT_PERMITTED;
  }
  // Validate the requested times (J4) before comparing the latest start with the clamped release (J7, CH08 8.2).
  const bool times_given = upd.release_us.has_value() || upd.deadline_us.has_value();
  const rrm::JobRecord& j = *rrm_.unstarted_of(rrm::TaskKey{plugin::JobKind::TRACK, trk});
  const Time r_req = upd.release_us ? *upd.release_us : j.release_req_us;
  const Time d = upd.deadline_us ? *upd.deadline_us : j.deadline_us;
  if (times_given && !(r_req >= 0 && r_req <= d && d < kTimeEnd)) return ApiStatus::ERR_OUT_OF_RANGE;
  if (upd.latest_start_us && !(*upd.latest_start_us >= 0 && *upd.latest_start_us < kTimeEnd - 1))
    return ApiStatus::ERR_OUT_OF_RANGE;
  p = rrm_.preview_update(trk, upd, t);
  if (upd.latest_start_us && !(*upd.latest_start_us >= std::max(p.r, t))) return ApiStatus::ERR_OUT_OF_RANGE;   // J7
  if (p.x != plugin::kNoTime && p.x <= std::max(p.r, t)) return ApiStatus::ERR_OUT_OF_RANGE;
  return ApiStatus::OK;
}

plugin::ApiStatus PluginHost::act_update_pending(TrackId trk, const plugin::PendingUpdate& upd) {
  rrm::UpdatePreview p;
  const ApiStatus st = check_update_pending(trk, upd, p);
  if (st != ApiStatus::OK) return fail("update_pending", st);
  rrm_.update_pending(trk, upd, now_);   // Algorithm 8.17 (mode unchanged, no mode check)
  return ApiStatus::OK;
}

plugin::LookPreview PluginHost::read_preview_update(JobId job, const plugin::PendingUpdate& upd) const {
  const rrm::JobRecord* j = rrm_.record(job);
  if (j == nullptr) return {.status = ApiStatus::ERR_NO_PENDING};
  if (j->kind != plugin::JobKind::TRACK || !visible_to(Layer::L1, j->track)) return {.status = ApiStatus::ERR_NO_TRACK};
  if (j->state == plugin::JobState::RUNNING) return {.status = ApiStatus::ERR_ALREADY_STARTED};
  if (!rrm::is_unstarted(j->state)) return {.status = ApiStatus::ERR_NO_PENDING};
  rrm::UpdatePreview p;
  const ApiStatus st = check_update_pending(j->track, upd, p);   // an unstarted job is the one its track has
  if (st != ApiStatus::OK) return {.status = st};
  const rrm::LookCost c = rrm_.updated_cost(*j, p.r, p.k, now_);
  return {ApiStatus::OK, p.r, static_cast<std::int8_t>(p.k), c.dwell_us, c.exec_us};
}

plugin::ApiStatus PluginHost::act_cancel_pending(TrackId trk) {
  if (!visible_to(Layer::L1, trk)) return fail("cancel_pending", ApiStatus::ERR_NO_TRACK);
  if (rrm_.unstarted_of(rrm::TaskKey{plugin::JobKind::TRACK, trk}) == nullptr) {
    return fail("cancel_pending",
                rrm_.track_look_running(trk) ? ApiStatus::ERR_ALREADY_STARTED : ApiStatus::ERR_NO_PENDING);
  }
  rrm_.cancel_pending(trk, now_);   // Algorithm 8.18, cause PLUGIN; the track coasts
  return ApiStatus::OK;
}

plugin::ApiStatus PluginHost::act_reject(TrackId trk) {
  if (trk == 0 || trk != in_confirm_of_) return fail("reject", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  if (!permitted(cfg_.may_change, MayChange::REJECT)) return fail("reject", ApiStatus::ERR_NOT_PERMITTED);
  rejected_.insert(trk);   // mark only; termination after the L3 hook returns (Algorithm 8.12); a repeat is OK, once
  return ApiStatus::OK;
}

plugin::ApiStatus PluginHost::act_drop(TrackId trk) {
  if (!visible_to(Layer::L3, trk)) return fail("drop", ApiStatus::ERR_NO_TRACK);
  if (rrm_.track_look_running(trk)) return fail("drop", ApiStatus::ERR_ALREADY_STARTED);
  if (!permitted(cfg_.may_change, MayChange::SHED)) return fail("drop", ApiStatus::ERR_NOT_PERMITTED);
  if (trk == in_confirm_of_) return fail("drop", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  // Effects at once (CH07 7.10.3 termination order): evaluator, TRACK_DELETE + TRACK_SHED, job cancellation,
  // HOOK_TRACK_DELETED (through hook_track_deleted, which also ends the visibility).
  tracks_.terminate_by_policy(trk, core::PolicyAction::SHED, now_);
  return ApiStatus::OK;
}

plugin::ApiStatus PluginHost::act_submit_plan(std::span<const plugin::PlanEntry> entries) {
  if (rrm_.config().timeline != rrm::TimelineVariant::PLANNED) return fail("submit_plan", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  const auto p = static_cast<std::uint16_t>(current_plugin());
  const rrm::PlanVerdict v = rrm_.plan_conflicts(entries, now_);
  if (!v.ok) {
    rrm_.reject_plan(v, p, now_);   // PLAN_REJECT; the earlier plan stays (atomic replacement)
    return fail("submit_plan", ApiStatus::ERR_PLAN_CONFLICT);
  }
  rrm_.submit_plan(entries, p, now_);
  return ApiStatus::OK;
}

plugin::ApiStatus PluginHost::act_set_timer(plugin::Layer layer, Time delay_us, std::uint64_t tag, bool from_init) {
  const std::size_t p = current_plugin();
  if (slots_[p].policy != nullptr && !subscribes(p, plugin::PolicyEvent::TIMER))
    return fail("set_timer", ApiStatus::ERR_NOT_SUBSCRIBED);
  if (delay_us < 1 || delay_us >= kTimeEnd - now_) return fail("set_timer", ApiStatus::ERR_OUT_OF_RANGE);
  if (from_init && (slots_[p].meta.layers & static_cast<plugin::LayerMask>(layer)) == 0)
    return fail("set_timer", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  queue_.enqueue(core::make_item(core::EventKind::PLUGIN_TIMER, core::time_add_or_abort(now_, delay_us, now_), p, 0,
                                 tag, static_cast<std::uint64_t>(layer)));
  return ApiStatus::OK;
}

// ------------------------------------------------------------------------------------------------ PolicyContext
// The role check first (ERR_FORBIDDEN_FOR_LAYER for a role the plug-in does not own), then the checks and effects of
// the layer action, or the admission state machine.

plugin::LookPreview PluginHost::pol_preview(const plugin::LookRequest& req) const {
  if (!owns(current_plugin(), Layer::L1)) return {.status = ApiStatus::ERR_FORBIDDEN_FOR_LAYER};
  return read_preview(req);
}

plugin::LookPreview PluginHost::pol_preview_update(JobId job, const plugin::PendingUpdate& upd) const {
  if (!owns(current_plugin(), Layer::L1)) return {.status = ApiStatus::ERR_FORBIDDEN_FOR_LAYER};
  return read_preview_update(job, upd);
}

plugin::RequestResult PluginHost::pol_request_look(const plugin::LookRequest& req) {
  if (!owns(current_plugin(), Layer::L1)) return {fail("request_look", ApiStatus::ERR_FORBIDDEN_FOR_LAYER), 0};
  return act_request_look(req);
}

plugin::ApiStatus PluginHost::pol_update_pending(TrackId trk, const plugin::PendingUpdate& upd) {
  if (!owns(current_plugin(), Layer::L1)) return fail("update_pending", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  return act_update_pending(trk, upd);
}

plugin::ApiStatus PluginHost::pol_cancel_pending(TrackId trk) {
  if (!owns(current_plugin(), Layer::L1)) return fail("cancel_pending", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  return act_cancel_pending(trk);
}

plugin::ApiStatus PluginHost::pol_submit_plan(std::span<const plugin::PlanEntry> entries) {
  if (!owns(current_plugin(), Layer::L2)) return fail("submit_plan", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  return act_submit_plan(entries);
}

plugin::ApiStatus PluginHost::pol_defer(TrackId trk) {
  if (!owns(current_plugin(), Layer::L3)) return fail("defer_admission", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  if (trk == 0 || trk != in_confirm_of_) {   // only the track being confirmed can be deferred
    return fail("defer_admission",
                (deferred(trk) || visible(trk)) ? ApiStatus::ERR_ADMISSION_STATE : ApiStatus::ERR_NO_TRACK);
  }
  if (accepted_.count(trk) != 0 || rejected_.count(trk) != 0) return fail("defer_admission", ApiStatus::ERR_ADMISSION_STATE);
  if (deferred(trk)) return ApiStatus::OK;   // a repeat neither moves the limit nor makes a second item
  Deferred d{now_, plugin::kNoTime, ++defer_generation_};
  if (cfg_.admission_defer_max_us < kTimeEnd - now_) {   // a limit outside the time domain never comes
    d.deadline_us = now_ + cfg_.admission_defer_max_us;
    queue_.enqueue(core::make_item(core::EventKind::ADMISSION_TIMEOUT, d.deadline_us, trk, d.generation));
  }
  deferred_[trk] = d;
  ++admission_.deferred;
  events_.admission(trk, now_, core::PolicyAction::DEFER,
                    rrm::AdmissionDetails{.owner = static_cast<std::uint16_t>(owner_[2]), .limit = d.deadline_us});
  return ApiStatus::OK;
}

plugin::ApiStatus PluginHost::pol_admit(TrackId trk) {
  if (!owns(current_plugin(), Layer::L3)) return fail("admit", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  const bool in_confirm = trk != 0 && trk == in_confirm_of_;
  if (!in_confirm && !deferred(trk)) return fail("admit", visible(trk) ? ApiStatus::ERR_ADMISSION_STATE : ApiStatus::ERR_NO_TRACK);
  if (rejected_.count(trk) != 0) return fail("admit", ApiStatus::ERR_ADMISSION_STATE);
  if (tracks_.view(trk) == nullptr) return fail("admit", ApiStatus::ERR_NO_TRACK);
  const bool was_deferred = deferred_.erase(trk) != 0;   // its ADMISSION_TIMEOUT item is stale from here
  accepted_.insert(trk);   // at once: a request_look of the same hook finds the track
  if (was_deferred) {
    ++admission_.admitted;
    events_.admission(trk, now_, core::PolicyAction::ADMIT,
                      rrm::AdmissionDetails{.owner = static_cast<std::uint16_t>(owner_[2])});
  }
  // Inside the confirmation delivery the other recipients are called next in any case; later, their confirmation
  // hooks follow this call (drain_admitted).
  if (!in_confirm) admitted_pending_.push_back(trk);
  return ApiStatus::OK;
}

plugin::ApiStatus PluginHost::pol_reject(TrackId trk) {
  if (!owns(current_plugin(), Layer::L3)) return fail("reject", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  if (trk != 0 && trk == in_confirm_of_) {   // as the L3 action: a mark, the termination follows the hook
    if (accepted_.count(trk) != 0) return fail("reject", ApiStatus::ERR_ADMISSION_STATE);
    if (!permitted(cfg_.may_change, MayChange::REJECT)) return fail("reject", ApiStatus::ERR_NOT_PERMITTED);
    if (deferred_.erase(trk) != 0) {
      ++admission_.rejected;   // deferred and rejected in one hook: one of each, as the two TRACK_ADMISSION rows
      events_.admission(trk, now_, core::PolicyAction::REJECT,
                        rrm::AdmissionDetails{.owner = static_cast<std::uint16_t>(owner_[2])});
    }
    rejected_.insert(trk);
    return ApiStatus::OK;
  }
  if (!deferred(trk)) return fail("reject", visible(trk) ? ApiStatus::ERR_ADMISSION_STATE : ApiStatus::ERR_NO_TRACK);
  if (!permitted(cfg_.may_change, MayChange::REJECT)) return fail("reject", ApiStatus::ERR_NOT_PERMITTED);
  deferred_.erase(trk);
  ++admission_.rejected;
  events_.admission(trk, now_, core::PolicyAction::REJECT,
                    rrm::AdmissionDetails{.owner = static_cast<std::uint16_t>(owner_[2])});
  tracks_.terminate_by_policy(trk, core::PolicyAction::REJECT, now_);   // effects at once, as drop
  return ApiStatus::OK;
}

plugin::ApiStatus PluginHost::pol_drop(TrackId trk) {
  if (!owns(current_plugin(), Layer::L3)) return fail("drop", ApiStatus::ERR_FORBIDDEN_FOR_LAYER);
  if (deferred(trk)) return fail("drop", ApiStatus::ERR_NOT_ADMITTED);   // a deferred track is rejected, not dropped
  // A deferred track admitted earlier in this call: the other recipients get its confirmation when the call returns,
  // and it can be dropped from then on.
  if (std::find(admitted_pending_.begin(), admitted_pending_.end(), trk) != admitted_pending_.end())
    return fail("drop", ApiStatus::ERR_ADMISSION_STATE);
  return act_drop(trk);
}

plugin::ApiStatus PluginHost::pol_set_timer(Time delay_us, std::uint64_t tag) {
  const std::size_t p = current_plugin();
  if (!subscribes(p, plugin::PolicyEvent::TIMER)) return fail("set_timer", ApiStatus::ERR_NOT_SUBSCRIBED);
  if (delay_us < 0 || delay_us >= kTimeEnd - now_) return fail("set_timer", ApiStatus::ERR_OUT_OF_RANGE);
  std::uint64_t depth = 0;
  if (delay_us == 0) {
    // A zero-delay timer runs in this microsecond after the running event and before the dispatch (class 6 item at
    // the current time). Timers that set one another this way, directly or from a hook that a timer hook caused in
    // the same microsecond (HookSlot::chain), form a chain; its length is limited.
    depth = timer_depth_ + 1;
    if (depth > kZeroTimerChainMax) {
      // Raised again when the call returns, in case the plug-in catches this abort. Set before the row is written:
      // writing can fail too.
      const bool first = !call_->fatal;
      call_->fatal = true;
      if (first) {   // one row per call; "<hook>:set_timer" (the hook is on_timer, or a hook a timer caused)
        tag_buf_.assign(call_->hook);
        tag_buf_.append(":set_timer");
        events_.record({.token = "PLUGIN_ERROR", .t_us = now_, .i1 = static_cast<std::int64_t>(p),
                        .reason = "ZERO_TIMER_LIMIT", .tag = tag_buf_});
      }
      core::abort_run_from(core::Source::PLUGIN, core::ErrorClass::PLG, now_, "PLUGIN_ZERO_TIMER_LIMIT",
                           "{}: more than {} zero-delay timers in a chain",
                           core::plugin_id(slots_[p].meta.alg_id).view(), kZeroTimerChainMax);
    }
  }
  // Payload word b = 0: a timer of the policy interface (the layer timers carry their Layer value there).
  queue_.enqueue(core::make_item(core::EventKind::PLUGIN_TIMER, core::time_add_or_abort(now_, delay_us, now_), p, 0,
                                 tag, 0, depth));
  return ApiStatus::OK;
}

}  // namespace sim::control::plugin_host
