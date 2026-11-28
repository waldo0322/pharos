// SPDX-License-Identifier: MIT
// TrackManagement through the CH02 2.4.3 / 2.4.4 interfaces only (ITrackManager, ITracker, IPredictService), with
// recording test doubles of IEventSink, IEvalTap, IRecordSink, IHostJobSink, IHookSink and plugin::RadarView: the
// queue items, the track/1 records (CH12 12.8.3) at the times of CH12 12.8.4, the events.csv rows of CH12 12.3.2, the
// evaluator notifications and the termination order of CH07 7.10.3.
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo.hpp>
#include <pharos/plugin_api.hpp>

#include "control/control_api.hpp"
#include "control/trackmgmt/track_management.hpp"
#include "core/errors.hpp"
#include "core/event_queue.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/services.hpp"
#include "tracker_test_util.hpp"

using namespace sim;
using namespace sim::control;

namespace {

using Log = std::vector<std::string>;

// --- test doubles ----------------------------------------------------------------------------------------------------

using Radar = tt::FakeRadarView;

struct Events final : core::IEventSink {
  std::vector<core::QueueItem> items;
  void enqueue(const core::QueueItem& item) override { items.push_back(item); }
};

struct Tap final : core::IEvalTap {
  Log& log;
  std::vector<core::TrackRecordView> views;
  std::vector<std::vector<DetectionId>> det_ids;
  explicit Tap(Log& l) : log(l) {}
  void before_pointing(TrackId, Time, const PredictResult&, const core::DwellAim&) override { log.push_back("tap.before_pointing"); }
  void track_record(const core::TrackRecordView& v) override {
    views.push_back(v);
    det_ids.emplace_back(v.det_ids.begin(), v.det_ids.end());
    views.back().det_ids = {};
    log.push_back("tap.track_record " + std::to_string(static_cast<int>(v.kind)));
  }
  void before_track_removed(TrackId id, Time, core::TerminationReason r) override {
    log.push_back("tap.before_track_removed " + std::to_string(id) + " " + std::to_string(static_cast<int>(r)));
  }
  void job_record(const core::JobRecordView&) override { log.push_back("tap.job_record"); }
  void policy_action(TrackId id, Time, core::PolicyAction a) override {
    log.push_back("tap.policy_action " + std::to_string(id) + " " + std::to_string(static_cast<int>(a)));
  }
  void stop_record(core::StopKind, Time, Time) override {}
  void reserved_block(std::uint64_t, Time, Time) override {}
  void clamp_record(JobId, Time, Time) override {}
  void decision_record(std::uint16_t, std::uint16_t, Time) override {}
};

struct Row {
  std::string event;
  std::vector<core::Cell> cells;   // string_view cells point to static tokens or the configuration
  [[nodiscard]] const core::Cell& col(int no) const { return cells.at(static_cast<std::size_t>(no - 1)); }
  [[nodiscard]] bool missing(int no) const { return std::holds_alternative<std::monostate>(col(no)); }
  [[nodiscard]] std::int64_t i(int no) const { return std::get<std::int64_t>(col(no)); }
  [[nodiscard]] std::uint64_t u(int no) const { return std::get<std::uint64_t>(col(no)); }
  [[nodiscard]] double f(int no) const { return std::get<double>(col(no)); }
  [[nodiscard]] std::string s(int no) const { return std::string(std::get<std::string_view>(col(no))); }
};
// events.csv column numbers (CH12 12.3.3).
constexpr int kTUs = 2, kQclass = 4, kSource = 5, kTarget = 6, kTrack = 7, kJob = 8, kDet = 9, kReason = 10, kI1 = 12,
              kI2 = 13, kF1 = 14, kF2 = 15, kF3 = 16, kTag = 17;

struct Hash {
  core::StreamId stream;
  std::uint16_t rec;
  std::size_t size;
};

struct Bus final : core::IRecordSink {
  Log& log;
  std::vector<Hash> hashes;
  std::vector<Row> rows;
  std::vector<Row> warns;
  explicit Bus(Log& l) : log(l) {}
  void hash_record(core::StreamId s, std::span<const std::byte> e) override {
    const auto rec = static_cast<std::uint16_t>(std::to_integer<unsigned>(e[0]) | (std::to_integer<unsigned>(e[1]) << 8));
    hashes.push_back(Hash{s, rec, e.size()});
    log.push_back("bus.hash " + std::to_string(rec));
  }
  void row(core::FileId f, const core::RowView& r) override {
    REQUIRE(f == core::file_id::kEvents);
    rows.push_back(Row{std::string(std::get<std::string_view>(r.cells[2])), {r.cells.begin(), r.cells.end()}});
    log.push_back("bus.row " + rows.back().event);
  }
  void row_part(core::FileId, const core::RowKey&, const core::RowPart&) override { log.push_back("bus.row_part"); }
  void row_close(core::FileId, const core::RowKey&) override { log.push_back("bus.row_close"); }
  void warn(std::string_view w, Time, const core::RowView& args) override {
    warns.push_back(Row{std::string(w), {args.cells.begin(), args.cells.end()}});
    log.push_back("bus.warn " + std::string(w));
  }
  [[nodiscard]] std::vector<Row> rows_of(std::string_view event) const {
    std::vector<Row> v;
    for (const Row& r : rows)
      if (r.event == event) v.push_back(r);
    return v;
  }
  [[nodiscard]] std::size_t count(std::uint16_t rec) const {
    std::size_t n = 0;
    for (const Hash& h : hashes) n += (h.stream == core::StreamId::TRACK && h.rec == rec) ? 1u : 0u;
    return n;
  }
};

struct Jobs final : IHostJobSink {
  Log& log;
  TrackId running = 0;
  JobId next = 500;
  explicit Jobs(Log& l) : log(l) {}
  JobId request_host_look(TrackId id, plugin::JobKind k, Time) override {
    log.push_back("jobs.request " + std::to_string(id) + " " + std::to_string(static_cast<int>(k)));
    return next++;
  }
  void cancel_jobs_of_track(TrackId id, Time) override { log.push_back("jobs.cancel " + std::to_string(id)); }
  TrackId running_look_track() const override { return running; }
};

struct Hooks final : IHookSink {
  Log& log;
  explicit Hooks(Log& l) : log(l) {}
  void hook_look_complete(const LookOutcome& o, Time) override {
    log.push_back("hooks.look_complete " + std::to_string(o.job_id));
  }
  void hook_track_deleted(TrackId id, EndReason r, Time) override {
    log.push_back("hooks.track_deleted " + std::to_string(id) + " " + std::to_string(static_cast<int>(r)));
  }
  void hook_track_confirmed(const TrackView& v, Time) override {
    log.push_back("hooks.track_confirmed " + std::to_string(v.id) + " " + std::to_string(static_cast<int>(v.status)));
  }
  void hook_job_discarded(const plugin::JobView&, Time) override { log.push_back("hooks.job_discarded"); }
};

// --- a small driver over the interfaces ---------------------------------------------------------------------------

ClassId aircraft() {
  ClassId c{};
  std::memcpy(c.name, "aircraft", 9);
  return c;
}

struct Target {
  Vec<3> p0;
  Vec<3> v;
  [[nodiscard]] Vec<3> at(Time t) const {
    const double s = to_seconds(t);
    return Vec<3>{{p0.v[0] + v.v[0] * s, p0.v[1] + v.v[1] * s, p0.v[2] + v.v[2] * s}};
  }
};
const Target kT1{Vec<3>{{0.0, 80000.0, 5000.0}}, Vec<3>{{250.0, 0.0, 0.0}}};
const Target kT2{Vec<3>{{40000.0, 60000.0, 4000.0}}, Vec<3>{{-150.0, 100.0, 0.0}}};

struct Rig {
  Log log;
  Radar radar;
  TrackerConfig cfg = make_cfg();
  std::vector<ClassParams> classes = make_classes();
  Events events;
  Tap tap{log};
  Bus bus{log};
  Jobs jobs{log};
  Hooks hooks{log};
  TrackManagement impl{cfg, radar, classes, events, tap, bus};
  ITrackManager& tm = impl;
  ITracker& tr = impl;
  core::IPredictService& ps = impl;
  DetectionId next_det = 1;
  JobId next_job = 100;

  static TrackerConfig make_cfg() {
    TrackerConfig c = tt::two_look_init();
    c.l3_plugin_index = 2;
    c.l3_alg_id = "ALG-TEST-v1";
    return c;
  }
  static std::vector<ClassParams> make_classes() {
    ClassParams a{};
    a.id = aircraft();
    return {a};
  }
  core::Cue cue(const Target& tg, Time t, std::uint32_t id) const {
    const geo::Rbe z = geo::enu_to_rbe(radar.geo().site, tg.at(t));
    core::Cue q{};
    q.cue_id = id;
    q.t_us = t;
    q.range_m = z.range_m;
    q.bearing_rad = z.b_rad + 0.004;
    q.elevation_rad = z.e_rad - 0.003;
    q.search_waveform = 8;
    q.class_id = aircraft();
    return q;
  }
  core::Detection det(const Target& tg, Time t, int bin) {
    const geo::Rbe z = geo::enu_to_rbe(radar.geo().site, tg.at(t));
    core::Detection d{};
    d.id = next_det++;
    d.bin = bin;
    d.k_int = 1;
    d.range_m = z.range_m;
    d.snr_lin = 50.0;
    d.b_rad = z.b_rad;
    d.e_rad = z.e_rad;
    d.sigma_b_rad = 1.5e-3;
    d.sigma_e_rad = 1.5e-3;
    d.sigma_r_m = 90.0 / std::sqrt(12.0);
    d.t_meas_us = t;
    d.angle_src = core::AngleSource::MONOPULSE;
    return d;
  }
  // One own look of track id at t0 (t_s = t0 + 300 us, one dwell of 1 ms); `hit` puts one detection on tg in it.
  JobId look(TrackId id, plugin::JobKind kind, Time t0, const Target& tg, bool hit) {
    LookExec L{};
    L.job = next_job++;
    L.kind = kind;
    L.track = id;
    L.t0_us = t0;
    L.ts_us = t0 + 300;
    L.k = 1;
    L.threshold_lin = -std::log(1e-6);
    L.combine = 1;
    const PosCovResult pc = tr.predict_pos_cov(id, L.ts_us);
    L.waveform[0] = 8;
    L.r_hat_m[0] = pc.r_m;
    L.b_hat_rad[0] = pc.b_rad;
    L.e_hat_rad[0] = pc.e_rad;
    core::LookReturn ret{};
    ret.look_start_us = L.ts_us;
    ret.k = 1;
    ret.dwells[0].key = DwellKey{L.ts_us, 0};
    ret.dwells[0].executed = true;
    if (hit) ret.dwells[0].det.push_back(det(tg, L.ts_us, 10));
    tm.on_look_end(L, ret, L.ts_us + 1000);
    return L.job;
  }
  // Cue, TRACK_INIT item, two INIT looks, TRACK_CONFIRM item: a CONFIRMED track.
  TrackId confirmed(const Target& tg, Time t_cue, std::uint32_t cue_id) {
    tm.on_cue(cue(tg, t_cue, cue_id), t_cue);
    const TrackId id = tm.live_tracks().back();
    tm.on_track_init(id, t_cue);
    look(id, plugin::JobKind::INIT, t_cue, tg, true);
    look(id, plugin::JobKind::INIT, t_cue + 100000, tg, true);
    tm.on_track_confirm(id, t_cue + 100000 + 1300);
    return id;
  }
  [[nodiscard]] std::size_t find(std::string_view entry, std::size_t from = 0) const {
    for (std::size_t i = from; i < log.size(); ++i)
      if (log[i] == entry) return i;
    return log.size();
  }
};

}  // namespace

TEST_CASE("TrackManagement: cue, TRACK_INIT, ACQUIRE and confirmation through the interfaces", "[tracker][management]") {
  Rig r;
  r.tm.connect(r.jobs, r.hooks);
  r.tm.on_cue(r.cue(kT1, 1000000, 7), 1000000);
  REQUIRE(r.tm.live_tracks().size() == 1);
  const TrackId id = r.tm.live_tracks()[0];
  CHECK(r.tm.init_phase(id) == InitPhase::ACQUIRE);
  // CUE: the TRACK_INIT item only (CH03 3.2.2); the record, the row and the notification wait for that item.
  REQUIRE(r.events.items.size() == 1);
  CHECK(r.events.items[0].kind == static_cast<std::uint16_t>(core::EventKind::TRACK_INIT));
  CHECK(r.events.items[0].key.t_us == 1000000);
  CHECK(core::target_of(r.events.items[0].key) == id);
  CHECK(r.bus.hashes.empty());
  CHECK(r.bus.rows.empty());
  CHECK(r.tap.views.empty());
  // TRACK_INIT item: events.csv row, track/1 INIT (24 bytes), IEvalTap::track_record(TRACK_INIT), in this order.
  r.tm.on_track_init(id, 1000000);
  REQUIRE(r.bus.rows.size() == 1);
  const Row& init = r.bus.rows[0];
  CHECK(init.event == "TRACK_INIT");
  CHECK(init.i(kTUs) == 1000000);
  CHECK(init.i(kQclass) == 5);
  CHECK(init.s(kSource) == "TRACK_MGMT");
  CHECK(init.missing(kTarget));
  CHECK(init.i(kTrack) == static_cast<std::int64_t>(id));
  CHECK(init.s(kReason) == "CUE");
  CHECK(init.i(kI1) == 7);
  CHECK(init.missing(kDet));
  REQUIRE(r.bus.hashes.size() == 1);
  CHECK(r.bus.hashes[0].stream == core::StreamId::TRACK);
  CHECK(r.bus.hashes[0].rec == 1);
  CHECK(r.bus.hashes[0].size == 24);
  REQUIRE(r.tap.views.size() == 1);
  CHECK(r.tap.views[0].kind == core::TrackRecordKind::TRACK_INIT);
  CHECK(r.tap.views[0].cause == core::records::InitCause::CUE);
  CHECK(r.tap.views[0].source_id == 7);
  CHECK(r.find("bus.row TRACK_INIT") < r.find("tap.track_record 1"));
  // First INIT look: an ACQUIRE fix (TRACK_UPDATE row with i2 empty, no track/1 UPDATE), the next INIT look requested.
  r.look(id, plugin::JobKind::INIT, 1000000, kT1, true);
  const std::vector<Row> fix = r.bus.rows_of("TRACK_UPDATE");
  REQUIRE(fix.size() == 1);
  CHECK(fix[0].s(kSource) == "TRACKER");
  CHECK(fix[0].i(kI1) == 0);
  CHECK(fix[0].missing(kI2));
  CHECK(fix[0].u(kDet) == 1);
  CHECK(r.bus.count(2) == 0);
  CHECK(r.find("jobs.request " + std::to_string(id) + " 2") < r.log.size());
  REQUIRE(r.tap.views.size() == 2);
  CHECK(r.tap.views[1].kind == core::TrackRecordKind::TRACK_UPDATE);
  CHECK(r.tap.det_ids[1] == std::vector<DetectionId>{1});
  CHECK(r.bus.count(3) == 0);   // a hit: no MISS
  // Second INIT look: IMM_INITIALISE (track/1 INIT_STATE, 230 bytes), CONFIRM (IMMEDIATE): the evaluator's
  // TRACK_CONFIRM inside the LOOK_END and the TRACK_CONFIRM item, no CONFIRM record yet.
  const std::size_t hashes0 = r.bus.hashes.size();
  r.look(id, plugin::JobKind::INIT, 1100000, kT1, true);
  CHECK(r.bus.count(6) == 1);
  CHECK(r.bus.count(4) == 0);
  REQUIRE(r.bus.hashes.size() > hashes0);
  bool init_state_230 = false;
  for (const Hash& h : r.bus.hashes) init_state_230 = init_state_230 || (h.rec == 6 && h.size == 230);
  CHECK(init_state_230);
  CHECK(r.tap.views.back().kind == core::TrackRecordKind::TRACK_CONFIRM);
  REQUIRE(r.events.items.size() == 2);
  CHECK(r.events.items[1].kind == static_cast<std::uint16_t>(core::EventKind::TRACK_CONFIRM));
  CHECK(r.events.items[1].key.t_us == 1101300);
  CHECK(r.bus.rows_of("TRACK_CONFIRM").empty());
  // TRACK_CONFIRM item: track/1 CONFIRM (22 bytes) and the row, then HOOK_TRACK_CONFIRMED.
  r.tm.on_track_confirm(id, 1101300);
  const std::vector<Row> conf = r.bus.rows_of("TRACK_CONFIRM");
  REQUIRE(conf.size() == 1);
  CHECK(conf[0].f(kF1) == 1.0 - 1e-12);
  CHECK(conf[0].s(kTag) == "IMMEDIATE");
  CHECK(conf[0].i(kQclass) == 5);
  CHECK(r.bus.count(4) == 1);
  CHECK(r.bus.hashes.back().size == 22);
  CHECK(r.log.back() == "hooks.track_confirmed " + std::to_string(id) + " 1");
  CHECK(r.find("bus.row TRACK_CONFIRM") < r.find("hooks.track_confirmed " + std::to_string(id) + " 1"));
  REQUIRE(r.tm.view(id) != nullptr);
  CHECK(r.tm.view(id)->status == TrackStatus::CONFIRMED);
  CHECK(!r.tm.view(id)->pending.has_value());
}

TEST_CASE("TrackManagement: track looks, records, the TM_TICK skip and the termination order", "[tracker][management]") {
  Rig r;
  r.cfg.delete_rule = DeleteRule::NO_UPDATE;   // a deletion at a known TM_TICK
  r.cfg.no_update_s = 5.0;
  r.cfg.covguard = false;
  r.tm.connect(r.jobs, r.hooks);
  const TrackId a = r.confirmed(kT1, 1000000, 0);
  const TrackId b = r.confirmed(kT2, 1500000, 1);
  // A detecting TRACK look: track/1 UPDATE (257 + 8 n_modes bytes), a TRACK_UPDATE row with t_post, the evaluator
  // notification with the detection list, PDEST_UPDATE, HOOK_LOOK_COMPLETE.
  const std::size_t rows0 = r.bus.rows.size();
  const JobId j1 = r.look(a, plugin::JobKind::TRACK, 3000000, kT1, true);
  CHECK(r.bus.hashes.back().rec == 2);
  CHECK(r.bus.hashes.back().size == 257 + 8 * 2);
  std::vector<Row> upd;
  for (std::size_t i = rows0; i < r.bus.rows.size(); ++i)
    if (r.bus.rows[i].event == "TRACK_UPDATE") upd.push_back(r.bus.rows[i]);
  REQUIRE(upd.size() == 1);
  CHECK(upd[0].i(kTrack) == static_cast<std::int64_t>(a));
  CHECK(upd[0].i(kI1) == 0);
  CHECK(upd[0].i(kI2) == 3000300);
  CHECK(upd[0].i(kTUs) == 3001300);
  CHECK(std::isfinite(upd[0].f(kF1)));
  CHECK(r.tap.views.back().kind == core::TrackRecordKind::TRACK_UPDATE);
  CHECK(r.tap.views.back().t_post_us == 3000300);
  CHECK(r.tap.views.back().proc_us == 3001300);
  CHECK(r.tap.det_ids.back().size() == 1);
  const std::vector<Row> pd = r.bus.rows_of("PDEST_UPDATE");
  REQUIRE(!pd.empty());
  CHECK(pd.back().s(kSource) == "TRACK_MGMT");
  CHECK(pd.back().i(kTrack) == static_cast<std::int64_t>(a));
  // HOOK_LOOK_COMPLETE, then the detections.csv part of the look's detection at the end of on_look_end.
  const std::size_t i_look_hook = r.find("hooks.look_complete " + std::to_string(j1));
  REQUIRE(i_look_hook + 1 < r.log.size());
  CHECK(r.log[i_look_hook + 1] == "bus.row_part");
  CHECK(i_look_hook + 2 == r.log.size());
  // A missing TRACK look: track/1 MISS (43 bytes).
  r.look(a, plugin::JobKind::TRACK, 4000000, kT1, false);
  bool miss = false;
  for (const Hash& h : r.bus.hashes) miss = miss || (h.rec == 3 && h.size == 43);
  CHECK(miss);
  // IPredictService and ITracker on a live track.
  REQUIRE(r.ps.predict(a, 4500000).has_value());
  CHECK(r.ps.predict(a, 4500000)->status == PlanStatus::OK);
  CHECK(r.ps.accel(a, 4500000).has_value());
  CHECK(!r.ps.predict(99, 4500000).has_value());
  CHECK(r.tr.predict_state(99, 4500000).status == PlanStatus::NO_TRACK);
  CHECK(r.tr.expected_snr_db(a, 8, 1, 4500000).status == PlanStatus::OK);
  CHECK(std::isfinite(r.tr.plan_pd(a, 8, 1, 4500000, 1)));
  // TM_TICK at 9 s: both tracks are past T_nu = 5 s; the track whose look runs is skipped (IHostJobSink::
  // running_look_track).
  r.jobs.running = a;
  r.tm.on_tm_tick(9000000);
  CHECK(r.tm.view(a) != nullptr);
  CHECK(r.tm.view(b) == nullptr);
  // Termination of b by NO_UPDATE: steps (2) - (5) of 7.10.3.
  const std::string sb = std::to_string(b);
  const std::size_t i_removed = r.find("tap.before_track_removed " + sb + " 4");
  const std::size_t i_row = r.find("bus.row TRACK_DELETE", i_removed);
  const std::size_t i_end = r.find("bus.hash 5", i_row);
  const std::size_t i_cancel = r.find("jobs.cancel " + sb, i_end);
  const std::size_t i_hook = r.find("hooks.track_deleted " + sb + " 4", i_cancel);
  CHECK(i_hook < r.log.size());
  const Row del_b = r.bus.rows_of("TRACK_DELETE").back();
  CHECK(del_b.s(kReason) == "NO_UPDATE");
  CHECK(del_b.i(kTUs) == 9000000);
  CHECK(del_b.missing(kTag));
  CHECK(del_b.missing(kQclass));
  CHECK(std::isfinite(del_b.f(kF1)));
  CHECK(std::isfinite(del_b.f(kF2)));
  CHECK(std::isfinite(del_b.f(kF3)));
  // L3 drop of a: (1) policy_action, (2) before_track_removed, (3) TRACK_DELETE with the ALG ID, track/1 END (16 bytes),
  // TRACK_SHED with the plug-in index, (4) job cancellation, (5) the hook; then the two tracks.csv parts.
  r.jobs.running = 0;
  const std::size_t log0 = r.log.size();
  r.tm.terminate_by_policy(a, core::PolicyAction::SHED, 9500000);
  const std::string sa = std::to_string(a);
  const std::vector<std::string> expect = {"tap.policy_action " + sa + " 1",
                                           "tap.before_track_removed " + sa + " 7",
                                           "bus.row TRACK_DELETE",
                                           "bus.hash 5",
                                           "bus.row TRACK_SHED",
                                           "jobs.cancel " + sa,
                                           "hooks.track_deleted " + sa + " 7",
                                           "bus.row_part",
                                           "bus.row_part"};
  CHECK(std::vector<std::string>(r.log.begin() + static_cast<std::ptrdiff_t>(log0), r.log.end()) == expect);
  CHECK(r.bus.hashes.back().size == 16);
  const Row del_a = r.bus.rows_of("TRACK_DELETE").back();
  CHECK(del_a.s(kReason) == "SHED");
  CHECK(del_a.s(kTag) == "ALG-TEST-v1");
  CHECK(del_a.i(kI1) == 1);   // one consecutive miss
  CHECK(del_a.s(kSource) == "TRACK_MGMT");
  const Row shed = r.bus.rows_of("TRACK_SHED").back();
  CHECK(shed.s(kSource) == "PLUGIN");
  CHECK(shed.i(kI1) == 2);
  CHECK(shed.i(kTrack) == static_cast<std::int64_t>(a));
  CHECK(r.tm.live_tracks().empty());
  CHECK(!r.ps.predict(a, 9500000).has_value());
}

TEST_CASE("TrackManagement: SCENARIO_END ends every live track without steps (2), (4), (5)", "[tracker][management]") {
  Rig r;
  r.tm.connect(r.jobs, r.hooks);
  const TrackId a = r.confirmed(kT1, 1000000, 0);
  r.tm.on_cue(r.cue(kT2, 1200000, 1), 1200000);   // an INIT track as well
  const TrackId b = r.tm.live_tracks().back();
  const std::size_t log0 = r.log.size();
  r.tm.on_scenario_end(9000000);
  CHECK(r.tm.live_tracks().empty());
  const std::vector<std::string> expect = {"bus.row TRACK_DELETE", "bus.hash 5",
                                           "hooks.track_deleted " + std::to_string(a) + " 10", "bus.row_part",
                                           "bus.row_part", "bus.row TRACK_DELETE",
                                           "bus.hash 5", "hooks.track_deleted " + std::to_string(b) + " 10",
                                           "bus.row_part", "bus.row_part"};
  CHECK(std::vector<std::string>(r.log.begin() + static_cast<std::ptrdiff_t>(log0), r.log.end()) == expect);
  const std::vector<Row> del = r.bus.rows_of("TRACK_DELETE");
  REQUIRE(del.size() == 2);
  CHECK(del[0].s(kReason) == "SCENARIO_END");
  CHECK(del[0].i(kTUs) == 9000000);
  CHECK(std::isfinite(del[0].f(kF1)));
  CHECK(del[1].missing(kF1));   // the INIT track keeps no existence probability
}

TEST_CASE("TrackManagement: warnings carry their source; a missing connect() is an internal error", "[tracker][management]") {
  {
    Rig r;
    r.tm.connect(r.jobs, r.hooks);
    const TrackId a = r.confirmed(kT1, 1000000, 0);
    r.tm.on_cue(r.cue(kT1, 1300000, 1), 1300000);   // W-CUEDUP (track management)
    REQUIRE(r.bus.warns.size() == 1);
    CHECK(r.bus.warns[0].event == "W-CUEDUP");
    CHECK(r.bus.warns[0].s(kSource) == "TRACK_MGMT");
    CHECK(r.bus.warns[0].i(kTrack) == static_cast<std::int64_t>(a + 1));
    // A look whose detection time is before the other track's posterior: its gating prediction is backward
    // (W-BACKPRED of the tracker, 7.12.2).
    const TrackId b = r.confirmed(kT2, 1500000, 2);
    r.look(b, plugin::JobKind::TRACK, 5000000, kT2, true);
    r.look(a, plugin::JobKind::TRACK, 4000000, kT1, true);
    bool backpred = false;
    for (const Row& w : r.bus.warns)
      if (w.event == "W-BACKPRED") {
        backpred = true;
        CHECK(w.s(kSource) == "TRACKER");
        CHECK(w.i(kTrack) == static_cast<std::int64_t>(b));
      }
    CHECK(backpred);
  }
  {
    Rig r;   // not connected
    r.tm.on_cue(r.cue(kT1, 1000000, 0), 1000000);
    const TrackId id = r.tm.live_tracks().back();
    r.tm.on_track_init(id, 1000000);
    std::string rule;
    try {
      r.look(id, plugin::JobKind::INIT, 1000000, kT1, true);   // requests the next INIT look
    } catch (const core::RunAbort& e) {
      rule = std::string(e.error().rule);
      CHECK(e.error().src == core::Source::TRACK_MGMT);
    }
    CHECK(rule == "INTERNAL");
  }
}

TEST_CASE("RadarInfoOverView reads the RadarView", "[tracker][management]") {
  const Radar radar;
  const RadarInfoOverView v(radar);
  CHECK(v.tau_e_s(6) == tt::kTauE[6]);
  CHECK(v.range_bin_m(6) == 22.5);
  CHECK(v.range_bin_m(8) == 90.0);
  CHECK(v.waveform_id() == 8);
  CHECK(v.max_dwells_per_look() == 5);
  CHECK(v.face_tilt_rad() == geo::deg_to_rad(15.0));
  std::string rule;
  try {
    (void)v.tau_e_s(9);
  } catch (const core::RunAbort& e) {
    rule = std::string(e.error().rule);
  }
  CHECK(rule == "INTERNAL");
}
