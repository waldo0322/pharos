// SPDX-License-Identifier: MIT
// The resource manager and the plugin host through the CH02 2.4.3 / 2.4.4 interfaces only: a run whose assembler
// holds control::IResourceManager& and control::IPluginHost& and nothing else of this unit, with fakes of the track
// side (control::ITracker, control::ITrackManager) and the record side (core::IEvalTap, core::IRecordSink); the
// events.csv mapping of the adapters; the one ParamSet implementation (core::config::ConfigParamSet) with
// class_dwells; ALG-EDF-v1's K rule through its registration (the cases of tests/unit/services/
// test_plugin_api_members.cpp against the real plug-in).
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <map>
#include <string>
#include <variant>
#include <vector>

#include "control/control_api.hpp"
#include "control/plugin_host/host.hpp"
#include "control/plugin_host/radar_view.hpp"
#include "control/rrm/api_adapters.hpp"
#include "control/rrm/timeline.hpp"
#include "core/config/plugin_views.hpp"
#include "core/engine.hpp"
#include "core/errors.hpp"
#include "core/records/codes.hpp"
#include "harness.hpp"
#include "unit/kernel/null_read_view.hpp"

extern const sim::plugin::detail::Registration sim_reg_edf;   // src/plugins/edf/edf.cpp (sim_plugin_edf)

namespace {

using rrmtest::default_spec;
using sim::JobId;
using sim::Time;
using sim::TrackId;
namespace core = sim::core;
namespace control = sim::control;
namespace rrm = sim::control::rrm;
namespace ph = sim::control::plugin_host;
namespace pl = sim::plugin;
using Params = sim::core::config::ConfigParamSet;

std::string text(const core::Cell& c) {
  struct V {
    std::string operator()(std::monostate) const { return "-"; }
    std::string operator()(std::int64_t v) const { return std::to_string(v); }
    std::string operator()(std::uint64_t v) const { return std::to_string(v) + "u"; }
    std::string operator()(double v) const { return std::to_string(v); }
    std::string operator()(bool v) const { return v ? "true" : "false"; }
    std::string operator()(std::string_view v) const { return std::string(v); }
  };
  return std::visit(V{}, c);
}

std::vector<std::string> texts(std::span<const core::Cell> cells) {
  std::vector<std::string> out;
  for (const core::Cell& c : cells) out.push_back(text(c));
  return out;
}

// ---------------------------------------------------------------------------------------------- record side fakes

class FakeBus final : public core::IRecordSink {
 public:
  struct Warn { std::string w_class; Time t; std::vector<std::string> cells; };
  std::vector<std::vector<std::string>> events;          // events.csv rows, all 17 cells as text
  std::vector<Warn> warns;
  std::map<std::pair<int, std::uint16_t>, int> hashes;   // (stream, rec) -> count
  void hash_record(core::StreamId s, std::span<const std::byte> encoded) override {
    REQUIRE(encoded.size() >= 2);
    const auto rec = static_cast<std::uint16_t>(static_cast<unsigned>(encoded[0]) |
                                                (static_cast<unsigned>(encoded[1]) << 8));
    ++hashes[{static_cast<int>(s), rec}];
  }
  void row(core::FileId f, const core::RowView& r) override {
    CHECK(f == core::file_id::kEvents);
    CHECK(r.file == "events.csv");
    REQUIRE(r.cells.size() == rrm::kEventColumns);
    events.push_back(texts(r.cells));
  }
  void row_part(core::FileId, const core::RowKey&, const core::RowPart&) override { FAIL("no row parts here"); }
  void row_close(core::FileId, const core::RowKey&) override { FAIL("row_close is RunContext's"); }
  void warn(std::string_view w_class, Time t, const core::RowView& args) override {
    REQUIRE(args.cells.size() == rrm::kEventColumns);
    warns.push_back({std::string(w_class), t, texts(args.cells)});
  }
  std::size_t count(std::string_view event) const {
    std::size_t n = 0;
    for (const auto& r : events) n += r[2] == event ? 1 : 0;
    return n;
  }
};

class FakeTap final : public core::IEvalTap {
 public:
  struct Action { TrackId track; Time time; core::PolicyAction kind; };
  std::vector<Action> actions;
  std::vector<core::JobRecordView> jobs;
  int pointing = 0, clamps = 0, stops = 0, blocks = 0, decisions = 0, policy = 0;
  void before_pointing(TrackId, Time, const sim::PredictResult&, const core::DwellAim&) override { ++pointing; }
  void track_record(const core::TrackRecordView&) override { FAIL("track records are track management's"); }
  void before_track_removed(TrackId, Time, core::TerminationReason) override {}
  void job_record(const core::JobRecordView& v) override { jobs.push_back(v); }
  void policy_action(TrackId id, Time t, core::PolicyAction kind) override {
    ++policy;
    actions.push_back({id, t, kind});
  }
  void stop_record(core::StopKind, Time, Time) override { ++stops; }
  void reserved_block(std::uint64_t, Time, Time) override { ++blocks; }
  void clamp_record(JobId, Time, Time) override { ++clamps; }
  void decision_record(std::uint16_t, std::uint16_t, Time) override { ++decisions; }
};

// ---------------------------------------------------------------------------------------------- track side fake

// One confirmed track on the face normal at 50 km, constant position; every look a hit. Track management in the
// sense of CH02 2.4.3: at LOOK_END it hands the outcome to the plugin host through IHookSink.
class FakeTracks final : public control::ITracker, public control::ITrackManager {
 public:
  explicit FakeTracks(const sim::geo::GeoConfig& geo) {
    view_.id = 1;
    view_.status = sim::TrackStatus::CONFIRMED;
    view_.k_decl = 1;
    view_.waveform_decl = 8;
    std::memcpy(view_.cls.id.name, "c1", 2);
    view_.cls.weight = 1.0;
    view_.range_upd_m = 50000.0;
    view_.t_last_look_us = 0;
    p_ = sim::geo::rbe_to_enu(geo.site, sim::geo::Rbe{50000.0, 0.0, geo.site.tilt_rad});
  }
  // ITracker
  sim::PredictResult predict_state(TrackId, Time) const override {
    sim::PredictResult r{};
    r.status = sim::PlanStatus::OK;
    for (int i = 0; i < 3; ++i) r.x_pred.v[i] = p_.v[i];
    r.n_modes = 1;
    r.mu_pred[0] = 1.0;
    return r;
  }
  sim::PosCovResult predict_pos_cov(TrackId, Time) const override { return {}; }
  sim::Vec<3> accel_estimate(TrackId, Time) const override { return {}; }
  sim::SnrPlan expected_snr_db(TrackId, std::int8_t, std::int8_t, Time) const override { return {}; }
  double plan_pd(TrackId, std::int8_t, std::int8_t, Time, std::uint8_t) const override { return 0.9; }
  // ITrackManager
  void connect(control::IHostJobSink& jobs, control::IHookSink& hooks) override {
    jobs_ = &jobs;
    hooks_ = &hooks;
  }
  void on_cue(const sim::core::Cue&, Time) override {}
  void on_track_init(TrackId, Time) override {}
  void on_look_end(const control::LookExec& exec, const sim::core::LookReturn&, Time now) override {
    ++looks;
    last_exec = exec;
    sim::LookOutcome o{};
    o.job_id = exec.job;
    o.track_id = exec.track;
    o.kind = sim::LookKind::TRACK;
    o.t_start_us = exec.t0_us;
    o.t_first_dwell_us = exec.ts_us;
    o.t_end_us = now;
    o.k = static_cast<std::int8_t>(exec.k);
    o.detected = true;
    view_.t_last_look_us = exec.t0_us;
    o.view_after = view_;
    hooks_->hook_look_complete(o, now);
  }
  void on_track_confirm(TrackId, Time) override {}
  void on_job_end(const core::JobRecordView&) override {}
  void on_tm_tick(Time) override {}
  void on_scenario_end(Time t_end) override {
    if (live_) hooks_->hook_track_deleted(1, sim::EndReason::SCENARIO_END, t_end);
  }
  void terminate_by_policy(TrackId, core::PolicyAction, Time) override { FAIL("no L3 plug-in in this run"); }
  const sim::TrackView* view(TrackId id) const override { return (live_ && id == 1) ? &view_ : nullptr; }
  std::span<const TrackId> live_tracks() const override { return {ids_, live_ ? 1u : 0u}; }
  control::InitPhase init_phase(TrackId) const override { return control::InitPhase::ACQUIRE; }

  void confirm(Time t) { hooks_->hook_track_confirmed(view_, t); }
  int looks = 0;
  control::LookExec last_exec{};
  control::IHostJobSink* jobs_ = nullptr;

 private:
  sim::TrackView view_{};
  sim::Vec<3> p_{};
  bool live_ = true;
  TrackId ids_[1] = {1};
  control::IHookSink* hooks_ = nullptr;
};

class FixedRng final : public core::IPluginRngFactory {
 public:
  sim::rng::Stream make(std::uint64_t, std::uint64_t) override {
    FAIL("ALG-EDF-v1 uses no random stream");
    return sim::rng::Stream(0, &slot_);
  }

 private:
  sim::rng::DrawSlot slot_{};
};

// ---------------------------------------------------------------------------------------------- the assembler

// A run assembler that sees this unit only as control::IResourceManager and control::IPluginHost (CH02 2.3.2a,
// Algorithm 2.1), the way src/app/run_context.* will.
class InterfaceRun final : public core::IEngineHandlers, public core::IEventSink {
 public:
  explicit InterfaceRun(FakeTracks& tracks) : tracks_(tracks) {}
  void attach(control::IResourceManager& r, control::IPluginHost& h) {
    rrm_ = &r;
    host_ = &h;
  }
  void run(Time t_end) {
    enqueue(core::make_item(core::EventKind::SCENARIO_END, t_end, 0));
    rrm_->enqueue_initial_items();
    host_->init_all(0);
    tracks_.confirm(2000);
    engine_.run();
    host_->finalize_all(t_end);
  }
  // IEventSink
  void enqueue(const core::QueueItem& item) override { engine_.enqueue(item); }
  // IEngineHandlers
  bool stale(const core::QueueItem& e) const override { return rrm_->stale(e); }
  bool wakes_control(const core::QueueItem& e) const override { return core::wakes_control_class(e.key.cls); }
  void handle(const core::QueueItem& e) override {
    const Time t = e.key.t_us;
    switch (static_cast<core::EventKind>(e.kind)) {
      case core::EventKind::LOOK_END: {
        rrm_->on_look_end_host(e.a, t);
        const control::StartedLook* look = rrm_->started_look();
        REQUIRE(look != nullptr);
        CHECK(look->exec.job == e.a);
        tracks_.on_look_end(look->exec, ret_, t);
        return;
      }
      case core::EventKind::DWELL_START: {
        const control::StartedLook* look = rrm_->started_look();
        REQUIRE(look != nullptr);
        dwell_starts.push_back(look->cmd[e.a].key.start_us);
        CHECK(look->cmd[e.a].key.start_us == t);
        return;
      }
      case core::EventKind::HOOK_LOOK_COMPLETE:
      case core::EventKind::HOOK_TRACK_DELETED:
      case core::EventKind::HOOK_TRACK_CONFIRMED:
      case core::EventKind::HOOK_JOB_DISCARDED:
      case core::EventKind::PLUGIN_TIMER: host_->deliver(e); return;
      case core::EventKind::JOB_RELEASE: rrm_->on_job_release(e.a, e.version, t); return;
      case core::EventKind::JOB_EXPIRE: rrm_->on_job_expire(e.a, e.version, t); return;
      case core::EventKind::SCENARIO_END:
        tracks_.on_scenario_end(t);
        rrm_->on_scenario_end(t);
        return;
      default: FAIL("unexpected queue item kind " << e.kind);
    }
  }
  core::DispatchResult dispatch(Time now) override {
    const core::DispatchResult r = rrm_->dispatch(now);
    if (r == core::DispatchResult::STARTED) {
      if (const control::StartedLook* look = rrm_->started_look()) {
        if (!look->cmd.empty()) begin_looks.push_back(look->exec.ts_us);   // sensor.begin_look(ts, k)
      }
    }
    return r;
  }
  bool idle_hook_due(Time now) override { return rrm_->idle_hook_due(now); }
  void call_idle_hook(Time now) override { host_->on_beam_idle(now); }
  const core::EngineReadView& read_view() const override { return view_; }

  std::vector<Time> begin_looks, dwell_starts;

 private:
  FakeTracks& tracks_;
  control::IResourceManager* rrm_ = nullptr;
  control::IPluginHost* host_ = nullptr;
  core::Engine engine_{core::kEngineLimits, *this, nullptr};
  core::LookReturn ret_{};
  kt::NullReadView view_{};
};

}  // namespace

TEST_CASE("A run through control::IResourceManager and control::IPluginHost only (CH02 2.4.3)", "[rrm][services]") {
  rrm::RrmConfig cfg = default_spec(1100000).rrm;
  FakeTracks tracks(cfg.geo);
  FakeTap tap;
  FakeBus bus;
  InterfaceRun run(tracks);
  const rrm::ThresholdTable thresholds(cfg.pfa, cfg.look_combine, cfg.max_dwells_per_look);
  ph::RadarConstants rc;
  rc.may_change = static_cast<pl::MayChangeMask>(pl::MayChange::K);
  const ph::HostRadarView radar(cfg, thresholds, rc, nullptr);   // member 2, before the tracker and the RRM
  rrm::ResourceManager rm(cfg, run, tracks, tracks, tap, bus);
  Params params(std::vector<std::string>{"c1"});
  params.set_float_array("band_edges_m", {0.0}, "c1");
  params.set_int_array("period_us", {250000}, "c1");
  params.set_int_array("k", {1}, "c1");
  params.set_class_dwells("c1", 1);
  ph::PluginSpec edf;
  edf.reg = &sim_reg_edf;
  edf.params = &params;
  edf.access = &params;
  edf.alg_variant = "STATIC";
  edf.requires_may_change = sim_reg_edf.requires_may_change_of(params);
  std::vector<ph::PluginSpec> specs;
  specs.push_back(edf);
  FixedRng rng;
  ph::PluginHost host(ph::HostConfig{.may_change = rc.may_change}, std::move(specs), rm, tracks, tracks, radar, rng,
                      nullptr, run, tap, bus);
  control::IResourceManager& irm = rm;
  control::IPluginHost& ihost = host;
  irm.connect(ihost, ihost);   // RunContext::wire() (CH02 2.4.6)
  tracks.connect(irm, ihost);
  run.attach(irm, ihost);
  run.run(1100000);

  // EDF: r_1 = s_ref + T = 250 000 (t_last_look_us 0), then PERIODIC every 250 000 us; the look at 1 000 000 is the
  // last that ends before T_end, its successor is left PENDING.
  CHECK(tracks.looks == 4);
  CHECK(run.begin_looks == std::vector<Time>{250000, 500000, 750000, 1000000});
  CHECK(run.dwell_starts == run.begin_looks);   // k = 1, t_sw = 0
  CHECK(tracks.last_exec.kind == pl::JobKind::TRACK);
  CHECK(tracks.last_exec.combine == 1);          // BLAIR-OR, CH12 code
  CHECK(bus.count("JOB_REQUEST") == 5);
  CHECK(bus.count("LOOK_START") == 4);
  CHECK(bus.count("LOOK_END") == 4);
  CHECK(bus.count("JOB_UNSERVED") == 1);
  CHECK(bus.count("HOOK_TRACK_CONFIRMED") == 1);
  CHECK(bus.count("HOOK_LOOK_COMPLETE") == 4);
  CHECK(bus.warns.empty());
  for (const auto& r : bus.events) {
    INFO(r[2]);
    CHECK(r[0] == "-");                          // run: set by the bus
    CHECK(r[5] == "-");                          // target_id: never from control software
    if (r[2].rfind("HOOK_", 0) == 0) {           // queue-event rows of the plug-in host at delivery
      CHECK(r[4] == "PLUGIN");
      CHECK(r[3] == "4");
      continue;
    }
    CHECK(r[4] == "DISPATCHER");                 // source of every other RRM row of this run
    if (r[2] == "JOB_RELEASE") CHECK(r[3] == "7");
    else if (r[2] == "LOOK_END") CHECK(r[3] == "2");
    else CHECK(r[3] == "-");
  }
  // timeline/1: one JOB record per finished or unserved job (rec 2), each with its tap call
  CHECK(bus.hashes[{static_cast<int>(core::StreamId::TIMELINE), 2}] == 5);
  REQUIRE(tap.jobs.size() == 5);
  CHECK(tap.jobs[0].job_id == 1);
  CHECK(tap.jobs[0].state == pl::JobState::DONE);
  CHECK(tap.jobs[0].end_cause == core::records::JobEndCause::NONE);
  CHECK(tap.jobs[0].start_us == 250000);
  CHECK(tap.jobs[0].waveform[0] == 8);
  CHECK(tap.jobs[0].waveform[1] == 0);
  CHECK(tap.jobs[4].state == pl::JobState::PENDING);
  CHECK(tap.jobs[4].end_cause == core::records::JobEndCause::SCENARIO_END);
  CHECK(tap.jobs[4].t_state_us == 1100000);
  CHECK(tap.pointing == 4);
  // read services of the interfaces: the job table without masking, the plug-in view of the timeline
  const std::optional<pl::JobView> j1 = irm.job(1);
  REQUIRE(j1.has_value());
  CHECK(j1->track == 1);
  CHECK(j1->state == pl::JobState::DONE);
  CHECK_FALSE(irm.job(99).has_value());
  const std::span<const pl::JobView> left = irm.host_jobs();
  REQUIRE(left.size() == 1);
  CHECK(left[0].id == 5);
  CHECK(irm.running_look_track() == 0);
  CHECK(ihost.timeline().unstarted_jobs().size() == 1);
  CHECK(ihost.timeline().unstarted_jobs().size() == 1);   // outside a plug-in call: one reused buffer
  CHECK(ihost.counter_sums().empty());
  CHECK(ihost.timeline().deleted_tracks().size() == 1);   // the visible track that ended with SCENARIO_END
  CHECK(ihost.timeline().deleted_tracks()[0].reason == sim::EndReason::SCENARIO_END);
}

TEST_CASE("events.csv cells of the resource manager's records (CH12 12.3.2, 12.3.3)", "[rrm][services]") {
  using V = std::vector<std::string>;
  // JOB_RELEASE of a SEARCH job: queue class 7, no track
  rrm::RrmRecord r{.token = "JOB_RELEASE", .t_us = 7000, .job_id = 12, .track_id = 0, .i1 = 1007000, .i2 = 1,
                   .tag = "SEARCH"};
  CHECK(texts(rrm::event_cells(r)) ==
        V{"-", "7000", "JOB_RELEASE", "7", "DISPATCHER", "-", "-", "12u", "-", "-", "-", "1007000", "1", "-", "-", "-",
          "SEARCH"});
  // JOB_REQUEST, JOB_UPDATE and LOOK_START: f1 = length of a dwell; f2 = the range it was chosen for, if any
  r = {.token = "JOB_UPDATE", .t_us = 3, .job_id = 4, .track_id = 2, .i1 = 100, .i2 = 200, .f1 = 1500.0,
       .f2 = 150000.5};
  const auto chosen = texts(rrm::event_cells(r));
  CHECK(chosen[13] == std::to_string(1500.0));
  CHECK(chosen[14] == std::to_string(150000.5));
  r.f2 = std::nullopt;
  const auto kept = texts(rrm::event_cells(r));
  CHECK(kept[13] == std::to_string(1500.0));
  CHECK(kept[14] == "-");
  // PLUGIN_ERROR: code E-PLG, plugin index 0 is a value
  r = {.token = "PLUGIN_ERROR", .t_us = 5, .i1 = 0, .reason = "ERR_NO_TRACK", .tag = "on_timer:request_look"};
  CHECK(texts(rrm::event_cells(r)) == V{"-", "5", "PLUGIN_ERROR", "-", "PLUGIN", "-", "-", "-", "-", "ERR_NO_TRACK",
                                        "E-PLG", "0", "-", "-", "-", "-", "on_timer:request_look"});
  // PLUGIN_COUNT: i1, f1, tag only (the counter index is not a column)
  r = {.token = "PLUGIN_COUNT", .t_us = 9, .i1 = 1, .i2 = 3, .f1 = 2.5, .tag = "c1"};
  const auto pc = texts(rrm::event_cells(r));
  CHECK(pc[11] == "1");
  CHECK(pc[12] == "-");
  CHECK(pc[13] == std::to_string(2.5));
  // a warning: the warn() arguments (core::records::WarnArgs); the bus sets run, t_us, event and code, so t_us and
  // event hold the builder's placeholders
  r = {.token = "W-POINTRMIN", .t_us = 1000, .job_id = 3, .track_id = 2, .i1 = 200000, .tag = "MDL-RRM-POINTING-v1"};
  CHECK(rrm::is_warning("W-POINTRMIN"));
  CHECK_FALSE(rrm::is_warning("LOOK_START"));
  CHECK(texts(rrm::event_cells(r)) == V{"-", "0", "WARNING", "-", "DISPATCHER", "-", "2", "3u", "-", "-", "-", "200000",
                                        "-", "-", "-", "-", "MDL-RRM-POINTING-v1"});
  // W-PLG: the name of the status in reason and its number in i2
  r = {.token = "W-PLG", .t_us = 1000, .i1 = 0, .i2 = 4, .reason = "ERR_OUT_OF_RANGE", .tag = "on_timer:request_look"};
  CHECK(rrm::is_warning("W-PLG"));
  CHECK(texts(rrm::event_cells(r)) == V{"-", "0", "WARNING", "-", "PLUGIN", "-", "-", "-", "-", "ERR_OUT_OF_RANGE", "-",
                                        "0", "4", "-", "-", "-", "on_timer:request_look"});
  // queue-event rows of the plug-in host and the search manager (CH12 12.3.2): class 4 and 6
  r = {.token = "HOOK_TRACK_DELETED", .t_us = 40, .job_id = 9, .track_id = 5, .reason = "COVERAGE_EXIT"};
  CHECK(texts(rrm::event_cells(r)) == V{"-", "40", "HOOK_TRACK_DELETED", "4", "PLUGIN", "-", "5", "-", "-",
                                        "COVERAGE_EXIT", "-", "-", "-", "-", "-", "-", "-"});
  r = {.token = "FRAME_BOUNDARY", .t_us = 7, .i1 = 3};
  CHECK(texts(rrm::event_cells(r)) == V{"-", "7", "FRAME_BOUNDARY", "6", "SEARCH_MGR", "-", "-", "-", "-", "-", "-",
                                        "3", "-", "-", "-", "-", "-"});
  // a token this unit does not make is an internal error
  r = {.token = "TRACK_DELETE", .t_us = 1};
  CHECK_THROWS_AS(rrm::event_cells(r), sim::core::RunAbort);
}

TEST_CASE("ConfigParamSet filled value by value: the one ParamSet implementation", "[rrm][services]") {
  Params p(std::vector<std::string>{"fighter", "aircraft"});
  p.set_int("a", 7);
  p.set_bool_array("flags", {true, false, true}, "aircraft");
  p.set_string_array("names", {"x", "y"});
  p.set_class_dwells("aircraft", 2);
  CHECK(p.class_names().size() == 2);
  CHECK(p.class_names()[0] == "aircraft");   // ascending byte order (CH02 2.7.2)
  CHECK(p.get_int("a") == 7);
  CHECK(p.has("flags", "aircraft"));
  CHECK_FALSE(p.has("flags"));
  CHECK(p.get_bool_array("flags", "aircraft").size() == 3);
  CHECK(p.get_string_array("names")[1] == "y");
  CHECK_FALSE(p.violated());
  CHECK(p.class_dwells("aircraft") == 2);
  CHECK_FALSE(p.violated());
  CHECK(p.class_dwells("fighter") == 0);      // a class of the run without dwells
  CHECK(p.violated());
  p.clear();
  CHECK(p.class_dwells("transport") == 0);    // not a class of the run: PARAM_ACCESS
  CHECK(p.violated());
  p.clear();
  CHECK(p.get_float("a") == 0.0);             // another type
  CHECK(p.violated());
}

TEST_CASE("ALG-EDF-v1 requires_may_change_of with class_dwells (CH09 9.1.3)", "[rrm][edf][services]") {
  const auto k = static_cast<pl::MayChangeMask>(pl::MayChange::K);
  struct Cls { std::string name; std::int64_t dwells; std::vector<std::int64_t> band_k; };
  auto set_of = [](const std::vector<Cls>& classes) {
    std::vector<std::string> names;
    for (const Cls& c : classes) names.push_back(c.name);
    Params p(names);
    for (const Cls& c : classes) {
      p.set_int_array("k", c.band_k, c.name);
      p.set_class_dwells(c.name, c.dwells);
    }
    return p;
  };
  // every band k equals the class dwells: no permission needed
  {
    const Params p = set_of({{"aircraft", 1, {1, 1, 1}}, {"fighter", 2, {2, 2}}});
    CHECK(sim_reg_edf.requires_may_change_of(p) == 0);
    CHECK_FALSE(p.violated());
  }
  // one band differs: K, also when all bands of the class are equal among themselves
  CHECK(sim_reg_edf.requires_may_change_of(set_of({{"aircraft", 1, {1, 2, 1}}})) == k);
  CHECK(sim_reg_edf.requires_may_change_of(set_of({{"aircraft", 1, {3, 3, 3}}})) == k);
  // registry-default parameter set (no track class): 0 (CH02 2.7a.2 self-check 6)
  CHECK(sim_reg_edf.requires_may_change_of(Params{}) == 0);
  // init sets the same value into the metadata (CH08 8.6.3)
  const Params p = set_of({{"aircraft", 1, {3, 3, 3}}});
  CHECK(sim_reg_edf.requires_may_change_of(p) == k);
}

TEST_CASE("Admission forwards each track, time and action to the eval tap", "[rrm][admission]") {
  FakeBus bus;
  FakeTap tap;
  rrm::RrmEventsAdapter adapter(tap, bus);
  adapter.admission(17, 1234, core::PolicyAction::DEFER);
  adapter.admission(29, 5678, core::PolicyAction::ADMIT);
  REQUIRE(tap.actions.size() == 2);
  CHECK(tap.actions[0].track == 17);
  CHECK(tap.actions[0].time == 1234);
  CHECK(tap.actions[0].kind == core::PolicyAction::DEFER);
  CHECK(tap.actions[1].track == 29);
  CHECK(tap.actions[1].time == 5678);
  CHECK(tap.actions[1].kind == core::PolicyAction::ADMIT);
}
