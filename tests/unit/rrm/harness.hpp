// SPDX-License-Identifier: MIT
// Test harness of the unit "rrm": the TV harness of CH08 8.16.1 as a small run assembly. It drives the kernel engine
// (core::Engine) with the resource manager, the plugin host and the registered plugins, and stands in for the track
// management (stub track source: tracks injected as confirmed, constant-velocity predictions, every look a hit unless
// the test lists it as a miss) and for the sensor (dwell commands are kept, no returns are computed). Records of the
// resource manager, the plugin host and the stub track management, and every plugin hook call, go to one ordered
// trace. The resource manager and the host are built over the internal seams (rrm::ITrackSource, rrm::IRrmEvents);
// test_interfaces.cpp drives the product forms through the CH02 interfaces.
// Like the run assembler (src/app/run_context.*), the harness closes the looks.csv row of every JOB record at the
// end of the processing that made it, or of the HOOK_LOOK_COMPLETE that its LOOK_END enqueued (CH12 12.5.1):
// ResourceManager::fill_look_row, then IRecordSink::row_close when the spec gives a record sink. With a record
// sink, every record of the resource manager and the plugin host also goes through the product adapter
// (rrm::RrmEventsAdapter) to that sink.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "control/plugin_host/host.hpp"
#include "control/plugin_host/radar_view.hpp"
#include "control/rrm/timeline.hpp"
#include "core/config/plugin_views.hpp"
#include "core/engine.hpp"
#include "core/oracle_access.hpp"
#include "unit/kernel/null_read_view.hpp"

namespace rrmtest {

using sim::JobId;
using sim::Time;
using sim::TrackId;
namespace rrm = sim::control::rrm;
namespace ph = sim::control::plugin_host;
namespace pl = sim::plugin;
using Params = sim::core::config::ConfigParamSet;

struct Row {                      // one record (token of CH08 8.5.2 / CH12 12.3.2), job record or plugin hook call
  std::string token;              // record token, "JOB" for a timeline JOB record, "CALL" for a hook call
  Time t = 0;
  JobId job = 0;
  TrackId track = 0;
  std::int64_t i1 = 0, i2 = 0;
  double f1 = 0;
  std::optional<double> f2;
  std::string reason, tag;        // CALL: tag = "<layer> <hook>"
};

struct JobOut { JobId id; pl::JobState state; rrm::EndCause cause; Time t; };

struct TrackSpec {
  TrackId id = 0;
  Time t_conf = 0;                // HOOK_TRACK_CONFIRMED time (injected, 8.16.1)
  Time period_us = 0;             // harness L1: request_look(PERIODIC, T, k)
  int k = 1;
  std::optional<Time> s_prev;     // start of the last host look (TrackView.t_last_look_us, s_prev of EQ-08-002)
  double range_m = 50000.0;       // position at t = 0: range, bearing and elevation (BE) from the site
  std::int8_t k_decl = 1;
  double weight = 1.0;
  std::string cls = "c1";
  bool init_track = false;        // starts as an INIT track: TRACK_INIT at t_conf, confirmed after host_looks looks
  int host_looks = 1;             // INIT track: host looks before the confirmation (the second and later are CONFIRM)
  double bearing_rad = 0.0;
  std::optional<double> elev_rad; // default: the face tilt (on the face normal)
  sim::Vec<3> vel{};              // ENU m/s, constant
};

// Behaviour of the policy-interface test plug-ins ALG-EXT-TU-v1 (script.pol) and ALG-EXT-TU2-v1 (script.pol2): roles,
// subscription and L2 mode as given here; every hook goes to the trace as "P <hook>" / "P2 <hook>" and then runs the
// function, if any.
struct PolicyScript {
  pl::LayerMask layers = static_cast<pl::LayerMask>(pl::Layer::L1);
  pl::EventMask events = pl::kAllPolicyEvents;
  pl::L2Mode l2_mode = pl::L2Mode::KEY;
  std::function<void(pl::PolicyContext&, const sim::TrackView&)> confirmed;
  std::function<void(pl::PolicyContext&, const pl::JobView&, const sim::LookOutcome*)> look_end;
  std::function<void(pl::PolicyContext&, const pl::JobView&)> discarded;
  std::function<void(pl::PolicyContext&, TrackId, sim::EndReason)> deleted;
  std::function<void(pl::PolicyContext&, std::uint64_t)> frame;
  std::function<void(pl::PolicyContext&, std::uint64_t)> timer;
  std::function<void(pl::PolicyContext&, Time)> idle;
  std::function<void(pl::InitContext&)> init;
};

// Behaviour of the generic test plugins ALG-EXT-TL1-v1 (L1), -TL2-v1 (L2 KEY), -TL2S-v1 (L2 SELECT), -TL3-v1 (L3).
// An empty function gives the default: the 8.16.1 harness L1 (PERIODIC (T, k) at confirmation, completion and
// discard), host-equal keys and selection, no L3 action.
struct PluginScript {
  std::function<void(pl::L1Context&, const sim::TrackView&)> l1_confirmed;
  std::function<void(pl::L1Context&, const sim::LookOutcome&, const pl::JobView&)> l1_complete;
  std::function<void(pl::L1Context&, const pl::JobView&)> l1_discarded;
  std::function<void(pl::L1Context&, std::uint64_t)> l1_timer;
  std::function<void(pl::InitContext&)> l1_init;
  std::function<void(const pl::ParamSet&)> l1_init_params;   // runs after l1_init with the init ParamSet
  std::string l1_variant_after_init;                         // non-empty: the TL1 metadata variant after init
  std::function<void(pl::FinalizeContext&)> l1_finalize;
  std::function<pl::DispatchKey(const pl::ReadContext&, const pl::JobView&, Time)> l2_key;
  std::function<std::optional<JobId>(pl::L2SelectContext&, std::span<const pl::JobView>, Time)> l2_select;
  std::function<void(pl::InitContext&)> l2_init;
  std::function<void(pl::L2Context&, std::uint64_t)> l2_timer;
  std::function<void(pl::L2Context&, Time)> l2_idle;
  std::function<void(pl::L3Context&, const sim::TrackView&)> l3_confirmed;
  std::function<void(pl::L3Context&, const sim::LookOutcome&, const pl::JobView&)> l3_complete;
  std::vector<pl::DecisionKindDecl> l1_decisions;   // metadata of the test L1
  std::vector<pl::CounterDecl> l1_counters;
  PolicyScript pol, pol2;
};

struct RunSpec {
  rrm::RrmConfig rrm;
  ph::HostConfig host;
  std::vector<std::string> plugins{"ALG-EXT-TL1-v1"};
  std::map<std::string, std::shared_ptr<Params>> params;      // per ALG ID
  std::vector<TrackSpec> tracks;
  std::set<JobId> miss_jobs;                                          // looks that end without a detection
  std::map<JobId, sim::EndReason> delete_at_look_end;                 // the track of that look ends at its LOOK_END
  std::map<Time, std::vector<std::pair<TrackId, sim::EndReason>>> tm_ticks;   // TM_TICK deletions
  const sim::core::IOracleAccess* oracle = nullptr;
  PluginScript script;
  // Record side of the product (CH02 2.4.4): when set, the records also go through rrm::RrmEventsAdapter to these.
  sim::core::IRecordSink* bus = nullptr;
  sim::core::IEvalTap* tap = nullptr;          // nullptr: a tap that ignores every call
};

// All permissions of radar_control.policy_may_change, which are also its default.
pl::MayChangeMask all_changes();

// Harness defaults of 8.16.1: t_sw 0, T_min 100 000, t_d 1000, all permissions, init_dwells 1, D_acq 200 000,
// search NONE, WORK-CONSERVING, DEFER-MINREV, ZERO; site at the origin, face north, tilt 15 deg.
RunSpec default_spec(Time t_end);
sim::geo::GeoConfig test_geo();

// Test factories supplied to one harness. The application uses its own registration table.
using PluginTable = std::span<const pl::detail::Registration* const>;
PluginTable registrations();

class Harness final : public sim::core::IEngineHandlers,
                      public sim::core::IEventSink,
                      public rrm::IRrmEvents,
                      public rrm::ITrackSource {
 public:
  explicit Harness(RunSpec spec);
  Harness(RunSpec spec, PluginTable table);
  ~Harness() override;

  void run();   // initial items, init plugins, engine loop, finalize (status OK); RunAbort propagates

  // results
  std::vector<Row> trace;
  std::vector<JobOut> jobs_out;
  std::vector<sim::core::DwellCommand> dwells;   // every DWELL_START command, in order
  std::vector<rrm::Aim> pointing_aims;            // before_pointing aims (TRACK, INIT and CONFIRM looks)
  std::vector<Time> pointing_dwells;              // and the dwell lengths of these looks
  std::vector<Row> counts;                        // timeline/1 COUNT records (plugin index, counter, value)
  // started_look() after every dispatch() call that was not BEAM_BUSY: (time, result, job of the started look or 0)
  struct DispatchObs { Time t; sim::core::DispatchResult r; JobId look; std::size_t cmds; };
  std::vector<DispatchObs> dispatch_log;
  struct LookCols { Time t; rrm::LookColumns c; };
  std::vector<LookCols> look_cols;                // looks.csv columns of the dispatcher, in row-close order
  [[nodiscard]] rrm::ResourceManager& rrm() { return *rrm_; }
  [[nodiscard]] const rrm::ResourceManager& rrm() const { return *rrm_; }
  [[nodiscard]] ph::PluginHost& host() { return *host_; }
  [[nodiscard]] const rrm::JobRecord& job(JobId id) const { return *rrm_->record(id); }
  [[nodiscard]] std::size_t count(std::string_view token) const;
  [[nodiscard]] std::vector<Row> rows(std::string_view token) const;
  [[nodiscard]] std::vector<std::string> trace_at(Time t) const;   // "TOKEN job track ..." lines at time t
  void call(std::string what, TrackId track);                       // plugin hook call into the trace
  [[nodiscard]] const RunSpec& spec() const { return spec_; }
  [[nodiscard]] Time now() const { return now_; }
  [[nodiscard]] std::uint16_t l3_index() const { return l3_index_; }

  // core::IEventSink
  void enqueue(const sim::core::QueueItem& item) override;
  // rrm::IRrmEvents
  void record(const rrm::RrmRecord& r) override;
  void look_columns(const rrm::LookColumns& c) override;
  void job_record(const rrm::JobRecord& j, Time t, rrm::EndCause cause) override;
  void clamp_record(JobId job, Time release_req_us, Time release_us) override;
  void stop_record(pl::StopKind kind, Time start_us, Time end_us) override;
  void reserved_block(std::uint64_t block, Time start_us, Time end_us) override;
  void decision_record(std::uint16_t plugin_index, std::uint16_t decision_kind, Time t) override;
  void before_pointing(TrackId track, Time t0, const sim::PredictResult& pred, const rrm::Aim& aim,
                       Time dwell_us) override;
  void count_record(std::uint16_t plugin_index, std::string_view counter, double value) override;
  void admission(TrackId track, Time t, sim::core::PolicyAction action, std::optional<rrm::AdmissionDetails> details) override;
  // rrm::ITrackSource
  const sim::TrackView* view(TrackId id) const override;
  sim::PredictResult predict_state(TrackId id, Time t) const override;
  sim::PosCovResult predict_pos_cov(TrackId id, Time t) const override;
  sim::Vec<3> accel_estimate(TrackId id, Time t) const override;
  sim::SnrPlan expected_snr_db(TrackId id, std::int8_t waveform, std::int8_t k, Time t) const override;
  double plan_pd(TrackId id, std::int8_t waveform, std::int8_t k, Time t, std::uint8_t basis) const override;
  void terminate_by_policy(TrackId id, sim::core::PolicyAction action, Time now) override;
  // IEngineHandlers
  bool stale(const sim::core::QueueItem& e) const override { return rrm_->stale(e) || host_->stale(e); }
  bool wakes_control(const sim::core::QueueItem& e) const override { return sim::core::wakes_control_class(e.key.cls); }
  void handle(const sim::core::QueueItem& e) override;
  sim::core::DispatchResult dispatch(Time now) override;
  bool idle_hook_due(Time now) override { return rrm_->idle_hook_due(now); }
  void call_idle_hook(Time now) override;
  const sim::core::EngineReadView& read_view() const override { return read_view_; }

 private:
  struct StubTrack {
    sim::TrackView view{};
    sim::Vec<3> p0{}, v{};
    bool live = true;
    int host_looks_done = 0;
  };
  struct LookRow { JobId job; TrackId track; bool after_hook; };   // a JOB record whose looks.csv row is open
  void handle_item(const sim::core::QueueItem& e);
  void look_end(JobId job, Time t);                              // CH02 Algorithm 2.1 LOOK_END step
  void look_end_tracks(const rrm::JobRecord& j, Time t);
  void terminate(TrackId id, sim::EndReason reason, Time t);   // operational deletion path (LOOK_END, TM_TICK)
  void stub_row(rrm::RrmRecord r);                             // a record of the stub track management
  void close_look_rows(Time now);                              // CH12 12.5.1 row time

  RunSpec spec_;
  std::unique_ptr<sim::core::IEvalTap> null_tap_;
  std::unique_ptr<rrm::IRrmEvents> product_;         // rrm::RrmEventsAdapter over spec_.tap and spec_.bus
  std::vector<LookRow> look_rows_;
  bool in_look_end_ = false;
  bool look_hook_enqueued_ = false;                  // the LOOK_END being handled enqueued HOOK_LOOK_COMPLETE
  std::map<TrackId, StubTrack> tracks_;
  std::unique_ptr<sim::core::Engine> engine_;
  std::unique_ptr<rrm::ResourceManager> rrm_;
  std::unique_ptr<ph::HostRadarView> radar_;
  std::unique_ptr<sim::core::IPluginRngFactory> rng_;
  std::unique_ptr<ph::PluginHost> host_;
  kt::NullReadView read_view_{};
  Time now_ = 0;
  std::uint16_t l3_index_ = 0xFFFF;   // plugin index and ALG ID of the L3 plugin, for the stub termination records
  std::string l3_alg_;
};

// The 8.16.1 harness L1 request: request_look(PERIODIC, T, k) with the T and k of the track spec.
void harness_l1_request(pl::L1Context& ctx, TrackId id);

// Test registration table (CH02 2.7a.1 form): ALG-EDF-v1 and the test plugins.
const pl::detail::Registration* registration(std::string_view alg_id);

// Parameter set of ALG-EDF-v1 for one class with the given bands; dwells = track_class.<cls>.dwells.
std::shared_ptr<Params> edf_params(const std::string& cls, std::vector<double> edges, std::vector<std::int64_t> periods,
                                   std::vector<std::int64_t> k, std::int64_t dwells = 1);

}  // namespace rrmtest
