// SPDX-License-Identifier: MIT
// src/control/plugin_host/host.cpp (sim_control). Plugin host: layer table and plugin index (CH08 8.6.2), the run
// part of CH02 Algorithm 2.6 (factory, init, meta copy and its checks, finalize), Algorithm 8.12 DELIVER_HOOK with
// the call wrapper (exceptions, STRICT stop, MXCSR checks), the L2 calls of Algorithm 8.4 and the policy name.
#include "control/plugin_host/host.hpp"
#include "control/policy_name.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

#include "control/plugin_host/contexts.hpp"
#include "control/rrm/api_adapters.hpp"
#include "core/errors.hpp"
#include "core/failure.hpp"

namespace sim::control::plugin_host {

using core::ErrorClass;
using core::EventKind;
using core::Source;
using plugin::Layer;

namespace {

template <class... Args>
[[noreturn]] void abort_plugin(ErrorClass cls, Time t, std::string_view rule, std::string_view tmpl,
                               const Args&... args) {
  core::abort_run_from(Source::PLUGIN, cls, t, rule, tmpl, args...);
}

// A message with `text` in the last "{}" of tmpl. A text without enough room ends with "...", so that the rest of the
// message stays whole.
template <class... Args>
core::MessageText message_with(std::string_view text, std::string_view tmpl, const Args&... args) noexcept {
  const std::size_t rest = core::format_message(tmpl, args..., "").size();
  return core::format_message(tmpl, args..., core::shortened(text, core::kMessageMax - rest).view());
}

int layer_index(Layer l) noexcept { return l == Layer::L1 ? 0 : (l == Layer::L2 ? 1 : 2); }

std::uint64_t lowest_layer(plugin::LayerMask m) noexcept {
  if (m & static_cast<plugin::LayerMask>(Layer::L1)) return 0;
  if (m & static_cast<plugin::LayerMask>(Layer::L2)) return 1;
  return 2;
}

}  // namespace

MetaCopy copy_meta(const plugin::PluginMeta& m) {
  MetaCopy c;
  c.alg_id = std::string(m.alg_id);
  c.variant = std::string(m.variant);
  c.short_name = std::string(m.short_name);
  c.admission_release_rule = std::string(m.admission_release_rule);
  c.layers = m.layers;
  c.api_required = m.api_required;
  c.l2_mode = m.l2_mode;
  c.requires_may_change = m.requires_may_change;
  for (const auto& d : m.decision_kinds) c.decision_kinds.push_back({std::string(d.name), d.wcet_us});
  for (const auto& x : m.counters) c.counters.push_back({std::string(x.name), x.integer});
  for (const auto& p : m.params) {
    c.params.push_back({std::string(p.key), std::string(p.type), std::string(p.unit), std::string(p.default_value),
                        std::string(p.range), p.scope});
  }
  for (const auto& s : m.citations) c.citations.emplace_back(s);
  c.uses_rng = m.uses_rng;
  c.reads_class_meta = m.reads_class_meta;
  c.events = m.events;
  return c;
}

bool construction_fields_equal(const MetaCopy& a, const MetaCopy& b) {   // every field except variant,
  if (a.alg_id != b.alg_id || a.short_name != b.short_name || a.layers != b.layers) return false;   // requires_may_change
  if (a.api_required.major != b.api_required.major || a.api_required.minor != b.api_required.minor) return false;
  if (a.l2_mode != b.l2_mode || a.uses_rng != b.uses_rng || a.reads_class_meta != b.reads_class_meta) return false;
  if (a.admission_release_rule != b.admission_release_rule || a.citations != b.citations) return false;
  if (a.events != b.events) return false;
  if (a.decision_kinds.size() != b.decision_kinds.size()) return false;   // and decision wcet_us (8.6.5)
  for (std::size_t i = 0; i < a.decision_kinds.size(); ++i)
    if (a.decision_kinds[i].name != b.decision_kinds[i].name) return false;
  if (a.counters.size() != b.counters.size()) return false;
  for (std::size_t i = 0; i < a.counters.size(); ++i)
    if (a.counters[i].name != b.counters[i].name || a.counters[i].integer != b.counters[i].integer) return false;
  if (a.params.size() != b.params.size()) return false;
  for (std::size_t i = 0; i < a.params.size(); ++i) {
    const auto& x = a.params[i];
    const auto& y = b.params[i];
    if (x.key != y.key || x.type != y.type || x.unit != y.unit || x.default_value != y.default_value ||
        x.range != y.range || x.scope != y.scope)
      return false;
  }
  return true;
}

PluginHost::PluginHost(const HostConfig& cfg, std::vector<PluginSpec> plugins, rrm::ResourceManager& rrm,
                       control::ITrackManager& tracks, control::ITracker& tracker, const plugin::RadarView& radar,
                       core::IPluginRngFactory& rng_factory, const core::IOracleAccess* oracle,
                       core::IEventSink& queue, core::IEvalTap& tap, core::IRecordSink& bus)
    : own_tracks_(std::make_unique<rrm::TrackSourceAdapter>(tracker, tracks)),
      own_events_(std::make_unique<rrm::RrmEventsAdapter>(tap, bus)),
      cfg_(cfg),
      rrm_(rrm),
      tracks_(*own_tracks_),
      queue_(queue),
      events_(*own_events_),
      radar_(radar),
      rng_factory_(rng_factory),
      oracle_(oracle),
      timeline_(*this) {
  for (PluginSpec& p : plugins) {
    Slot s;
    s.spec = std::move(p);
    slots_.push_back(std::move(s));
  }
  create_plugins();
}

PluginHost::PluginHost(const HostConfig& cfg, std::vector<PluginSpec> plugins, rrm::ResourceManager& rrm,
                       rrm::ITrackSource& tracks, const plugin::RadarView& radar, core::IPluginRngFactory& rng_factory,
                       const core::IOracleAccess* oracle, core::IEventSink& queue, rrm::IRrmEvents& events)
    : cfg_(cfg),
      rrm_(rrm),
      tracks_(tracks),
      queue_(queue),
      events_(events),
      radar_(radar),
      rng_factory_(rng_factory),
      oracle_(oracle),
      timeline_(*this) {
  for (PluginSpec& p : plugins) {
    Slot s;
    s.spec = std::move(p);
    slots_.push_back(std::move(s));
  }
  create_plugins();
}

// Plugin objects go before the adapters they may still reach in their destructors (CH02 2.4.6 destruction order).
PluginHost::~PluginHost() { slots_.clear(); }

// ------------------------------------------------------------------------------------------------ call wrapper

template <class F>
void PluginHost::guarded(std::size_t plugin, std::string_view hook, F&& f) {
  const Time t = now_;
  check_mxcsr_before(t);   // E-RES MXCSR_ENGINE; the plugin is not called
  CallState st{plugin, hook, false};
  CallState* const outer = call_;
  call_ = &st;
  const std::string_view alg = slots_[plugin].meta.alg_id;
  try {
    f();
  } catch (const core::RunAbort&) {   // host actions inside the call may abort (E-NUM, E-RES): unchanged
    call_ = outer;
    throw;
  } catch (...) {
    call_ = outer;
    // sim::geo::DomainError (CH02 Algorithm 2.6) and sim::rng::DomainError become E-NUM at the current us, through
    // the one conversion of the tree (core/failure.hpp); the plugin is the source.
    if (std::optional<core::RunError> e = core::run_error_of_current_exception(t)) {
      e->src = Source::PLUGIN;
      e->message = message_with(e->message.view(), "{} {}: {}", core::plugin_id(alg).view(), hook);
      throw core::RunAbort(*e);
    }
    // Any other exception: E-PLG in both modes (8.6b).
    const core::PluginText what = core::current_exception_text();
    events_.record({.token = "PLUGIN_ERROR", .t_us = t, .i1 = static_cast<std::int64_t>(plugin),
                    .reason = "EXCEPTION", .tag = hook});
    abort_plugin(ErrorClass::PLG, t, "PLUGIN_EXCEPTION", "{}",   // rule of 8.6b
                 message_with(what.view(), "{} threw in {}{}{}", core::plugin_id(alg).view(), hook,
                              what.size() == 0 ? "" : ": ").view());
  }
  call_ = outer;
  if (outer == nullptr) {   // outermost call returned: per-call read buffers are no longer referenced
    timeline_.unstarted_.clear();
    timeline_.deleted_.clear();
    visible_cache_.clear();
    view_cache_.clear();
  }
  if (st.fatal) {
    // The zero-delay timer limit was passed inside the call and the plug-in caught the abort: the run stops here.
    abort_plugin(ErrorClass::PLG, t, "PLUGIN_ZERO_TIMER_LIMIT", "{}: more than {} zero-delay timers in a chain",
                 core::plugin_id(alg).view(), kZeroTimerChainMax);
  }
  if (st.failed && cfg_.error_mode == ErrorMode::STRICT) {
    // 8.6b STRICT: the abort rule token is PLUGIN_ERROR.
    abort_plugin(ErrorClass::PLG, t, "PLUGIN_ERROR", "{} {}: {} returned {}", core::plugin_id(alg).view(), hook,
                 st.failed_action, st.failed_status);
  }
  check_mxcsr_after(plugin, hook, t);   // E-PLG MXCSR_PLUGIN
  // Tracks admitted after a deferral inside this call: the confirmation hooks of the other recipients follow the call.
  if (outer == nullptr && !admitted_pending_.empty()) drain_admitted();
}

// A hook of the policy interface: one guarded call with the context of every role the plug-in owns.
template <class F>
void PluginHost::policy_call(std::size_t plugin, std::string_view hook, F&& f) {
  guarded(plugin, hook, [&] {
    PolicyCtx ctx(*this, plugin, read_layer(plugin));
    f(*slots_[plugin].policy, ctx);
  });
}

std::size_t PluginHost::current_plugin() const {
  if (call_ == nullptr) abort_plugin(ErrorClass::RES, now_, "INTERNAL", "plugin action outside a plugin call");
  return call_->plugin;
}

// ------------------------------------------------------------------------------------------------ lifecycle

void PluginHost::create_plugins() {
  // Plugin index: lowest owned layer, L1 < L2 < L3 (8.6.2). Layer composition was checked at S2 (E-CFG).
  for (Slot& s : slots_) {
    try {
      s.obj = s.spec.reg->factory();   // a new object for this run (REQ-ARC-023)
    } catch (...) {
      const core::PluginText what = core::current_exception_text();
      abort_plugin(ErrorClass::RES, now_, "PLUGIN_META", "{}",
                   message_with(what.view(), "{}: the factory threw{}{}", core::plugin_id(s.spec.reg->alg_id).view(),
                                what.size() == 0 ? "" : ": ").view());
    }
    if (s.obj == nullptr)
      abort_plugin(ErrorClass::RES, now_, "PLUGIN_META", "{}: the factory returned no object",
                   core::plugin_id(s.spec.reg->alg_id).view());
    s.meta = copy_meta(s.obj->meta());
    if (s.meta.alg_id != s.spec.reg->alg_id || s.meta.api_required.major != s.spec.reg->api.major ||
        s.meta.api_required.minor != s.spec.reg->api.minor || s.meta.layers == 0) {
      abort_plugin(ErrorClass::RES, now_, "PLUGIN_META", "{}: metadata differs from the registration",
                   core::plugin_id(s.meta.alg_id).view());
    }
    s.entity = lowest_layer(s.meta.layers);
  }
  std::stable_sort(slots_.begin(), slots_.end(),
                   [](const Slot& a, const Slot& b) { return a.entity < b.entity; });
  for (std::size_t i = 0; i < slots_.size(); ++i) {
    Slot& s = slots_[i];
    const plugin::LayerMask m = s.meta.layers;
    for (Layer l : {Layer::L1, Layer::L2, Layer::L3}) {
      if ((m & static_cast<plugin::LayerMask>(l)) == 0) continue;
      int& o = owner_[static_cast<std::size_t>(layer_index(l))];
      if (o >= 0) abort_plugin(ErrorClass::RES, now_, "INTERNAL", "layer taken twice (S2 checks the composition)");
      o = static_cast<int>(i);
    }
    s.policy = s.obj->policy();
    if (s.policy != nullptr) {   // policy interface: l1(), l2(), l3() are not used
      if ((s.meta.events & ~plugin::kAllPolicyEvents) != 0)
        abort_plugin(ErrorClass::RES, now_, "PLUGIN_META", "{}: unknown event in the subscription",
                     core::plugin_id(s.meta.alg_id).view());
      subscribed_ |= s.meta.events;
      routed_ = true;
      s.counters.assign(s.meta.counters.size(), 0.0);
      continue;
    }
    if (s.meta.events != 0)
      abort_plugin(ErrorClass::RES, now_, "PLUGIN_META", "{}: events declared without the policy interface",
                   core::plugin_id(s.meta.alg_id).view());
    s.l1 = (m & static_cast<plugin::LayerMask>(Layer::L1)) ? s.obj->l1() : nullptr;
    s.l2 = (m & static_cast<plugin::LayerMask>(Layer::L2)) ? s.obj->l2() : nullptr;
    s.l3 = (m & static_cast<plugin::LayerMask>(Layer::L3)) ? s.obj->l3() : nullptr;
    // CH08 8.6.1: a layer plug-in must supply the interface for each layer it declares.
    if (((m & static_cast<plugin::LayerMask>(Layer::L1)) && s.l1 == nullptr) ||
        ((m & static_cast<plugin::LayerMask>(Layer::L2)) && s.l2 == nullptr) ||
        ((m & static_cast<plugin::LayerMask>(Layer::L3)) && s.l3 == nullptr)) {
      abort_plugin(ErrorClass::RES, now_, "PLUGIN_META", "{}: declared layer without its interface",
                   core::plugin_id(s.meta.alg_id).view());
    }
    s.counters.assign(s.meta.counters.size(), 0.0);
  }
  if (!cfg_.order.empty()) routed_ = true;
  if (routed_) build_routes();
}

void PluginHost::init_all(Time t0) {
  now_ = t0;
  initialized_ = 0;
  for (std::size_t i = 0; i < slots_.size(); ++i) {
    Slot& s = slots_[i];
    const MetaCopy construction = s.meta;
    const plugin::ParamSet& params = s.spec.params ? *s.spec.params : empty_params_;
    const core::config::AccessRecord& access = s.spec.access ? *s.spec.access : empty_params_;
    access.clear();
    guarded(i, "init", [&] {
      InitCtx ctx(*this, i, s.spec.alg_variant);
      s.obj->init(ctx, params);
    });
    if (access.violated()) {   // CH02 2.7.2: after init returns
      abort_plugin(ErrorClass::PLG, t0, "PARAM_ACCESS", "{}",
                   message_with(access.refused_key(), "{}: init read {}, which is absent, undeclared or has another type",
                                core::plugin_id(s.meta.alg_id).view()).view());
    }
    s.meta = copy_meta(s.obj->meta());   // the host uses only this copy from now on (8.6.5)
    bool wcet_ok = true;
    for (const auto& d : s.meta.decision_kinds) wcet_ok = wcet_ok && d.wcet_us >= 0 && d.wcet_us <= 10000000;
    std::string_view defect;   // the first broken rule of 8.6.5
    if (s.meta.variant != s.spec.alg_variant) defect = "variant is not the selected one";
    else if (s.meta.requires_may_change != s.spec.requires_may_change)
      defect = "requires_may_change is not the result of requires_may_change_of";
    else if (!wcet_ok) defect = "a wcet_us is not from 0 to 10000000";
    else if (!construction_fields_equal(s.meta, construction)) defect = "a field changed that is fixed at construction";
    if (!defect.empty())
      abort_plugin(ErrorClass::PLG, t0, "PLUGIN_META", "{}: metadata after init: {}",
                   core::plugin_id(s.spec.reg->alg_id).view(), defect);
    initialized_ = i + 1;
  }
}

void PluginHost::finalize_all(Time t_end) {
  now_ = t_end;
  for (std::size_t i = 0; i < slots_.size(); ++i) {
    guarded(i, "finalize", [&] {
      FinCtx ctx(*this, i);
      slots_[i].obj->finalize(ctx);
    });
  }
  for (const CounterRow& r : counter_rows()) {   // only when every finalize returned normally
    const std::string_view name = slots_[r.plugin_index].meta.counters[r.counter].name;
    events_.record({.token = "PLUGIN_COUNT", .t_us = t_end, .i1 = r.plugin_index, .f1 = r.value, .tag = name});
    events_.count_record(r.plugin_index, name, r.value);   // timeline/1 COUNT (CH12 12.8.4)
  }
}

std::span<const core::PluginCounterValue> PluginHost::counter_sums() const {
  counter_buf_.clear();
  for (std::size_t p = 0; p < slots_.size(); ++p)
    for (std::size_t c = 0; c < slots_[p].counters.size(); ++c)
      counter_buf_.push_back({static_cast<std::uint16_t>(p), static_cast<std::uint16_t>(c), slots_[p].counters[c]});
  return counter_buf_;
}

std::vector<CounterRow> PluginHost::counter_rows() const {
  std::vector<CounterRow> out;
  for (std::size_t p = 0; p < slots_.size(); ++p)
    for (std::size_t c = 0; c < slots_[p].counters.size(); ++c)
      out.push_back({static_cast<std::uint16_t>(p), static_cast<std::uint16_t>(c), slots_[p].meta.counters[c].name,
                     slots_[p].counters[c]});
  return out;
}

std::string PluginHost::policy_name() const {   // 8.6.2
  std::array<PolicyOwnerName, 3> owners;
  for (std::size_t l = 0; l < owners.size(); ++l) {
    const int o = owner_[l];
    if (o >= 0) {
      const auto& slot = slots_[static_cast<std::size_t>(o)];
      owners[l] = {slot.meta.alg_id, slot.meta.short_name, slot.policy != nullptr};
    }
  }
  return control::compose_policy_name(owners);
}

// ------------------------------------------------------------------------------------------------ hook producers

std::optional<sim::PendingInfo> PluginHost::pending_info(TrackId track) const {
  const rrm::JobRecord* j = rrm_.unstarted_of(rrm::TaskKey{plugin::JobKind::TRACK, track});
  if (j == nullptr) return std::nullopt;
  return sim::PendingInfo{j->release_us, j->deadline_us, j->k, false};
}

void PluginHost::hook_track_confirmed(const TrackView& v, Time now) {
  const std::size_t i = hooks_.take();
  HookSlot& s = hooks_.at(i);
  s.track = v.id;
  s.view = v;
  s.chain = timer_depth_;
  // TrackView.pending (CH07 7.13.1) is CH08 state; the host fills it from the job table when the hook data are made
  // (cause time, 8.6a.2; CH02 2.4.3).
  s.view.pending = pending_info(v.id);
  queue_.enqueue(core::make_item(EventKind::HOOK_TRACK_CONFIRMED, now, v.id, 0, i));
}

void PluginHost::hook_look_complete(const LookOutcome& o, Time now) {
  const rrm::JobRecord* j = rrm_.record(o.job_id);
  if (j == nullptr) abort_plugin(ErrorClass::RES, now, "INTERNAL", "look complete for unknown job {}", o.job_id);
  const std::size_t i = hooks_.take();
  HookSlot& s = hooks_.at(i);
  s.track = o.track_id;
  s.outcome = o;
  s.outcome.view_after.pending = pending_info(o.track_id);
  s.job = rrm::to_view(*j, true);   // the plugin view of the finished look (8.6a.2)
  s.chain = timer_depth_;
  look_complete_job_ = o.job_id;
  queue_.enqueue(core::make_item(EventKind::HOOK_LOOK_COMPLETE, now, o.track_id, 0, i));
}

void PluginHost::hook_track_deleted(TrackId track, EndReason reason, Time now) {
  // Termination order step 5 (CH02 2.3.2): only tracks that were visible to the plugins are recorded and get the hook.
  if (accepted_.erase(track) == 0) {
    // A track whose admission was deferred ended undecided: only policy-interface plug-ins knew it.
    if (!deferred_.empty() && deferred_.erase(track) != 0) {
      ++admission_.ended;
      // The hook item is for the plug-in that had the offer; without its subscription there is no item.
      if (reason != EndReason::SCENARIO_END && owner_[2] >= 0 &&
          subscribes(static_cast<std::size_t>(owner_[2]), plugin::PolicyEvent::TRACK_DELETED)) {
        const std::size_t i = hooks_.take();
        HookSlot& s = hooks_.at(i);
        s.track = track;
        s.reason = reason;
        s.chain = timer_depth_;
        queue_.enqueue(core::make_item(EventKind::HOOK_TRACK_DELETED, now, track, 0, i, 1));
      }
    }
    return;
  }
  deleted_.push_back(plugin::DeletedTrack{track, now, reason});   // TimelineView::deleted_tracks, end order
  if (reason == EndReason::SCENARIO_END) return;   // seen in finalize only (8.15.4); no hook item
  const std::size_t i = hooks_.take();
  HookSlot& s = hooks_.at(i);
  s.track = track;
  s.reason = reason;
  s.chain = timer_depth_;
  queue_.enqueue(core::make_item(EventKind::HOOK_TRACK_DELETED, now, track, 0, i));
}

void PluginHost::hook_job_discarded(const plugin::JobView& job, Time now) {
  const std::size_t i = hooks_.take();
  HookSlot& s = hooks_.at(i);
  s.track = job.track;
  s.job = job;   // a TRACK job: the plugin view equals the host view
  s.chain = timer_depth_;
  queue_.enqueue(core::make_item(EventKind::HOOK_JOB_DISCARDED, now, job.track, 0, i));
}

// ------------------------------------------------------------------------------------------------ Algorithm 8.12

// The events.csv row of a hook item (CH12 12.3.2 HOOK_*, class 4), written before every record of its processing
// (CH03 3.2.1). Hook items are never stale: the row is written also when no plugin hook is called.
void PluginHost::hook_row(EventKind kind, const HookSlot& s) {
  rrm::RrmRecord r{.t_us = now_, .track_id = s.track};
  switch (kind) {
    case EventKind::HOOK_TRACK_CONFIRMED: r.token = "HOOK_TRACK_CONFIRMED"; break;
    case EventKind::HOOK_LOOK_COMPLETE:
      r.token = "HOOK_LOOK_COMPLETE";
      r.job_id = s.outcome.job_id;
      break;
    case EventKind::HOOK_TRACK_DELETED:
      r.token = "HOOK_TRACK_DELETED";
      r.reason = core::records::token(static_cast<core::records::TrackEndReason>(s.reason));   // same codes (CH07)
      break;
    default:
      r.token = "HOOK_JOB_DISCARDED";
      r.job_id = s.job.id;
      break;
  }
  events_.record(r);
}

void PluginHost::deliver(const core::QueueItem& item) {
  now_ = item.key.t_us;
  const auto kind = static_cast<EventKind>(item.kind);
  timer_depth_ = 0;
  switch (kind) {
    case EventKind::HOOK_TRACK_CONFIRMED:
    case EventKind::HOOK_LOOK_COMPLETE:
    case EventKind::HOOK_TRACK_DELETED:
    case EventKind::HOOK_JOB_DISCARDED: {
      const std::size_t i = static_cast<std::size_t>(item.a);
      HookSlot& s = hooks_.at(i);
      hook_row(kind, s);
      if (routed_) {   // payload word b != 0: an item for policy-interface plug-ins only
        // An item made inside the delivery of a zero-delay timer continues that timer's chain: a zero-delay timer set
        // in these hooks is its next link. 0 for every other item.
        timer_depth_ = s.chain;
        if (kind == EventKind::HOOK_TRACK_CONFIRMED) route_confirmed(s);
        else if (kind == EventKind::HOOK_LOOK_COMPLETE) route_look_end(s, item.b != 0);
        else if (kind == EventKind::HOOK_TRACK_DELETED) route_deleted(s, item.b != 0);
        else route_discarded(s);
        hooks_.give_back(i);
        timer_depth_ = 0;
        return;
      }
      if (kind == EventKind::HOOK_TRACK_CONFIRMED) deliver_confirmed(s);
      else if (kind == EventKind::HOOK_LOOK_COMPLETE) deliver_look_complete(s);
      else if (kind == EventKind::HOOK_TRACK_DELETED) deliver_deleted(s);
      else deliver_discarded(s);
      hooks_.give_back(i);   // the slot is returned after delivery (CH02 2.3.2a)
      return;
    }
    case EventKind::FRAME_BOUNDARY:   // its row is the search manager's
      if (routed_) route_frame(item.a);
      else deliver_frame(item.a);
      return;
    case EventKind::ADMISSION_TIMEOUT: deliver_admission_timeout(item); return;
    case EventKind::PLUGIN_TIMER: {
      const auto plugin = static_cast<std::size_t>(core::target_of(item.key));
      // i2: the uint64 timer tag with the same 64 bits as an int64, negative from 2^63 (CH08 8.6a.1, CH12 12.3.2).
      events_.record({.token = "PLUGIN_TIMER", .t_us = now_, .i1 = static_cast<std::int64_t>(plugin),
                      .i2 = static_cast<std::int64_t>(item.a)});
      timer_depth_ = item.c;   // 0 for a timer with a delay; the chain position of a zero-delay timer
      deliver_timer(plugin, static_cast<Layer>(item.b), item.a);
      timer_depth_ = 0;
      return;
    }
    default: abort_plugin(ErrorClass::RES, now_, "INTERNAL", "deliver: queue item kind {}", item.kind);
  }
}

void PluginHost::deliver_confirmed(HookSlot& s) {
  const TrackId trk = s.track;
  const TrackView v = s.view;   // TrackView copy of the cause event
  const int o3 = owner_[2];
  if (o3 >= 0) {
    in_confirm_of_ = trk;   // visible to L3 only; reject(trk) allowed only here
    const auto p = static_cast<std::size_t>(o3);
    try {
      guarded(p, "on_track_confirmed", [&] {
        L3Ctx ctx(*this, p, Layer::L3);
        slots_[p].l3->on_track_confirmed(ctx, v);
      });
    } catch (...) {
      in_confirm_of_ = 0;
      throw;
    }
    in_confirm_of_ = 0;
  }
  if (rejected_.erase(trk) != 0) {   // once, after the L3 call: CH07 7.10.3 effects 1-4, 6; no hooks; L1 not called
    tracks_.terminate_by_policy(trk, core::PolicyAction::REJECT, now_);
    return;
  }
  if (tracks_.view(trk) == nullptr) return;   // Guard against admitting a track that ended in the L3 hook.
  accepted_.insert(trk);
  const int o1 = owner_[0];
  if (o1 >= 0) {
    const auto p = static_cast<std::size_t>(o1);
    guarded(p, "on_track_confirmed", [&] {
      L1Ctx ctx(*this, p, Layer::L1);
      slots_[p].l1->on_track_confirmed(ctx, v);
    });
  }
}

void PluginHost::deliver_look_complete(HookSlot& s) {
  const LookOutcome o = s.outcome;
  const plugin::JobView job = s.job;
  if (owner_[0] >= 0) {
    const auto p = static_cast<std::size_t>(owner_[0]);
    guarded(p, "on_look_complete", [&] {
      L1Ctx ctx(*this, p, Layer::L1);
      slots_[p].l1->on_look_complete(ctx, o, job);
    });
  }
  if (owner_[2] >= 0) {
    const auto p = static_cast<std::size_t>(owner_[2]);
    guarded(p, "on_look_complete", [&] {
      L3Ctx ctx(*this, p, Layer::L3);
      slots_[p].l3->on_look_complete(ctx, o, job);
    });
  }
}

void PluginHost::deliver_deleted(HookSlot& s) {
  const TrackId trk = s.track;
  const EndReason why = s.reason;
  if (owner_[0] >= 0) {
    const auto p = static_cast<std::size_t>(owner_[0]);
    guarded(p, "on_track_deleted", [&] {
      L1Ctx ctx(*this, p, Layer::L1);
      slots_[p].l1->on_track_deleted(ctx, trk, why);
    });
  }
  if (owner_[1] >= 0) {
    const auto p = static_cast<std::size_t>(owner_[1]);
    guarded(p, "on_track_deleted", [&] {
      L2Ctx ctx(*this, p, Layer::L2);
      slots_[p].l2->on_track_deleted(ctx, trk, why);
    });
  }
  if (owner_[2] >= 0) {
    const auto p = static_cast<std::size_t>(owner_[2]);
    guarded(p, "on_track_deleted", [&] {
      L3Ctx ctx(*this, p, Layer::L3);
      slots_[p].l3->on_track_deleted(ctx, trk, why);
    });
  }
}

void PluginHost::deliver_discarded(HookSlot& s) {
  const TrackId trk = s.track;
  const plugin::JobView job = s.job;
  if (!visible(trk) || owner_[0] < 0) return;   // not a stale item: the hook is just not called (CH03 3.2.2)
  const auto p = static_cast<std::size_t>(owner_[0]);
  guarded(p, "on_job_discarded", [&] {
    L1Ctx ctx(*this, p, Layer::L1);
    slots_[p].l1->on_job_discarded(ctx, job);
  });
}

void PluginHost::deliver_frame(std::uint64_t m) {   // L2 -> L3 (the search-manager part ran before)
  if (owner_[1] >= 0) {
    const auto p = static_cast<std::size_t>(owner_[1]);
    guarded(p, "on_frame", [&] {
      L2Ctx ctx(*this, p, Layer::L2);
      slots_[p].l2->on_frame(ctx, m);
    });
  }
  if (owner_[2] >= 0) {
    const auto p = static_cast<std::size_t>(owner_[2]);
    guarded(p, "on_frame", [&] {
      L3Ctx ctx(*this, p, Layer::L3);
      slots_[p].l3->on_frame(ctx, m);
    });
  }
}

void PluginHost::deliver_timer(std::size_t plugin, Layer layer, std::uint64_t tag) {
  if (plugin >= slots_.size()) abort_plugin(ErrorClass::RES, now_, "INTERNAL", "timer of plugin {}", plugin);
  Slot& s = slots_[plugin];
  if (s.policy != nullptr) {
    if (!subscribes(plugin, plugin::PolicyEvent::TIMER)) return;   // not reachable: set_timer refuses
    policy_call(plugin, "on_timer", [&](plugin::IPolicy& pol, plugin::PolicyContext& ctx) { pol.on_timer(ctx, tag); });
    return;
  }
  guarded(plugin, "on_timer", [&] {
    if (layer == Layer::L1) {
      L1Ctx ctx(*this, plugin, Layer::L1);
      s.l1->on_timer(ctx, tag);
    } else if (layer == Layer::L2) {
      L2Ctx ctx(*this, plugin, Layer::L2);
      s.l2->on_timer(ctx, tag);
    } else {
      L3Ctx ctx(*this, plugin, Layer::L3);
      s.l3->on_timer(ctx, tag);
    }
  });
}

// ------------------------------------------------------------------------------------------------ L2 calls (8.4)

plugin::L2Mode PluginHost::l2_mode() const {
  return owner_[1] >= 0 ? slots_[static_cast<std::size_t>(owner_[1])].meta.l2_mode : plugin::L2Mode::KEY;
}

plugin::DispatchKey PluginHost::key(const plugin::JobView& job, Time now) {
  now_ = now;
  const auto p = static_cast<std::size_t>(owner_[1]);
  plugin::DispatchKey k{};
  guarded(p, "key", [&] {
    const L2KeyCtx ctx(*this, p, Layer::L2);
    k = slots_[p].policy != nullptr ? slots_[p].policy->key(ctx, job, now) : slots_[p].l2->key(ctx, job, now);
  });
  return k;
}

std::optional<JobId> PluginHost::select_next(std::span<const plugin::JobView> eligible, Time now) {
  now_ = now;
  const auto p = static_cast<std::size_t>(owner_[1]);
  std::optional<JobId> r;
  guarded(p, "select_next", [&] {
    L2SelCtx ctx(*this, p, Layer::L2);
    r = slots_[p].policy != nullptr ? slots_[p].policy->select_next(ctx, eligible, now)
                                    : slots_[p].l2->select_next(ctx, eligible, now);
  });
  return r;
}

void PluginHost::on_beam_idle(Time now) {
  now_ = now;
  timer_depth_ = 0;
  if (routed_) {
    route_idle(now);
    return;
  }
  if (owner_[1] < 0) return;
  const auto p = static_cast<std::size_t>(owner_[1]);
  guarded(p, "on_beam_idle", [&] {
    L2Ctx ctx(*this, p, Layer::L2);
    slots_[p].l2->on_beam_idle(ctx, now);
  });
}

// ------------------------------------------------------------------------------------------------ policy interface
// Routed delivery. A run uses it when a plug-in has the policy interface (IPlugin::policy) or policy.order is set;
// every other run takes the deliver_* functions above. A recipient is a plug-in with the policy interface (called once
// per event, if it subscribes) or one layer interface of a plug-in. Without policy.order the recipients of an event
// stand in the layer order the layer interfaces always had for that event.

void PluginHost::build_routes() {
  using plugin::PolicyEvent;
  constexpr Layer kOrder[kEvCount][3] = {
      {Layer::L3, Layer::L1, Layer::L2},   // confirmation
      {Layer::L1, Layer::L3, Layer::L2},   // look end
      {Layer::L1, Layer::L2, Layer::L3},   // deletion
      {Layer::L1, Layer::L2, Layer::L3},   // discarded job
      {Layer::L2, Layer::L3, Layer::L1},   // frame
      {Layer::L2, Layer::L1, Layer::L3}};  // beam idle
  constexpr auto m = [](Layer l) { return static_cast<plugin::LayerMask>(l); };
  // The layer interfaces that have a hook for the event (CH08 8.6a.2).
  constexpr plugin::LayerMask kLayerHook[kEvCount] = {
      static_cast<plugin::LayerMask>(m(Layer::L1) | m(Layer::L3)),
      static_cast<plugin::LayerMask>(m(Layer::L1) | m(Layer::L3)),
      static_cast<plugin::LayerMask>(m(Layer::L1) | m(Layer::L2) | m(Layer::L3)),
      m(Layer::L1),
      static_cast<plugin::LayerMask>(m(Layer::L2) | m(Layer::L3)),
      m(Layer::L2)};
  constexpr PolicyEvent kEvent[kEvCount] = {PolicyEvent::TRACK_CONFIRMED, PolicyEvent::LOOK_END,
                                            PolicyEvent::TRACK_DELETED,   PolicyEvent::JOB_DISCARDED,
                                            PolicyEvent::FRAME,           PolicyEvent::BEAM_IDLE};
  std::vector<std::size_t> seq;   // policy.order as plug-in indices
  if (!cfg_.order.empty()) {
    std::vector<bool> seen(slots_.size(), false);
    for (const std::string& id : cfg_.order) {
      std::size_t p = slots_.size();
      for (std::size_t i = 0; i < slots_.size(); ++i)
        if (slots_[i].meta.alg_id == id) p = i;
      if (p == slots_.size() || seen[p])   // stage S2 checks the key (E-CFG); the host does not run with another list
        abort_plugin(ErrorClass::RES, now_, "PLUGIN_META", "policy.order: {} is not one plug-in of the policy",
                     core::plugin_id(id).view());
      seen[p] = true;
      seq.push_back(p);
    }
    if (seq.size() != slots_.size())
      abort_plugin(ErrorClass::RES, now_, "PLUGIN_META", "policy.order does not name every plug-in of the policy");
  }
  for (std::size_t ev = 0; ev < kEvCount; ++ev) {
    std::vector<Recipient>& out = route_[ev];
    out.clear();
    const auto add = [&](std::size_t p, Layer l) {
      if (!owns(p, l)) return;
      if (slots_[p].policy != nullptr) {
        if (!subscribes(p, kEvent[ev])) return;
        for (const Recipient& r : out)
          if (r.slot == p) return;   // once, at the first of its roles
        out.push_back(Recipient{static_cast<std::uint16_t>(p), 0});
      } else if ((kLayerHook[ev] & m(l)) != 0) {
        out.push_back(Recipient{static_cast<std::uint16_t>(p), static_cast<std::uint8_t>(l)});
      }
    };
    if (seq.empty()) {
      for (const Layer l : kOrder[ev]) {
        const int o = owner_[static_cast<std::size_t>(layer_index(l))];
        if (o >= 0) add(static_cast<std::size_t>(o), l);
      }
    } else {
      for (const std::size_t p : seq)
        for (const Layer l : kOrder[ev]) add(p, l);
    }
  }
  // The admission decision comes before every other confirmation hook: the L3 owner is first whatever policy.order
  // says, because the confirmation hook of the L1 owner means "this track was admitted".
  if (owner_[2] >= 0) {
    const auto o3 = static_cast<std::uint16_t>(owner_[2]);
    std::stable_partition(route_[kEvConfirmed].begin(), route_[kEvConfirmed].end(), [&](const Recipient& r) {
      return r.slot == o3 && (r.layer == 0 || r.layer == static_cast<std::uint8_t>(Layer::L3));
    });
  }
}

void PluginHost::route_confirmed(HookSlot& s) {
  const TrackId trk = s.track;
  const TrackView v = s.view;   // TrackView copy of the cause event
  const int o3 = owner_[2];
  bool decided = false;
  // The admission decision, taken when the hook of the L3 owner returned (at once without such a hook): false when
  // the track is not admitted now (rejected, deferred or ended).
  const auto resolve = [&]() -> bool {
    decided = true;
    if (rejected_.erase(trk) != 0) {
      tracks_.terminate_by_policy(trk, core::PolicyAction::REJECT, now_);
      return false;
    }
    if (deferred(trk)) return false;
    if (tracks_.view(trk) == nullptr) return false;
    accepted_.insert(trk);
    return true;
  };
  for (const Recipient r : route_[kEvConfirmed]) {
    const std::size_t p = r.slot;
    const bool admission = !decided && o3 >= 0 && p == static_cast<std::size_t>(o3) &&
                           (r.layer == 0 || r.layer == static_cast<std::uint8_t>(Layer::L3));
    if (admission) {
      in_confirm_of_ = trk;   // visible to the L3 owner only; the admission actions on trk are allowed here
      try {
        if (r.layer == 0) {
          policy_call(p, "on_track_confirmed",
                      [&](plugin::IPolicy& pol, plugin::PolicyContext& ctx) { pol.on_track_confirmed(ctx, v); });
        } else {
          guarded(p, "on_track_confirmed", [&] {
            L3Ctx ctx(*this, p, Layer::L3);
            slots_[p].l3->on_track_confirmed(ctx, v);
          });
        }
      } catch (...) {
        in_confirm_of_ = 0;
        throw;
      }
      in_confirm_of_ = 0;
      if (!resolve()) return;
      continue;
    }
    if (!decided && !resolve()) return;
    if (r.layer == 0) {
      policy_call(p, "on_track_confirmed",
                  [&](plugin::IPolicy& pol, plugin::PolicyContext& ctx) { pol.on_track_confirmed(ctx, v); });
    } else if (r.layer == static_cast<std::uint8_t>(Layer::L1)) {
      guarded(p, "on_track_confirmed", [&] {
        L1Ctx ctx(*this, p, Layer::L1);
        slots_[p].l1->on_track_confirmed(ctx, v);
      });
    }
  }
  if (!decided) (void)resolve();
}

void PluginHost::route_look_end(HookSlot& s, bool policy_only) {
  const TrackId trk = s.track;
  const LookOutcome o = s.outcome;
  const plugin::JobView job = s.job;
  // A track that the tracker did not delete at this LOOK_END and that is live when the delivery begins: when a
  // recipient ends it (drop), the recipients after it do not get this look end; they get the deletion that follows.
  const bool live = !policy_only && !o.deleted && visible(trk);
  for (const Recipient r : route_[kEvLookEnd]) {
    const std::size_t p = r.slot;
    if (live && !visible(trk)) break;
    if (r.layer == 0) {
      policy_call(p, "on_look_end", [&](plugin::IPolicy& pol, plugin::PolicyContext& ctx) {
        pol.on_look_end(ctx, job, policy_only ? nullptr : &o);
      });
    } else if (policy_only) {
      continue;   // the layer interfaces have a hook for a TRACK look with an outcome only
    } else if (r.layer == static_cast<std::uint8_t>(Layer::L1)) {
      guarded(p, "on_look_complete", [&] {
        L1Ctx ctx(*this, p, Layer::L1);
        slots_[p].l1->on_look_complete(ctx, o, job);
      });
    } else {
      guarded(p, "on_look_complete", [&] {
        L3Ctx ctx(*this, p, Layer::L3);
        slots_[p].l3->on_look_complete(ctx, o, job);
      });
    }
  }
}

void PluginHost::route_deleted(HookSlot& s, bool policy_only) {
  const TrackId trk = s.track;
  const EndReason why = s.reason;
  const int o3 = owner_[2];
  for (const Recipient r : route_[kEvDeleted]) {
    const std::size_t p = r.slot;
    // A track that ended while its admission was deferred: only the plug-in that had the offer (the L3 owner, through
    // the policy interface) ever saw it.
    if (policy_only && !(r.layer == 0 && o3 >= 0 && p == static_cast<std::size_t>(o3))) continue;
    if (r.layer == 0) {
      policy_call(p, "on_track_deleted",
                  [&](plugin::IPolicy& pol, plugin::PolicyContext& ctx) { pol.on_track_deleted(ctx, trk, why); });
    } else if (r.layer == static_cast<std::uint8_t>(Layer::L1)) {
      guarded(p, "on_track_deleted", [&] {
        L1Ctx ctx(*this, p, Layer::L1);
        slots_[p].l1->on_track_deleted(ctx, trk, why);
      });
    } else if (r.layer == static_cast<std::uint8_t>(Layer::L2)) {
      guarded(p, "on_track_deleted", [&] {
        L2Ctx ctx(*this, p, Layer::L2);
        slots_[p].l2->on_track_deleted(ctx, trk, why);
      });
    } else {
      guarded(p, "on_track_deleted", [&] {
        L3Ctx ctx(*this, p, Layer::L3);
        slots_[p].l3->on_track_deleted(ctx, trk, why);
      });
    }
  }
}

void PluginHost::route_discarded(HookSlot& s) {
  const TrackId trk = s.track;
  const plugin::JobView job = s.job;
  for (const Recipient r : route_[kEvDiscarded]) {
    const std::size_t p = r.slot;
    // As for the layer interface, the hook is not called for a track that ended: before the delivery, or by a
    // recipient earlier in it (drop).
    if (!visible(trk)) return;
    if (r.layer == 0) {
      policy_call(p, "on_job_discarded",
                  [&](plugin::IPolicy& pol, plugin::PolicyContext& ctx) { pol.on_job_discarded(ctx, job); });
    } else {
      guarded(p, "on_job_discarded", [&] {
        L1Ctx ctx(*this, p, Layer::L1);
        slots_[p].l1->on_job_discarded(ctx, job);
      });
    }
  }
}

void PluginHost::route_frame(std::uint64_t frame) {
  for (const Recipient r : route_[kEvFrame]) {
    const std::size_t p = r.slot;
    if (r.layer == 0) {
      policy_call(p, "on_frame", [&](plugin::IPolicy& pol, plugin::PolicyContext& ctx) { pol.on_frame(ctx, frame); });
    } else if (r.layer == static_cast<std::uint8_t>(Layer::L2)) {
      guarded(p, "on_frame", [&] {
        L2Ctx ctx(*this, p, Layer::L2);
        slots_[p].l2->on_frame(ctx, frame);
      });
    } else {
      guarded(p, "on_frame", [&] {
        L3Ctx ctx(*this, p, Layer::L3);
        slots_[p].l3->on_frame(ctx, frame);
      });
    }
  }
}

void PluginHost::route_idle(Time now) {
  for (const Recipient r : route_[kEvIdle]) {
    const std::size_t p = r.slot;
    if (r.layer == 0) {
      policy_call(p, "on_beam_idle",
                  [&](plugin::IPolicy& pol, plugin::PolicyContext& ctx) { pol.on_beam_idle(ctx, now); });
    } else {
      guarded(p, "on_beam_idle", [&] {
        L2Ctx ctx(*this, p, Layer::L2);
        slots_[p].l2->on_beam_idle(ctx, now);
      });
    }
  }
}

bool PluginHost::wants_idle() const { return routed_ ? !route_[kEvIdle].empty() : owner_[1] >= 0; }

// LOOK_END of every job kind for policy-interface plug-ins. A TRACK look with an outcome already has its
// HOOK_LOOK_COMPLETE item (hook_look_complete), which the routed delivery also gives to them; every other finished
// look gets an item of the same kind, class and rank here, marked in payload word b, with the JobId in word c.
void PluginHost::hook_look_end(JobId job, Time now) {
  if ((subscribed_ & static_cast<plugin::EventMask>(plugin::PolicyEvent::LOOK_END)) == 0) return;
  if (look_complete_job_ == job) return;
  const rrm::JobRecord* j = rrm_.record(job);
  if (j == nullptr) abort_plugin(ErrorClass::RES, now, "INTERNAL", "look end for unknown job {}", job);
  const std::size_t i = hooks_.take();
  HookSlot& s = hooks_.at(i);
  s.track = j->track;             // for the events.csv row; plug-ins get the job view, where host tracks are masked
  s.outcome = LookOutcome{};
  s.outcome.job_id = job;
  s.job = rrm::to_view(*j, true);
  s.chain = timer_depth_;
  const std::uint64_t target = j->kind == plugin::JobKind::SEARCH ? job : j->track;   // as LOOK_END (CH03 3.2.2)
  queue_.enqueue(core::make_item(EventKind::HOOK_LOOK_COMPLETE, now, target, 0, i, 1, job));
}

// ---- admission after a deferral ----

// The confirmation of a track that was admitted after a deferral, at the admission: every recipient of the
// confirmation route in route order, except the plug-in that had the offer (the L3 owner took the decision, or left
// it to the time limit; it gets no second hook, also when it owns L1).
void PluginHost::confirm_admitted(const TrackView& view) {
  const int o3 = owner_[2];
  for (const Recipient r : route_[kEvConfirmed]) {
    const std::size_t p = r.slot;
    if (o3 >= 0 && p == static_cast<std::size_t>(o3) &&
        (r.layer == 0 || r.layer == static_cast<std::uint8_t>(Layer::L3)))
      continue;
    if (r.layer == 0) {
      policy_call(p, "on_track_confirmed",
                  [&](plugin::IPolicy& pol, plugin::PolicyContext& ctx) { pol.on_track_confirmed(ctx, view); });
    } else if (r.layer == static_cast<std::uint8_t>(Layer::L1)) {
      guarded(p, "on_track_confirmed", [&] {
        L1Ctx ctx(*this, p, Layer::L1);
        slots_[p].l1->on_track_confirmed(ctx, view);
      });
    }
  }
}

void PluginHost::drain_admitted() {
  if (draining_) return;
  draining_ = true;
  const TrackId outer_confirm = in_confirm_of_;   // a confirmation delivery may be running around the admitting call
  in_confirm_of_ = 0;
  try {
    for (std::size_t i = 0; i < admitted_pending_.size(); ++i) {   // admit order
      const TrackId trk = admitted_pending_[i];
      if (!visible(trk)) continue;                 // ended or dropped since the admission
      TrackView v = *tracks_.view(trk);            // the stored view, with pending as of the admission
      v.pending = pending_info(trk);
      confirm_admitted(v);
    }
  } catch (...) {
    admitted_pending_.clear();
    draining_ = false;
    in_confirm_of_ = outer_confirm;
    throw;
  }
  admitted_pending_.clear();
  draining_ = false;
  in_confirm_of_ = outer_confirm;
}

bool PluginHost::stale(const core::QueueItem& item) const {
  if (static_cast<EventKind>(item.kind) != EventKind::ADMISSION_TIMEOUT) return false;
  const auto it = deferred_.find(static_cast<TrackId>(core::target_of(item.key)));
  return it == deferred_.end() || it->second.generation != item.version;
}

// policy.admission_defer_max_us after a deferral without a decision: the host admits the track at this microsecond
// and writes a W-PLG warning (i1 = index of the L3 owner, reason = ERR_NOT_ADMITTED, i2 = its code, tag =
// "admission_timeout:<TrackId>"). The other recipients of the confirmation then get their hook, as after an admit.
void PluginHost::deliver_admission_timeout(const core::QueueItem& item) {
  if (stale(item)) return;   // the run assembler drops stale items before delivery
  const auto trk = static_cast<TrackId>(core::target_of(item.key));
  deferred_.erase(trk);
  if (tracks_.view(trk) == nullptr) return;
  accepted_.insert(trk);
  ++admission_.auto_admitted;
  events_.admission(trk, now_, core::PolicyAction::ADMIT,
                    rrm::AdmissionDetails{.owner = static_cast<std::uint16_t>(owner_[2]), .automatic = true});
  tag_buf_ = "admission_timeout:" + std::to_string(trk);
  events_.record({.token = "W-PLG", .t_us = now_, .i1 = static_cast<std::int64_t>(owner_[2]),
                  .i2 = static_cast<std::int64_t>(plugin::ApiStatus::ERR_NOT_ADMITTED), .reason = "ERR_NOT_ADMITTED",
                  .tag = tag_buf_});
  admitted_pending_.push_back(trk);
  drain_admitted();
}

}  // namespace sim::control::plugin_host
