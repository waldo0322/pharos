// SPDX-License-Identifier: MIT
// include/pharos/plugin_api.hpp -- scheduler plugin API 1.1 (normative declarations of CH08 8.6.4), with the parts
// that CH02 places in the same header: ParamSet (CH02 2.7.2), ResolvedConfigView (CH02 2.7.2) and the static
// registration (CH02 2.7a.1). The spec's #include "pharos/x.hpp" lines are written <pharos/x.hpp>, the include form
// of this tree.
#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <pharos/geo.hpp>         // sim::geo functions a plugin may call         (CH04 4.4.6)
#include <pharos/geo_types.hpp>   // sim::geo::GeoConfig                          (CH04 4.4.6)
#include <pharos/rng.hpp>         // RngStream                                    (CH03 3.5)
#include <pharos/track_view.hpp>  // TrackView, LookOutcome, PredictResult, EndReason, ...   (CH07 7.13)
#include <pharos/types.hpp>       // Time, TrackId, JobId, Vec<N>, Mat<N,M>      (CH02 2.4a)

#define SIM_PLUGIN_API_MAJOR 1
#define SIM_PLUGIN_API_MINOR 1
// Feature test for the policy interface (IPolicy, PolicyContext, PluginMeta::events).
#define SIM_PLUGIN_HAS_POLICY_INTERFACE 1

namespace sim::plugin {

inline constexpr Time kNoTime = -1;
class ParamSet;                                       // CH02 2.7.2; defined later in this header
class ResolvedConfigView;                             // CH02 2.7.2; defined later in this header

enum class ApiStatus : std::uint8_t {
  OK = 0, ERR_NO_TRACK = 1, ERR_PENDING_EXISTS = 2, ERR_ALREADY_STARTED = 3,
  ERR_OUT_OF_RANGE = 4, ERR_FORBIDDEN_FOR_LAYER = 5,
  ERR_NOT_PERMITTED = 6, ERR_NO_PENDING = 7, ERR_PLAN_CONFLICT = 8,
  ERR_NOT_ADMITTED = 9,       // the track waits for its admission decision (PolicyContext::defer_admission)
  ERR_ADMISSION_STATE = 10,   // the admission of the track is in another state than the action needs
  ERR_NOT_SUBSCRIBED = 11 };  // the plug-in did not declare the event the action leads to (PluginMeta::events)

// Record codes: an enumeration marked "= CH12 ... codes" has the CH12 12.8.2 record code as its value.
// Every other enumeration of this header is written to records by token name, never by integer value, except
// ApiStatus: a W-PLG row holds its name in reason and its integer value in i2.
enum class Layer : std::uint8_t { L1 = 1, L2 = 2, L3 = 4 };
using LayerMask = std::uint8_t;                       // bitwise OR of Layer values
enum class JobKind : std::uint8_t { TRACK = 1, INIT = 2, CONFIRM = 3, SEARCH = 4 };   // = CH12 task_kind codes
enum class JobState : std::uint8_t { DONE = 1, DISCARDED = 2, CANCELLED = 3,         // = CH12 job_state codes;
                                     PENDING = 4, RELEASED = 5, RUNNING = 6 };      // RUNNING: never in a record
enum class ReleaseMode : std::uint8_t { EXPLICIT = 0, PERIODIC = 1 };
enum class BeamState : std::uint8_t { FREE = 0, LOOK = 1, OVERHEAD = 2, RESERVED = 3 };
enum class StopKind : std::uint8_t { DECISION = 1 };   // = CH12 stop_kind codes; value 2 is not used
enum class L2Mode : std::uint8_t { KEY = 0, SELECT = 1 };
using sim::EndReason;  // CH07 7.13.5 (track_view.hpp); on_track_deleted receives EXISTENCE..SHED only
// sim::EndReason (CH07 7.10.3 tokens, values = CH12 12.8.2 track_end_reason, NONE = 0) is declared in
// track_view.hpp (CH07 7.13.5) and is not redefined here. Values 1-9 equal sim::core::TerminationReason (CH02 2.4.4).
// Plugins see 1-7 in on_track_deleted and 1-7 or 10 (SCENARIO_END) in TimelineView::deleted_tracks (8.15.4).
enum class MayChange : std::uint8_t { K = 4,   // values 1, 2 and 8 are not used
                                      SHED = 16, REJECT = 32 };
using MayChangeMask = std::uint8_t;
using DecisionKindId = std::uint16_t;                 // index into PluginMeta::decision_kinds
using CounterId = std::uint16_t;                      // index into PluginMeta::counters

struct ApiVersion { std::uint16_t major; std::uint16_t minor; };

struct JobView {                                      // read-only copy of a JobRecord (8.2.1)
  JobId id; JobKind kind; TrackId track;              // track = 0 for SEARCH; also 0 for INIT, CONFIRM in plugin views
  JobState state; ReleaseMode mode;
  Time request_us, release_req_us, release_us, deadline_us;
  Time expiry_us;                                     // kNoTime if none
  Time latest_start_us;                               // kNoTime if none (constraint J7)
  Time period_us;                                     // T of the PERIODIC request, else kNoTime; not changed by
                                                      // update_pending (8.2.1)
  Time fixed_start_us;                                // kNoTime if not fixed; PLANNED only (8.3.5; not
                                                      // offered in this version): always kNoTime in v1
  Time start_us, end_us;                              // kNoTime until started
  std::int8_t k; std::int8_t waveform;                // k is never 0; waveform = radar.waveform.id (CH06), never 0
  Time exec_us;                                       // C_J (EQ-08-001)
  bool clamped;
  double weight;                                      // TRACK: class weight; INIT, CONFIRM: class weight of the INIT track;
                                                      // SEARCH: search.weight (8.2.1)
  std::int32_t search_cell;                           // cell task index c of a SEARCH job (8.8.1), -1 otherwise
  std::uint32_t version;
};

struct LookRequest {
  TrackId track = 0;
  ReleaseMode mode = ReleaseMode::PERIODIC;
  Time release_us = kNoTime;                          // EXPLICIT only
  Time deadline_us = kNoTime;                         // EXPLICIT only
  Time period_us = kNoTime;                           // PERIODIC only
  std::int8_t k = 0;                                  // 0 = declared k of the track
  Time latest_start_us = kNoTime;                     // optional, constraint J7
};
struct PendingUpdate {
  std::optional<Time> release_us, deadline_us, latest_start_us;
  std::optional<std::int8_t> k;
};
struct RequestResult { ApiStatus status; JobId job; };
struct LookPreview {                                  // what request_look or update_pending would give at this moment
  ApiStatus status = ApiStatus::ERR_NOT_PERMITTED;    // status of the action; the other fields are set with OK only
  Time release_us = kNoTime;                          // effective release r_J (EQ-08-002)
  std::int8_t k = 0;                                  // number of dwells, the declared k resolved
  Time dwell_us = 0;                                  // length of each dwell (EQ-06-092)
  Time exec_us = 0;                                   // C_J = k * dwell_us + t_sw, the later JobView::exec_us
};
struct PlanEntry { JobId job; Time start_us; };
struct DispatchKey { double k0 = 0.0; double k1 = 0.0; };   // ties: (d, r, JobId), EQ-08-013

struct WaveformInfo { std::int8_t id; double tau_e_s; std::int32_t n_sub; double dr_m; double energy_j; };
struct SearchInfo {                                   // 8.8
  std::uint8_t variant;                               // 0 NONE, 1 SCHEDULED, 2 RESERVED
  double rho_search_lin;                              // search occupancy rho_s (EQ-08-025), dimensionless
  Time frame_us, period_us, block_us, block_period_us, phase_us;   // kNoTime if not applicable
                                                      // period_us: T_s = T_f / n_s (SCHEDULED)
  std::int32_t dwells_per_frame;
};

// RadarView, TimelineView, ReadContext and the layer contexts are pure interfaces: the host implements
// them in derived classes and passes references to the hooks. Plugins never create or copy them.
class RadarView {                                     // read-only radar and world-rule constants
 public:
  virtual ~RadarView() = default;
  virtual Time dwell_us() const = 0;                  // t_min, the shortest dwell; a search look has this length
  virtual Time dwell_max_us() const { return dwell_us(); }   // t_max, the longest dwell; equal to t_min with BLAIR
  virtual Time dwell_us_at(double /*range_m*/) const { return dwell_us(); }   // length of the dwells of a look with
                                                      // this predicted slant range (EQ-06-092)
  virtual int max_dwells_per_look() const = 0;        // radar.max_dwells_per_look, from 1 to 5
  virtual Time min_revisit_us() const = 0;            // T_min
  virtual Time beam_switch_us() const = 0;            // t_sw
  virtual std::span<const WaveformInfo> waveforms() const = 0;   // Blair tab. 2.2, 8 entries
  virtual std::int8_t waveform_id() const = 0;        // radar.waveform.id: the waveform of every dwell (CH06)
  virtual double pfa() const = 0;                     // read only (8.10)
  virtual std::uint8_t look_combine() const = 0;      // 0 BLAIR-OR, 1 NCI
  virtual double threshold_lin(int k) const = 0;      // eta or eta_k (EQ-08-028)
  virtual double beamwidth_rad(int axis, bool two_way, double off_broadside_rad) const = 0;  // CH06 EQ-06-027
                                                      // axis: 0 = B (azimuth), 1 = E (elevation);
                                                      // table read by CH06 6.4.5 bw_table_read: |x| >= X60 (deg_to_rad(60)) reads T[600]
  virtual double scan_gain_db(double b_rad, double e_rad) const = 0;     // G_sc, CH06 EQ-06-023, run pattern variant
  virtual double scan_loss_amp_lin(double b_rad, double e_rad) const = 0;  // c_s, CH06 EQ-06-028
  virtual double stc_gain_lin(double r_m) const = 0;  // CH06 EQ-06-002, run MDL-RAD-STC-v1 variant
  virtual double monopulse_slope0_lin() const = 0;    // k_m0 = 48, CH06 EQ-06-050
  virtual double wavelength_m() const = 0;            // radar.wavelength_m (CH06 6.2)
  virtual double k0_jpk() const = 0;                  // Boltzmann constant as published (CH06 6.2)
  virtual double t0_k() const = 0;                    // reference noise temperature (CH06 6.2)
  virtual Time host_look_us() const = 0;              // k_init * t_max + t_sw, track_mgmt.init_dwells: the longest
                                                      // INIT or CONFIRM look
  virtual double face_tilt_rad() const = 0;           // e_b
  virtual double fov_b_max_rad() const = 0;           // B_max = geo().b_max_rad, geo.fov.b_max_deg (CH04), EQ-08-011
  virtual double fov_eb_max_rad() const = 0;          // E-bar_max = geo().eb_max_rad, geo.fov.eb_max_deg (CH04), EQ-08-011
  virtual const sim::geo::GeoConfig& geo() const = 0; // CH04 4.4.6; argument of sim::geo::coverage, los_visible,
                                                      // fov_angle_inside (pharos/geo.hpp)
  virtual double track_gate_half_m() const = 0;
  virtual SearchInfo search() const = 0;
  virtual std::uint8_t timeline_variant() const = 0;  // 0 WORK-CONSERVING, 1 PLANNED (not offered in this version)
  virtual std::uint8_t overload_variant() const = 0;  // 0 (DEFER-MINREV, 8.5)
  virtual std::uint8_t decision_overhead_variant() const = 0;   // experimental (8.13): 0 ZERO, 1 HOLD-DECLARED,
                                                      // 2 RESERVE-ONLY
  virtual std::uint8_t relook_variant() const = 0;    // 0 (NOMINAL, 8.11)
  virtual MayChangeMask may_change() const = 0;
};

struct OccupancyUs { Time track_us, init_us, confirm_us, search_us, sw_us, stop_decision_us,
                     reserved_us, idle_us; };         // EQ-08-038
struct DeletedTrack { TrackId id; Time t_us; EndReason reason; };
struct StopRecord { StopKind kind; Time start_us, end_us; };

class TimelineView {                                  // 8.15
 public:
  virtual ~TimelineView() = default;
  virtual Time now() const = 0;
  virtual BeamState beam_state() const = 0;
  virtual Time busy_until_us() const = 0;             // end of current look, stop or block; now() if FREE
  virtual std::optional<JobView> running() const = 0;
  virtual std::span<const JobView> unstarted_jobs() const = 0;   // PENDING and RELEASED, ascending JobId
                                                      // (host jobs: track = 0)
  virtual Time last_deadline_us(TrackId) const = 0;   // deadline of the TRACK job with the largest JobId of the track
                                                      // (any state); kNoTime if none or the track is not visible
  virtual std::span<const DeletedTrack> deleted_tracks() const = 0;   // admitted tracks in the order of their end;
                                                      // a snapshot, valid until the hook returns
  virtual OccupancyUs occupancy() const = 0;          // cumulative since t = 0
  virtual std::span<const StopRecord> stops() const = 0;   // experimental (8.13): stop history, ascending start;
                                                           // empty unless HOLD-DECLARED
  virtual double nominal_utilization() const = 0;     // U_nom(now), EQ-08-039
  virtual Time next_block_start_us() const = 0;       // earliest nominal phi_s + m*P_s >= now, not cut at T_end;
                                                      // kNoTime unless RESERVED
  virtual Time pending_overhead_us() const = 0;       // W; experimental (8.13): 0 unless HOLD-DECLARED
};

struct OracleResult { ApiStatus status; Vec<3> accel_enu_mps2; };

class ReadContext {                                   // read-only services available in every hook
 public:
  virtual ~ReadContext() = default;
  virtual Time now() const = 0;
  virtual const RadarView& radar() const = 0;
  virtual const TimelineView& timeline() const = 0;
  virtual const TrackView* track(TrackId) const = 0;  // nullptr if not visible
  virtual std::span<const TrackId> visible_tracks() const = 0;   // ascending TrackId
  virtual std::optional<JobView> pending_job(TrackId) const = 0;
  virtual std::optional<JobView> job(JobId) const = 0;   // also finished jobs (DONE, DISCARDED, CANCELLED) of this run
  // predict_pos_cov, expected_snr_db and plan_pd stop the run (E-NUM) if the predicted position is less than 1 m from
  // the radar, predict_pos_cov also if it is almost straight above or below (horizontal distance below 1e-6 of the
  // range).
  // predict_state has no such limit.
  virtual PredictResult predict_state(TrackId, Time) const = 0;     // CH07 7.13.3
  virtual PosCovResult predict_pos_cov(TrackId, Time) const = 0;
  virtual Vec<3> accel_estimate(TrackId, Time) const = 0;
  virtual SnrPlan expected_snr_db(TrackId, std::int8_t waveform, std::int8_t k, Time) const = 0;
  virtual double plan_pd(TrackId, std::int8_t waveform, std::int8_t k, Time, std::uint8_t basis) const = 0;
                                                      // waveform must be radar().waveform_id(); basis: 0 = MLE,
                                                      // 1 = LOWER-BOUND; outside the domain: NaN (8.6.4, CH07 7.13.3)
  virtual RngStream rng(std::uint64_t index) const = 0;   // purpose 6, entity = lowest layer number of the plugin,
                                                      // L1 = 0, L2 = 1, L3 = 2 (CH02 2.7.4)
  virtual OracleResult oracle_accel(TrackId, Time) const = 0;   // experimental; ERR_NOT_PERMITTED unless
                                                      // oracle.enabled; t <= now() (8.7)
};

class L1Context : public ReadContext {
 public:
  virtual RequestResult request_look(const LookRequest&) = 0;
  virtual ApiStatus update_pending(TrackId, const PendingUpdate&) = 0;
  // The status, release, number of dwells and antenna time that request_look, or update_pending for this unstarted
  // TRACK job, would give now. No job, record, warning or error results, whatever the status.
  virtual LookPreview preview(const LookRequest&) const { return {}; }
  virtual LookPreview preview_update(JobId, const PendingUpdate&) const { return {}; }
  virtual ApiStatus cancel_pending(TrackId) = 0;
  virtual ApiStatus set_timer(Time delay_us, std::uint64_t tag) = 0;
  virtual ApiStatus report_decision(DecisionKindId) = 0;
  virtual ApiStatus count(CounterId, double value) = 0;
};
class L2Context : public ReadContext {
 public:
  virtual ApiStatus submit_plan(std::span<const PlanEntry>) = 0;   // PLANNED only (8.3.5; not offered in this version)
  virtual ApiStatus set_timer(Time delay_us, std::uint64_t tag) = 0;
  virtual ApiStatus report_decision(DecisionKindId) = 0;
  virtual ApiStatus count(CounterId, double value) = 0;
};
class L2SelectContext : public ReadContext {
 public:
  virtual ApiStatus count(CounterId, double value) = 0;
};
class L3Context : public ReadContext {
 public:
  virtual ApiStatus reject(TrackId) = 0;              // only inside on_track_confirmed of that track;
                                                      // effects after that hook returns (8.6a.1)
  virtual ApiStatus drop(TrackId) = 0;
  virtual ApiStatus set_timer(Time delay_us, std::uint64_t tag) = 0;
  virtual ApiStatus report_decision(DecisionKindId) = 0;
  virtual ApiStatus count(CounterId, double value) = 0;
};
class InitContext : public ReadContext {
 public:
  virtual ApiStatus set_timer(Layer layer, Time delay_us, std::uint64_t tag) = 0;   // layer not owned ->
                                                      // ERR_FORBIDDEN_FOR_LAYER
  // The delay is at least 1 us. For a plug-in of the policy interface the checks are, in this order:
  // PolicyEvent::TIMER (ERR_NOT_SUBSCRIBED), the delay, the layer; the timer arrives through IPolicy::on_timer.
  virtual std::string_view alg_variant() const = 0;   // variant of this plugin's ALG chosen in [models] (CH10 10.1.6)
};
class FinalizeContext : public ReadContext {
 public:
  virtual ApiStatus count(CounterId, double value) = 0;
};

// Unused parameter names of default bodies are comments so that the header compiles under /W4 /WX (C4100).
class IRevisitPolicy {                                // L1
 public:
  virtual ~IRevisitPolicy() = default;
  virtual void on_track_confirmed(L1Context&, const TrackView&) {}
  virtual void on_look_complete(L1Context&, const LookOutcome&, const JobView&) {}
  virtual void on_job_discarded(L1Context&, const JobView&) {}
  virtual void on_track_deleted(L1Context&, TrackId, EndReason) {}
  virtual void on_timer(L1Context&, std::uint64_t /*tag*/) {}
};
class IDispatchPolicy {                               // L2
 public:
  virtual ~IDispatchPolicy() = default;
  virtual DispatchKey key(const ReadContext&, const JobView&, Time /*now*/) const { return {}; }
  virtual std::optional<JobId> select_next(L2SelectContext&, std::span<const JobView> eligible,
                                           Time /*now*/) {      // default = host NP-EDF (EQ-08-012)
    if (eligible.empty()) return std::nullopt;
    const auto it = std::min_element(eligible.begin(), eligible.end(),
        [](const JobView& a, const JobView& b) {
          return std::tie(a.deadline_us, a.release_us, a.id) < std::tie(b.deadline_us, b.release_us, b.id); });
    return it->id;
  }
  virtual void on_beam_idle(L2Context&, Time /*now*/) {}
  virtual void on_frame(L2Context&, std::uint64_t /*frame*/) {}
  virtual void on_timer(L2Context&, std::uint64_t /*tag*/) {}
  virtual void on_track_deleted(L2Context&, TrackId, EndReason) {}
};
class IAdmissionPolicy {                              // L3
 public:
  virtual ~IAdmissionPolicy() = default;
  virtual void on_track_confirmed(L3Context&, const TrackView&) {}
  virtual void on_look_complete(L3Context&, const LookOutcome&, const JobView&) {}
  virtual void on_frame(L3Context&, std::uint64_t /*frame*/) {}
  virtual void on_timer(L3Context&, std::uint64_t /*tag*/) {}
  virtual void on_track_deleted(L3Context&, TrackId, EndReason) {}
};

// ---- Policy interface ------------------------------------------------------------------------------------------
// L1, L2 and L3 are roles: what a plug-in decides (revisit requests, dispatch order, admission and shedding). A
// plug-in that implements IPolicy receives every event it subscribes to through one interface and one context, and
// that context offers the actions of all roles the plug-in owns in every hook. Which logic runs at which event, and in
// which order, is the choice of the plug-in. Each layer interface receives the context and permissions of its layer.
enum class PolicyEvent : std::uint8_t {               // bits of PluginMeta::events
  TRACK_CONFIRMED = 1,   // a track was confirmed; the L3 owner decides its admission here (admit, reject, defer)
  LOOK_END = 2,          // a look of any kind ended (TRACK, INIT, CONFIRM, SEARCH), before the next dispatch
  JOB_DISCARDED = 4,     // a TRACK job expired unstarted
  TRACK_DELETED = 8,     // an admitted track, or a track whose admission was deferred, ended
  FRAME = 16,            // search frame boundary (SCHEDULED search)
  TIMER = 32,            // a timer of this plug-in fired
  BEAM_IDLE = 64         // the antenna is free and no job can start
};
using EventMask = std::uint8_t;                       // bitwise OR of PolicyEvent values
constexpr EventMask operator|(PolicyEvent a, PolicyEvent b) noexcept {
  return static_cast<EventMask>(static_cast<EventMask>(a) | static_cast<EventMask>(b));
}
constexpr EventMask operator|(EventMask a, PolicyEvent b) noexcept {
  return static_cast<EventMask>(a | static_cast<EventMask>(b));
}
inline constexpr EventMask kAllPolicyEvents = 0x7f;
// TRACK_CONFIRMED: an L3 owner that has a confirmation hook gets the offer first, whatever policy.order says, and
// decides the admission; without such a hook a live track is admitted. Every other recipient is called once, in the
// order of the event, when the track is admitted: in the same delivery, or, for a deferred track, when the hook that
// admitted it returns or at the time limit. That later confirmation carries the tracker's stored TrackView of the
// track, with `pending` as of the notification. A rejected track is told to no other recipient.
// LOOK_END, JOB_DISCARDED: when a recipient ends the track of the event (drop), the recipients after it are not called
// for this event; the deletion goes to the recipients of TRACK_DELETED. A TRACK look at whose end the tracker deleted
// the track is still told to every recipient.
// JOB_DISCARDED: TRACK jobs only; a SEARCH job that expires is not reported.
// TRACK_DELETED: when a track ends while its admission is deferred, only the L3 owner is told, if it subscribes
// (a rejection and the end of the scenario have no deletion hook). TimelineView::deleted_tracks lists admitted tracks
// only.
// An exception raised by a context call must reach the host: a plug-in does not catch it.

enum class AdmissionState : std::uint8_t {
  NONE = 0,       // no live confirmed track with this ID that the plug-in may see
  OFFERED = 1,    // inside the TRACK_CONFIRMED delivery of the track, not yet decided
  DEFERRED = 2,   // defer_admission was called; no TRACK job can be requested
  ADMITTED = 3
};

class PolicyContext : public ReadContext {            // one context for every hook of IPolicy
 public:
  virtual LayerMask roles() const = 0;                // the roles this plug-in owns (= PluginMeta::layers)
  virtual AdmissionState admission_state(TrackId) const = 0;
  // An action of a role the plug-in does not own returns ERR_FORBIDDEN_FOR_LAYER. The other checks are those of the
  // layer contexts.
  virtual RequestResult request_look(const LookRequest&) = 0;            // L1; a track that is not admitted yet:
                                                                         // ERR_NOT_ADMITTED
  virtual ApiStatus update_pending(TrackId, const PendingUpdate&) = 0;   // L1
  virtual LookPreview preview(const LookRequest&) const { return {}; }   // L1, as L1Context::preview
  virtual LookPreview preview_update(JobId, const PendingUpdate&) const { return {}; }   // L1
  virtual ApiStatus cancel_pending(TrackId) = 0;                         // L1
  virtual ApiStatus submit_plan(std::span<const PlanEntry>) = 0;         // L2, PLANNED only
  // L3. Admission of a confirmed track: inside its TRACK_CONFIRMED hook the owner may admit it (so that a look can
  // be requested in the same hook), reject it, defer the decision, or do nothing (= admitted when the hook returns).
  // A deferred track is decided later, in any hook, with admit or reject. Without a decision the host admits it
  // policy.admission_defer_max_us after the deferral and writes a warning. A deferral does not change the tracker:
  // its association and update rules hold for a deferred track as for any confirmed track (it can still get an
  // opportunistic update where those are enabled). The L1 plug-ins of this repository start the first revisit window
  // at the admission when the window computed from the last look has passed by then.
  virtual ApiStatus defer_admission(TrackId) = 0;
  virtual ApiStatus admit(TrackId) = 0;
  virtual ApiStatus reject(TrackId) = 0;              // the track being confirmed, or a deferred track
  virtual ApiStatus drop(TrackId) = 0;                // an admitted track; not in the hook that admitted it after
                                                      // a deferral (ERR_ADMISSION_STATE)
  virtual ApiStatus set_timer(Time delay_us, std::uint64_t tag) = 0;   // needs PolicyEvent::TIMER. delay 0: in this
                                                      // microsecond, after the running event, before the dispatch
  // Zero-delay timers that cause one another form a chain: a zero-delay timer set while a zero-delay timer is
  // delivered, or while a hook item made during such a delivery is delivered in the same microsecond, is the next
  // link. A chain of more than 64 links stops the run (E-PLG) in both error modes. Timers that do not cause each
  // other do not count against each other; the dispatch and the idle hook start no chain.
  virtual ApiStatus report_decision(DecisionKindId) = 0;
  virtual ApiStatus count(CounterId, double value) = 0;
};

class IPolicy {                                       // returned by IPlugin::policy(); a hook is called only for
 public:                                              // an event in PluginMeta::events
  virtual ~IPolicy() = default;
  virtual void on_track_confirmed(PolicyContext&, const TrackView&) {}
  // outcome: the tracker's result of a TRACK look; nullptr for an INIT, CONFIRM or SEARCH look (their tracks are not
  // visible to plug-ins). job is the plug-in view of the job.
  virtual void on_look_end(PolicyContext&, const JobView& /*job*/, const LookOutcome* /*outcome*/) {}
  virtual void on_job_discarded(PolicyContext&, const JobView&) {}
  virtual void on_track_deleted(PolicyContext&, TrackId, EndReason) {}
  virtual void on_frame(PolicyContext&, std::uint64_t /*frame*/) {}
  virtual void on_timer(PolicyContext&, std::uint64_t /*tag*/) {}
  virtual void on_beam_idle(PolicyContext&, Time /*now*/) {}
  // Dispatch decision of the L2 owner (PluginMeta::l2_mode), asked when the antenna is free: the contract of
  // IDispatchPolicy::key and select_next.
  virtual DispatchKey key(const ReadContext&, const JobView&, Time /*now*/) const { return {}; }
  virtual std::optional<JobId> select_next(L2SelectContext&, std::span<const JobView> eligible, Time /*now*/) {
    if (eligible.empty()) return std::nullopt;
    const auto it = std::min_element(eligible.begin(), eligible.end(),
        [](const JobView& a, const JobView& b) {
          return std::tie(a.deadline_us, a.release_us, a.id) < std::tie(b.deadline_us, b.release_us, b.id); });
    return it->id;
  }
};

struct DecisionKindDecl { std::string_view name; Time wcet_us; };   // 8.13; wcet_us is final after init (8.6.5)
struct CounterDecl { std::string_view name; bool integer; };
enum class ParamScope : std::uint8_t { PLUGIN = 0, CLASS = 1 };   // CLASS keys only in [alg.<s>.<class>] (CH10 10.2.4)
struct ParamDecl { std::string_view key; std::string_view type; std::string_view unit;   // canonical strings
                   std::string_view default_value; std::string_view range; ParamScope scope; };   // (8.6.4, TV-RRM-031)
struct PluginMeta {                   // fields marked (init) are final after init(); all others are fixed at construction (8.6.5)
  std::string_view alg_id;            // e.g. "ALG-EDF-v1"
  std::string_view variant;           // (init) registry variant run by this object; = InitContext::alg_variant() after init
  std::string_view short_name;        // e.g. "EDF"
  LayerMask layers;
  ApiVersion api_required;            // major must equal SIM_PLUGIN_API_MAJOR
  L2Mode l2_mode;                     // used only if layers contains L2
  // Before init this mask must match P::requires_may_change_of for the registry defaults. The host checks it at startup.
  MayChangeMask requires_may_change;  // (init) = P::requires_may_change_of(params) after init (8.6.3)
  std::span<const DecisionKindDecl> decision_kinds;   // names and order fixed; wcet_us (init)
  std::span<const CounterDecl> counters;
  std::span<const ParamDecl> params;
  std::span<const std::string_view> citations;   // bib keys (docs/spec/C_references.md) of the registry entry's
                                                 // citations: the part before the first comma (no locator), registry
                                                 // order, each once
  bool uses_rng;                      // true if the policy calls ReadContext::rng(); the manifest also records true
                                      // for a policy that calls it without this declaration
  bool reads_class_meta;              // true if the policy reads TrackView.cls (class id, weight, maneuver bound)
  std::string_view admission_release_rule;   // L3 admission test: when the utilization of a deleted task is
                                             // returned (8.15.4); "" without such a test; printable ASCII,
                                             // at most 200 bytes
  EventMask events = 0;               // events delivered to IPlugin::policy(); 0 for a plug-in of the layer interfaces
};

class IPlugin {
 public:
  virtual ~IPlugin() = default;
  virtual const PluginMeta& meta() const = 0;
  virtual void init(InitContext&, const ParamSet&) = 0;
  virtual IRevisitPolicy* l1() { return nullptr; }
  virtual IDispatchPolicy* l2() { return nullptr; }
  virtual IAdmissionPolicy* l3() { return nullptr; }
  virtual void finalize(FinalizeContext&) {}
  virtual IPolicy* policy() { return nullptr; }   // non-null: the host uses this interface for every role in
                                                  // meta().layers and does not call l1(), l2(), l3()
};

struct PluginCheck {                  // result of the optional static validate_of (8.6.4)
  std::vector<std::string> errors;    // ASCII, at most 200 bytes each; any error: E-CFG CFG_PLUGIN_RULE at stage S2
  std::vector<std::string> warnings;  // ASCII, at most 200 bytes each; each one a W-PLGRULE validation record
};

using PluginFactory = std::unique_ptr<IPlugin> (*)();
// Plugin class contract (8.6.5): the factory returns std::unique_ptr<P>, P derives from IPlugin and has
//   static constexpr ApiVersion kApiRequired;                                 // = meta().api_required
//   static MayChangeMask requires_may_change_of(const ParamSet&);
//                                                                           // pure function of its arguments (8.6.3)
// and may optionally declare
//   static PluginCheck validate_of(const ParamSet&, const ResolvedConfigView&);   // pure function of its arguments
// Registers a factory under an ALG ID in a constant-initialised table (CH02 2.7a.1).
// The macro static_asserts the API major and expands to a constant-initialised registry entry that also holds
// &P::requires_may_change_of and &P::validate_of (the default validate_none if P has no validate_of).
// SIM_REGISTER_PLUGIN: defined in CH02 2.7a.1 (below)

}  // namespace sim::plugin

// include/pharos/plugin_api.hpp (continued) -- ParamSet referenced by IPlugin::init (CH08 8.6.4), CH02 2.7.2
namespace sim::plugin {
class ParamSet {                       // immutable; valid only during the call that receives it: init(), or
                                       // requires_may_change_of or validate_of at stage S2 (Algorithm 2.6)
                                       // -- copy what you need
 public:
  virtual ~ParamSet() = default;
  // key: path relative to alg.<s>. as declared in the plugin's parameter schema, e.g. "period_us",
  //      "analytic.sigma_mps2"; class keys of alg.<s>.<class>. are read with the cls argument (CH10 10.2.4)
  virtual bool has(std::string_view key, std::string_view cls = {}) const = 0;   // true only for a leaf value (2.7.2)
  virtual std::int64_t get_int(std::string_view key, std::string_view cls = {}) const = 0;          // int64
  virtual double get_float(std::string_view key, std::string_view cls = {}) const = 0;              // float64
  virtual bool get_bool(std::string_view key, std::string_view cls = {}) const = 0;                 // bool
  virtual std::string_view get_string(std::string_view key, std::string_view cls = {}) const = 0;   // string, enum{...}
  virtual std::span<const std::int64_t> get_int_array(std::string_view key, std::string_view cls = {}) const = 0;
  virtual std::span<const double> get_float_array(std::string_view key, std::string_view cls = {}) const = 0;
  virtual std::span<const bool> get_bool_array(std::string_view key, std::string_view cls = {}) const = 0;
  virtual std::span<const std::string_view> get_string_array(std::string_view key,
                                                              std::string_view cls = {}) const = 0;
                                                                    // array<string>, array<enum{...}>
  virtual std::span<const std::string_view> class_names() const = 0;   // track classes of the run (2.7.2),
                                                                         // ascending byte order
  virtual std::int64_t class_dwells(std::string_view cls) const = 0;   // track_class.<cls>.dwells of the resolved
                                       // configuration (k_decl); not a parameter key, always readable; a cls outside
                                       // class_names() returns 0 and is a PARAM_ACCESS violation
};
}  // namespace sim::plugin

// include/pharos/plugin_api.hpp (continued) -- ResolvedConfigView, second argument of validate_of (CH08 8.6.4)
namespace sim::plugin {
class ResolvedConfigView {             // immutable; valid only during the validate_of call that receives it
                                       // (stage S2, Algorithm 2.6) -- copy what you need
 public:
  virtual ~ResolvedConfigView() = default;
  // path: full key path of the resolved configuration (2.8.5), e.g. "radar.max_dwells_per_look",
  //       "track_class.aircraft.dwells", "alg.edf.aircraft.period_us"; readable sections are listed in 2.7.2
  virtual bool has(std::string_view path) const = 0;   // true only for a readable leaf value (2.7.2)
  virtual std::int64_t get_int(std::string_view path) const = 0;                       // int64
  virtual double get_float(std::string_view path) const = 0;                           // float64
  virtual bool get_bool(std::string_view path) const = 0;                              // bool
  virtual std::string_view get_string(std::string_view path) const = 0;                // string, enum{...}
  virtual std::span<const std::int64_t> get_int_array(std::string_view path) const = 0;
  virtual std::span<const double> get_float_array(std::string_view path) const = 0;
  virtual std::span<const bool> get_bool_array(std::string_view path) const = 0;
  virtual std::span<const std::string_view> get_string_array(std::string_view path) const = 0;   // e.g. "policy.plugins"
  virtual std::span<const std::string_view> class_names() const = 0;   // track classes of the run (2.7.2),
                                                                         // ascending byte order
};
}  // namespace sim::plugin

// include/pharos/plugin_api.hpp (continued) -- implementation of the macro reserved in CH08 8.6.4 (CH02 2.7a.1)
namespace sim::plugin::detail {
using MayChangeFn = MayChangeMask (*)(const ParamSet&);
using ValidateFn = PluginCheck (*)(const ParamSet&, const ResolvedConfigView&);
struct Registration { std::string_view alg_id; ApiVersion api; PluginFactory factory; MayChangeFn requires_may_change_of;
                      ValidateFn validate_of; };
consteval bool valid_alg_id(std::string_view s) {             // ^ALG-[A-Z0-9]+(-[A-Z0-9]+)*-v[1-9][0-9]{0,17}$
  if (s.size() < 7 || s.substr(0, 4) != "ALG-") return false;
  const auto v = s.rfind("-v");                                 // the name part holds no lower-case letter
  if (v == std::string_view::npos || v < 5 || v + 2 >= s.size()) return false;
  const auto ver = s.substr(v + 2);
  if (ver[0] == '0' || ver.size() > 18) return false;
  for (char c : ver) if (c < '0' || c > '9') return false;
  bool prev_dash = true;                                        // no empty segment, no leading or trailing '-'
  for (char c : s.substr(4, v - 4)) {
    if (c == '-') { if (prev_dash) return false; prev_dash = true; }
    else if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) prev_dash = false;
    else return false;
  }
  return !prev_dash;
}
template <class P> consteval ApiVersion api_of(std::unique_ptr<P> (*)()) { return P::kApiRequired; }
template <class P> consteval MayChangeFn rmc_of(std::unique_ptr<P> (*)()) { return &P::requires_may_change_of; }
inline PluginCheck validate_none(const ParamSet&, const ResolvedConfigView&) { return {}; }   // no errors, no warnings
template <class P> consteval ValidateFn val_of(std::unique_ptr<P> (*)()) {
  if constexpr (requires { &P::validate_of; }) return &P::validate_of;   // optional static member (CH08 8.6.4)
  else return &validate_none;
}
}  // namespace sim::plugin::detail

// sim_add_plugin passes its ALG_ID to the plug-in translation unit as SIM_PLUGIN_ALG_ID (cmake/SimPlugins.cmake). The
// generated table is sorted and checked for duplicates by that declared ID, so the macro must register the same ID.
#ifdef SIM_PLUGIN_ALG_ID
#define SIM_PLUGIN_DECLARED_ID_CHECK(alg_id_literal)                                                 \
  static_assert(::std::string_view(alg_id_literal) == ::std::string_view(SIM_PLUGIN_ALG_ID),        \
                "SIM_REGISTER_PLUGIN(" alg_id_literal ") differs from sim_add_plugin(ALG_ID "       \
                SIM_PLUGIN_ALG_ID "). "                                         \
                "Use the same registered ID in the source and in cmake/ExtensionPolicies.cmake.");
#else
#define SIM_PLUGIN_DECLARED_ID_CHECK(alg_id_literal)
#endif

#define SIM_REGISTER_PLUGIN(alg_id_literal, factory_fn)                                              \
  static_assert(::sim::plugin::detail::valid_alg_id(alg_id_literal), "invalid ALG ID");              \
  SIM_PLUGIN_DECLARED_ID_CHECK(alg_id_literal)                                                       \
  static_assert(::sim::plugin::detail::api_of(&factory_fn).major == SIM_PLUGIN_API_MAJOR,           \
                "plugin API MAJOR differs from the host API MAJOR");                                \
  extern const ::sim::plugin::detail::Registration SIM_PLUGIN_REG_SYMBOL;                           \
  constinit const ::sim::plugin::detail::Registration SIM_PLUGIN_REG_SYMBOL{                        \
      alg_id_literal, ::sim::plugin::detail::api_of(&factory_fn),                                   \
      +[]() -> std::unique_ptr<::sim::plugin::IPlugin> { return factory_fn(); },                    \
      ::sim::plugin::detail::rmc_of(&factory_fn), ::sim::plugin::detail::val_of(&factory_fn)}
