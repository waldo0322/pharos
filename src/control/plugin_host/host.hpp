// SPDX-License-Identifier: MIT
// src/control/plugin_host/host.hpp (sim_control, internal). The plugin host of CH02 2.7 and CH08 8.6 - 8.6b: layer
// table and plugin index (8.6.2), plugin lifecycle (CH02 Algorithm 2.6, run part), contexts (8.6.4), action checks
// and effects (8.6a.1), hook delivery and atomicity (Algorithm 8.12), error modes (8.6b), counters and decision
// reports, the TimelineView of 8.15.4 and the hook data slots. It implements control::IPluginHost (CH02 2.4.3).
// Files: host.cpp (lifecycle, layer table, deliver, call wrapper), contexts.cpp (read services), actions.cpp
// (8.6a.1), errors.cpp (STRICT / LENIENT, MXCSR checks), accounting.cpp (count, report_decision), timeline_view.cpp
// (TimelineView).
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "control/control_api.hpp"
#include "control/plugin_host/hook_slots.hpp"
#include "control/rrm/rrm_ports.hpp"
#include "control/rrm/timeline.hpp"
#include "core/config/plugin_views.hpp"
#include "core/engine_read_view.hpp"
#include "core/event_queue.hpp"
#include "core/oracle_access.hpp"
#include "core/services.hpp"

namespace sim::control::rrm {
class TrackSourceAdapter;
class RrmEventsAdapter;
}  // namespace sim::control::rrm

namespace sim::control::plugin_host {

enum class ErrorMode : std::uint8_t { STRICT = 0, LENIENT = 1 };   // plugins.error_mode

struct PluginSpec {                                // one entry of policy.plugins after stage S2
  const plugin::detail::Registration* reg = nullptr;
  // alg.<s>.* of the run, kept by the run assembler (core::config::ConfigParamSet, Algorithm 2.6 params_id), and its
  // contract-violation record, which the host reads after init (CH02 2.7.2); give both or neither. Both null: a set
  // with no keys.
  const plugin::ParamSet* params = nullptr;
  const core::config::AccessRecord* access = nullptr;
  std::string alg_variant;                         // [models] variant of this ALG (InitContext::alg_variant)
  plugin::MayChangeMask requires_may_change = 0;   // m_id of S2 (Algorithm 2.6)
};

struct HostConfig {
  ErrorMode error_mode = ErrorMode::STRICT;
  plugin::MayChangeMask may_change = 0;            // radar_control.policy_may_change
  bool oracle_enabled = false;
  // policy.order: the ALG IDs of the run's plug-ins in the order in which an event is delivered to them. Empty (the
  // key is not set): the order of the layer interfaces, per event (confirmation L3 -> L1, look end L1 -> L3,
  // deletion L1 -> L2 -> L3, frame L2 -> L3).
  std::vector<std::string> order;
  Time admission_defer_max_us = 1000000;           // policy.admission_defer_max_us
};

inline constexpr Time kAdmissionDeferMaxDefaultUs = 1000000;
inline constexpr std::uint64_t kZeroTimerChainMax = 64;   // zero-delay timers that may follow one another in one us

struct AdmissionStats {                            // deferred admissions of the run (PolicyContext::defer_admission)
  std::uint64_t deferred = 0, admitted = 0, auto_admitted = 0, rejected = 0, ended = 0;
};

// Deep copy of PluginMeta taken right after init (CH08 8.6.5): string_view and span contents are copied.
struct MetaCopy {
  std::string alg_id, variant, short_name, admission_release_rule;
  plugin::LayerMask layers = 0;
  plugin::ApiVersion api_required{0, 0};
  plugin::L2Mode l2_mode = plugin::L2Mode::KEY;
  plugin::MayChangeMask requires_may_change = 0;
  struct Decision { std::string name; Time wcet_us; };
  std::vector<Decision> decision_kinds;
  struct Counter { std::string name; bool integer; };
  std::vector<Counter> counters;
  struct Param { std::string key, type, unit, default_value, range; plugin::ParamScope scope; };
  std::vector<Param> params;
  std::vector<std::string> citations;
  bool uses_rng = false, reads_class_meta = false;
  plugin::EventMask events = 0;
};
[[nodiscard]] MetaCopy copy_meta(const plugin::PluginMeta& m);
[[nodiscard]] bool construction_fields_equal(const MetaCopy& a, const MetaCopy& b);   // all but the (init) fields

struct CounterRow {                                // PLUGIN_COUNT row / timeline COUNT record (CH12 12.8.4)
  std::uint16_t plugin_index;
  std::uint16_t counter;
  std::string name;
  double value;
};

class PluginHost;

// TimelineView of CH08 8.15.4 for plugins (INIT / CONFIRM job tracks masked).
class HostTimelineView final : public plugin::TimelineView {
 public:
  explicit HostTimelineView(const PluginHost& host) : host_(host) {}
  Time now() const override;
  plugin::BeamState beam_state() const override;
  Time busy_until_us() const override;
  std::optional<plugin::JobView> running() const override;
  std::span<const plugin::JobView> unstarted_jobs() const override;
  Time last_deadline_us(TrackId) const override;
  std::span<const plugin::DeletedTrack> deleted_tracks() const override;
  plugin::OccupancyUs occupancy() const override;
  std::span<const plugin::StopRecord> stops() const override;
  double nominal_utilization() const override;
  Time next_block_start_us() const override;
  Time pending_overhead_us() const override;

 private:
  friend class PluginHost;
  const PluginHost& host_;
  // Inside a plugin call every unstarted_jobs() or deleted_tracks() call returns a new buffer; buffers live until the
  // outermost plugin call returns, so a span from an earlier call of the same hook stays valid (8.6.4: references and
  // spans are valid during the hook). Outside a plugin call (the read view of a GUI run) one buffer per function is
  // reused.
  mutable std::deque<std::vector<plugin::JobView>> unstarted_;
  mutable std::deque<std::vector<plugin::DeletedTrack>> deleted_;
};

class PluginHost final : public control::IPluginHost {
 public:
  // Product form (CH02 2.4.6 member 10). Creates the plugin objects in plugin-index order (Algorithm 2.6); E-RES
  // PLUGIN_META when an object's metadata differ from its registration.
  PluginHost(const HostConfig& cfg, std::vector<PluginSpec> plugins, rrm::ResourceManager& rrm,
             control::ITrackManager& tracks, control::ITracker& tracker, const plugin::RadarView& radar,
             core::IPluginRngFactory& rng_factory, const core::IOracleAccess* oracle, core::IEventSink& queue,
             core::IEvalTap& tap, core::IRecordSink& bus);
  // Over the internal seams (unit tests record through them).
  PluginHost(const HostConfig& cfg, std::vector<PluginSpec> plugins, rrm::ResourceManager& rrm,
             rrm::ITrackSource& tracks, const plugin::RadarView& radar, core::IPluginRngFactory& rng_factory,
             const core::IOracleAccess* oracle, core::IEventSink& queue, rrm::IRrmEvents& events);
  ~PluginHost() override;
  PluginHost(const PluginHost&) = delete;
  PluginHost& operator=(const PluginHost&) = delete;

  // ---- control::IPluginHost ----
  void init_all(Time t0) override;                  // CH03 3.3.2 step 6; meta copy and its checks (E-PLG at t = 0)
  void deliver(const core::QueueItem& item) override;   // class-4 items, FRAME_BOUNDARY, PLUGIN_TIMER (Alg. 8.12)
  void finalize_all(Time t_end) override;           // status OK only; PLUGIN_COUNT rows after every finalize returned
  bool stale(const core::QueueItem& item) const override;   // ADMISSION_TIMEOUT of a decided or ended track
  [[nodiscard]] const plugin::TimelineView& timeline() const override { return timeline_; }
  [[nodiscard]] std::span<const core::PluginCounterValue> counter_sums() const override;
  // ---- control::IHookSink ----
  void hook_look_complete(const LookOutcome& o, Time now) override;
  void hook_track_deleted(TrackId track, EndReason reason, Time now) override;
  void hook_track_confirmed(const TrackView& v, Time now) override;
  void hook_job_discarded(const plugin::JobView& job, Time now) override;
  void hook_look_end(JobId job, Time now) override;
  // ---- control::IDispatchHook ----
  bool has_l2() const override { return owner_[1] >= 0; }
  plugin::L2Mode l2_mode() const override;
  plugin::DispatchKey key(const plugin::JobView& job, Time now) override;
  std::optional<JobId> select_next(std::span<const plugin::JobView> eligible, Time now) override;
  void on_beam_idle(Time now) override;
  bool wants_idle() const override;

  // ---- results and introspection ----
  [[nodiscard]] std::string policy_name() const;            // CH08 8.6.2
  [[nodiscard]] std::size_t plugin_count() const noexcept { return slots_.size(); }
  // The plug-ins 0 .. n-1 whose init returned and whose metadata copy passed the checks of CH08 8.6.5 (the
  // plugins[] entries of CH12 12.7.5); init_all stops at the first plug-in that fails.
  [[nodiscard]] std::size_t initialized_count() const noexcept { return initialized_; }
  [[nodiscard]] const MetaCopy& meta_of(std::size_t index) const { return slots_.at(index).meta; }
  // The plug-in called rng() in this run, whatever its metadata declare.
  [[nodiscard]] bool called_rng(std::size_t index) const { return slots_.at(index).rng_called; }
  [[nodiscard]] std::vector<CounterRow> counter_rows() const;
  [[nodiscard]] bool visible(TrackId track) const;          // confirmed, accepted by L3, live (8.6.4)
  [[nodiscard]] Time now() const noexcept { return now_; }
  [[nodiscard]] bool in_plugin_call() const noexcept { return call_ != nullptr; }
  // Policy interface: true when the plug-in at `index` is called through IPolicy; the ALG IDs in delivery order when
  // policy.order is set (else empty); the counts of deferred admissions.
  [[nodiscard]] bool uses_policy_interface(std::size_t index) const { return slots_.at(index).policy != nullptr; }
  [[nodiscard]] const std::vector<std::string>& explicit_order() const noexcept { return cfg_.order; }
  [[nodiscard]] const AdmissionStats& admission_stats() const noexcept { return admission_; }

  // ---- context services (contexts.cpp, actions.cpp, accounting.cpp); not for other callers ----
  struct CallState {                                         // one plugin call (hook or L2 function)
    std::size_t plugin = 0;
    std::string_view hook;
    bool failed = false;                                     // an action returned != OK (STRICT stops after return)
    std::string_view failed_action{}, failed_status{};       // the first such action and its status token
    bool fatal = false;                                      // the zero-delay timer limit was passed in this call: the
                                                             // run stops when the call returns, in both error modes
  };
  [[nodiscard]] bool visible_to(plugin::Layer layer, TrackId track) const;
  [[nodiscard]] const TrackView* read_track(plugin::Layer layer, TrackId track) const;
  [[nodiscard]] std::span<const TrackId> read_visible(plugin::Layer layer) const;
  [[nodiscard]] std::optional<plugin::JobView> read_pending(plugin::Layer layer, TrackId track) const;
  [[nodiscard]] std::optional<plugin::JobView> read_job(JobId id) const;
  [[nodiscard]] PredictResult read_predict(plugin::Layer layer, TrackId track, Time t) const;
  [[nodiscard]] PosCovResult read_pos_cov(plugin::Layer layer, TrackId track, Time t) const;
  [[nodiscard]] Vec<3> read_accel(plugin::Layer layer, TrackId track, Time t) const;
  [[nodiscard]] SnrPlan read_snr(plugin::Layer layer, TrackId track, std::int8_t wf, std::int8_t k, Time t) const;
  [[nodiscard]] double read_plan_pd(plugin::Layer layer, TrackId track, std::int8_t wf, std::int8_t k, Time t,
                                    std::uint8_t basis) const;
  [[nodiscard]] rng::Stream make_rng(std::size_t plugin, std::uint64_t index) const;
  [[nodiscard]] plugin::OracleResult read_oracle(plugin::Layer layer, TrackId track, Time t) const;
  // Previews of act_request_look and act_update_pending (actions.cpp): the same checks and the same cost, no effect
  // and no W-PLG or PLUGIN_ERROR row.
  [[nodiscard]] plugin::LookPreview read_preview(const plugin::LookRequest& req) const;
  [[nodiscard]] plugin::LookPreview read_preview_update(JobId job, const plugin::PendingUpdate& upd) const;
  [[nodiscard]] const plugin::RadarView& radar() const noexcept { return radar_; }
  [[nodiscard]] const rrm::ResourceManager& rrm() const noexcept { return rrm_; }
  [[nodiscard]] std::span<const plugin::DeletedTrack> deleted_tracks() const noexcept { return deleted_; }

  plugin::RequestResult act_request_look(const plugin::LookRequest& req);
  plugin::ApiStatus act_update_pending(TrackId track, const plugin::PendingUpdate& upd);
  plugin::ApiStatus act_cancel_pending(TrackId track);
  plugin::ApiStatus act_reject(TrackId track);
  plugin::ApiStatus act_drop(TrackId track);
  plugin::ApiStatus act_submit_plan(std::span<const plugin::PlanEntry> entries);
  plugin::ApiStatus act_set_timer(plugin::Layer layer, Time delay_us, std::uint64_t tag, bool from_init);
  plugin::ApiStatus act_report_decision(plugin::DecisionKindId kind);
  plugin::ApiStatus act_count(plugin::CounterId counter, double value);
  // PolicyContext (actions.cpp): the role check, then the action above or the admission state machine.
  [[nodiscard]] plugin::LayerMask roles_of(std::size_t plugin) const { return slots_.at(plugin).meta.layers; }
  [[nodiscard]] plugin::AdmissionState read_admission(plugin::Layer layer, TrackId track) const;
  [[nodiscard]] plugin::LookPreview pol_preview(const plugin::LookRequest& req) const;
  [[nodiscard]] plugin::LookPreview pol_preview_update(JobId job, const plugin::PendingUpdate& upd) const;
  plugin::RequestResult pol_request_look(const plugin::LookRequest& req);
  plugin::ApiStatus pol_update_pending(TrackId track, const plugin::PendingUpdate& upd);
  plugin::ApiStatus pol_cancel_pending(TrackId track);
  plugin::ApiStatus pol_submit_plan(std::span<const plugin::PlanEntry> entries);
  plugin::ApiStatus pol_defer(TrackId track);
  plugin::ApiStatus pol_admit(TrackId track);
  plugin::ApiStatus pol_reject(TrackId track);
  plugin::ApiStatus pol_drop(TrackId track);
  plugin::ApiStatus pol_set_timer(Time delay_us, std::uint64_t tag);

 private:
  struct Slot {
    PluginSpec spec;
    std::unique_ptr<plugin::IPlugin> obj;
    MetaCopy meta;                     // construction copy until init, the init copy afterwards
    plugin::IRevisitPolicy* l1 = nullptr;
    plugin::IDispatchPolicy* l2 = nullptr;
    plugin::IAdmissionPolicy* l3 = nullptr;
    plugin::IPolicy* policy = nullptr; // non-null: every role of the plug-in is served through this interface
    std::uint64_t entity = 0;          // lowest layer number (L1 0, L2 1, L3 2), CH02 2.7.4
    std::vector<double> counters;      // run sums
    mutable bool rng_called = false;   // the plug-in called rng(); apart from meta, which init replaces
  };

  void create_plugins();               // factory per plugin, plugin-index order; E-RES PLUGIN_META on a meta mismatch
  template <class F>
  void guarded(std::size_t plugin, std::string_view hook, F&& f);   // host.cpp
  // The checks of request_look and update_pending in table order; p holds the resulting values with status OK.
  [[nodiscard]] plugin::ApiStatus check_request_look(const plugin::LookRequest& req, rrm::RequestPreview& p) const;
  [[nodiscard]] plugin::ApiStatus check_update_pending(TrackId track, const plugin::PendingUpdate& upd,
                                                       rrm::UpdatePreview& p) const;
  plugin::ApiStatus fail(std::string_view action, plugin::ApiStatus st);   // STRICT / LENIENT (8.6b)
  void check_mxcsr_before(Time t) const;
  void check_mxcsr_after(std::size_t plugin, std::string_view hook, Time t) const;
  [[nodiscard]] std::size_t current_plugin() const;
  [[nodiscard]] std::optional<sim::PendingInfo> pending_info(TrackId track) const;
  void hook_row(core::EventKind kind, const HookSlot& s);   // HOOK_* events.csv row at delivery
  void deliver_confirmed(HookSlot& s);
  void deliver_look_complete(HookSlot& s);
  void deliver_deleted(HookSlot& s);
  void deliver_discarded(HookSlot& s);
  void deliver_frame(std::uint64_t m);
  void deliver_timer(std::size_t plugin, plugin::Layer layer, std::uint64_t tag);
  // Routed delivery (host.cpp): used when a plug-in of the run has the policy interface or policy.order is set.
  enum Ev : std::uint8_t { kEvConfirmed = 0, kEvLookEnd, kEvDeleted, kEvDiscarded, kEvFrame, kEvIdle, kEvCount };
  struct Recipient { std::uint16_t slot; std::uint8_t layer; };   // layer 0: IPolicy; else the Layer value
  void build_routes();                 // E-RES PLUGIN_META when policy.order is not a permutation of the plug-ins
  [[nodiscard]] bool owns(std::size_t plugin, plugin::Layer l) const {
    return (slots_[plugin].meta.layers & static_cast<plugin::LayerMask>(l)) != 0;
  }
  [[nodiscard]] bool subscribes(std::size_t plugin, plugin::PolicyEvent e) const {
    return (slots_[plugin].meta.events & static_cast<plugin::EventMask>(e)) != 0;
  }
  [[nodiscard]] plugin::Layer read_layer(std::size_t plugin) const {   // what the reads of a PolicyContext see
    return owns(plugin, plugin::Layer::L3) ? plugin::Layer::L3 : plugin::Layer::L1;
  }
  template <class F>
  void policy_call(std::size_t plugin, std::string_view hook, F&& f);   // guarded call with a PolicyContext
  void route_confirmed(HookSlot& s);
  void route_look_end(HookSlot& s, bool policy_only);
  void route_deleted(HookSlot& s, bool policy_only);
  void route_discarded(HookSlot& s);
  void route_frame(std::uint64_t m);
  void route_idle(Time now);
  void confirm_admitted(const TrackView& view);   // confirmation hooks of a track admitted after a deferral: every
                                        // recipient of the confirmation route but the plug-in that had the offer
  void drain_admitted();                // confirm_admitted for the tracks admitted inside the call that just returned
  void deliver_admission_timeout(const core::QueueItem& item);
  [[nodiscard]] bool deferred(TrackId track) const { return !deferred_.empty() && deferred_.count(track) != 0; }

  std::unique_ptr<rrm::TrackSourceAdapter> own_tracks_;   // product form only; declared first: the references below
  std::unique_ptr<rrm::RrmEventsAdapter> own_events_;     // bind to them
  HostConfig cfg_;
  rrm::ResourceManager& rrm_;
  rrm::ITrackSource& tracks_;
  core::IEventSink& queue_;
  rrm::IRrmEvents& events_;
  const plugin::RadarView& radar_;
  core::IPluginRngFactory& rng_factory_;
  const core::IOracleAccess* oracle_;
  std::vector<Slot> slots_;            // plugin-index order (8.6.2)
  std::size_t initialized_ = 0;        // see initialized_count()
  std::array<int, 3> owner_{-1, -1, -1};   // L1, L2, L3 -> plugin index
  HookSlotPool hooks_;
  HostTimelineView timeline_;
  Time now_ = 0;
  CallState* call_ = nullptr;
  std::set<TrackId> accepted_;         // confirmed and accepted by L3, not yet ended
  TrackId in_confirm_of_ = 0;          // track of the running L3 on_track_confirmed
  std::set<TrackId> rejected_;         // reject marks (8.6a.1)
  std::vector<plugin::DeletedTrack> deleted_;
  mutable std::map<TrackId, TrackView> view_cache_;   // track() results, valid during one plugin call
  mutable std::deque<std::vector<TrackId>> visible_cache_;   // one buffer per call, see HostTimelineView::unstarted_
  mutable std::vector<core::PluginCounterValue> counter_buf_;   // buffer of counter_sums()
  std::string tag_buf_;                // text of the last PLUGIN_ERROR / W-PLG tag
  core::config::ConfigParamSet empty_params_;   // ParamSet of a plugin without parameters
  // ---- policy interface; unused (routed_ false, containers empty) in a run of layer-interface plug-ins without
  // policy.order ----
  bool routed_ = false;
  plugin::EventMask subscribed_ = 0;   // union of the subscriptions of the policy-interface plug-ins
  std::array<std::vector<Recipient>, kEvCount> route_;
  struct Deferred { Time t_us; Time deadline_us; std::uint32_t generation; };
  std::map<TrackId, Deferred> deferred_;   // admission deferred, not yet decided
  std::uint32_t defer_generation_ = 0;
  std::vector<TrackId> admitted_pending_;  // admitted after a deferral; the confirmation hooks of the others are due
  bool draining_ = false;
  JobId look_complete_job_ = 0;        // job of the last HOOK_LOOK_COMPLETE item made (hook_look_end skips it)
  std::uint64_t timer_depth_ = 0;      // chain position of the zero-delay timer being delivered, or of the one whose
                                       // delivery made the hook item being delivered (HookSlot::chain); else 0
  AdmissionStats admission_;
};

}  // namespace sim::control::plugin_host
