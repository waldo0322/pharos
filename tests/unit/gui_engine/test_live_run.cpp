// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/test_live_run.cpp: whole runs of the scenario files of the tree through the GUI path -- the
// run launcher's engine-thread function (run_one with the GUI observer) on the thread of an EngineSession, and a
// render loop on the test thread -- compared with the --run path (run_one without an observer):
//   REQ-ARC-011, REQ-GUI-002, REQ-GUI-004  five stream digests, result hash and rng.draws equal --run
//   REQ-GUI-003                            config.resolved.toml and scenario.resolved.toml equal byte for byte
//   13.1.6                                 every log file of log.files equal byte for byte
//   REQ-GUI-023 / TV-GUI-003 rows 1 - 2    the run folder <out_root>/h<hex12(H_cfg)>/<scenario_id>/s<M>-r<rho>
//   REQ-GUI-013, REQ-GUI-027, 13.3b.10     every snapshot valid, events START_OK .. FINALIZED, ring_head = received
//                                          + missed, the stores hold every row of the rings
//   TV-GUI-002 property, EQ-13-005         the closed OCC bins add up to the EQ-08-038 occupancy of the run
//   REQ-ARC-020 / TST-ARC-011              a render thread that takes no snapshot does not slow or change the run
//   REQ-GUI-009, 13.1.3                    pause, single steps and Stop on the real engine; run.stop as printed
//   REQ-GUI-011 / TV-GUI-004               H(w) >= t_n at every instant start under a scripted clock, x0.1 .. x10
//   REQ-GUI-012, REQ-GUI-041               re-anchoring under a slow scripted clock, Lambda_drop in env.perf
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "app/gui_observer.hpp"
#include "app/run_launcher.hpp"
#include "core/records/log_codes.hpp"
#include "core/records/log_columns.hpp"
#include "core/serial/json.hpp"
#include "gui/model/pacing.hpp"
#include "log/run_folder.hpp"
#include "unit/app/app_test_util.hpp"
#include "unit/gui_engine/engine_test_util.hpp"

namespace {

namespace gui = sim::gui;
namespace app = sim::app;
namespace fs = std::filesystem;
namespace fid = sim::core::file_id;
namespace cols = sim::core::records::cols;
using sim::Time;

constexpr std::array<std::string_view, 5> kStreams{"truth", "timeline", "meas", "track", "eval"};

gui::GuiParams big_rings() {
  gui::GuiParams p;   // the defaults (8192 - 16384 rows) hold every row of a single-target run
  return p;
}

std::string hex(const std::array<std::uint8_t, 32>& h) {
  gui::RunResult r{};
  r.result_hash = h;
  return gui::result_hash_hex(r);
}

// The paths of manifest log.files, in manifest order.
std::vector<std::string> log_file_paths(const std::string& manifest) {
  const sim::serial::JsonParseResult m = sim::serial::parse_json(manifest);
  REQUIRE(m.ok);
  const sim::serial::Value* log = m.value.find("log");
  REQUIRE(log != nullptr);
  const sim::serial::Value* files = log->find("files");
  REQUIRE(files != nullptr);
  std::vector<std::string> out;
  for (const sim::serial::Value& f : files->as_array()) out.push_back(f.find("path")->as_string());
  return out;
}

// 13.1.6 "Log files: byte-identical": the same log.files list, and every listed file equal byte for byte.
void check_same_logs(const gtest::GuiRunOut& g, const apptest::RunOut& run) {
  const std::vector<std::string> want = log_file_paths(gtest::read_file(run.run_dir / "manifest.json"));
  REQUIRE_FALSE(want.empty());
  CHECK(log_file_paths(g.manifest_text) == want);
  for (const std::string& p : want) {
    INFO(p);
    const std::string a = gtest::read_file(g.run_dir / p);
    CHECK_FALSE(a.empty());
    CHECK(a == gtest::read_file(run.run_dir / p));
  }
}

// The --run comparison of REQ-ARC-011 / REQ-GUI-002 / REQ-GUI-004 and the log files of 13.1.6.
void check_same_as_run(const gtest::GuiRunOut& g, const apptest::RunOut& run) {
  REQUIRE(run.result.status == sim::log::RunStatus::OK);
  REQUIRE(g.outcome.result.status == sim::log::RunStatus::OK);
  CHECK(hex(g.outcome.result.result_hash) == hex(run.result.result_hash));
  CHECK(g.outcome.result.run_id == run.run_id);
  for (const std::string_view s : kStreams) {
    INFO("stream " << s);
    CHECK(gtest::json_text(g.manifest_text, "results", "streams", s, "digest") == run.stream_digest(s));
  }
  CHECK(gtest::json_text(g.manifest_text, "results", "result_hash") == run.result_hash());
  CHECK(gtest::json_text(g.manifest_text, "rng", "draws") ==
        gtest::json_text(gtest::read_file(run.run_dir / "manifest.json"), "rng", "draws"));
  CHECK(gtest::json_text(g.manifest_text, "run", "mode") == "GUI");
  CHECK(gtest::json_text(gtest::read_file(run.run_dir / "manifest.json"), "run", "mode") == "RUN");
  for (const char* f : {"config.resolved.toml", "scenario.resolved.toml"}) {   // REQ-GUI-003
    INFO(f);
    const std::string a = gtest::read_file(g.run_dir / f);
    CHECK(!a.empty());
    CHECK(a == gtest::read_file(run.run_dir / f));
  }
  check_same_logs(g, run);
}

void check_session(const gtest::GuiRunOut& g) {
  CHECK(g.snapshot_errors.empty());
  if (!g.snapshot_errors.empty()) INFO(g.snapshot_errors.front());
  CHECK(g.checksum_errors == 0);
  CHECK(g.seq_decreases == 0);
  CHECK(g.stores_ok);   // REQ-GUI-027
  CHECK(g.outcome.perf.size() == 4);
}

std::int64_t count_if_rows(const gui::RecordStore& st, const std::function<bool(const gui::Cell*)>& pred) {
  std::int64_t n = 0;
  for (std::size_t i = 0; i < st.size(); ++i) n += pred(st.row(i)) ? 1 : 0;
  return n;
}

}  // namespace

TEST_CASE("REQ-ARC-011, REQ-GUI-002 / 003 / 004: SCN-BLAIR-T1 through the GUI at maximum speed equals --run",
          "[gui_engine][live][REQ-ARC-011]") {
  const apptest::RunOut run = apptest::run(apptest::Case{.scenario = "scn_blair_t1", .tag = "t1_run", .observe = false});
  const apptest::RunOut probe = apptest::run(apptest::Case{.scenario = "scn_blair_t1", .tag = "t1_probe"});
  gtest::GuiRunCase c;
  c.tag = "t1_gui";
  c.gui = big_rings();
  const gtest::GuiRunOut g = gtest::run_gui(c);
  check_session(g);
  check_same_as_run(g, run);
  const std::vector<gui::GuiEvent> want{gui::GuiEvent::START_OK, gui::GuiEvent::SCENARIO_END, gui::GuiEvent::FINALIZED};
  CHECK(g.events == want);
  CHECK(g.state == gui::GuiState::FINISHED);

  // REQ-GUI-023 / TV-GUI-003 rows 1 - 2: <out_root>/h<hex12(H_cfg)>/SCN-BLAIR-T1/s1996-r00000
  const std::string h = gtest::config_hash_of("scn_blair_t1", 1996, 0);
  CHECK(g.run_dir == gtest::test_out_root() / "t1_gui" / ("h" + h.substr(0, 12)) / "SCN-BLAIR-T1" / "s1996-r00000");
  CHECK(gtest::json_text(g.manifest_text, "config", "hash_cell") == h);   // manifest config.hash_cell = H_cfg

  // The last snapshot is the END snapshot (13.3b.10 I3) of a run that ended at SCENARIO_END.
  REQUIRE(g.last.has_value());
  const gui::Snapshot& end = *g.last;
  CHECK(end.head.boundary == gui::Boundary::END);
  CHECK(end.head.run_state == gui::RunState::FINALIZING);
  CHECK_FALSE(end.head.stop.has_value());
  REQUIRE(end.head.run_static != nullptr);
  CHECK(end.head.run_static->scenario_id == "SCN-BLAIR-T1");
  CHECK(end.head.run_static->policy_name == "EDF");
  CHECK(end.head.run_static->t_end_us == 165'000'000);
  CHECK(end.head.run_static->run_rel_path == run.run_id);
  CHECK_FALSE(end.head.run_static->radar.eta.empty());

  // Every ring row of the run reached the render-side stores (no ring overflowed) and equals the tap's selection of
  // the rows the bus made (the --run probe sees the same rows before the level filters).
  const gui::RecordStores& st = g.stores;
  for (std::size_t q = 0; q < gui::kRingCount; ++q) CHECK(st.rings[q].missed() == 0);
  CHECK(static_cast<std::size_t>(st[gui::Ring::LOOK].received()) == probe.rows[fid::kLooks]);
  CHECK(static_cast<std::size_t>(st[gui::Ring::DET].received()) == probe.rows[fid::kDetections]);
  std::size_t dwell_rows = 0;
  std::size_t truth_rows = 0;
  for (const apptest::DwellCopy& d : probe.dwells) {
    dwell_rows += d.row == 0 ? 1 : 0;
    truth_rows += d.n_rows >= 1 ? 1 : 0;
  }
  CHECK(static_cast<std::size_t>(st[gui::Ring::DWELL].received()) == dwell_rows);
  CHECK(static_cast<std::size_t>(st[gui::Ring::DWELL_TRUTH].received()) == truth_rows);
  const std::int64_t every = end.head.run_static->gui.truth_trail_every;
  const auto trail = std::count_if(probe.truth.begin(), probe.truth.end(),
                                   [every](const apptest::TruthCopy& t) { return (t.t_us / 50'000) % every == 0; });
  CHECK(static_cast<std::int64_t>(st[gui::Ring::TRUTH].received()) == trail);
  // EVENT: the events of the level filter max(L2, L2) made before the END publication (finalize adds RUN_END later).
  std::size_t want_events = 0;
  for (const apptest::EventCopy& e : probe.events) {
    if (e.event == "RUN_END" || e.event == "ERROR") continue;
    std::uint8_t level = sim::core::records::kLevelL1;
    if (e.event == "WARNING") {
      if (const auto k = sim::core::records::find_warn_class(e.code)) level = sim::core::records::kWarnClasses[*k].min_level;
    } else if (const auto ev = sim::core::records::find_event(e.event)) {
      level = sim::core::records::event_info(*ev).min_level;
    }
    want_events += level <= sim::core::records::kLevelL2 ? 1 : 0;
  }
  CHECK(static_cast<std::size_t>(st[gui::Ring::EVENT].received()) == want_events);
  const auto event_named = [&st](std::string_view name) {
    return count_if_rows(st[gui::Ring::EVENT],
                         [&](const gui::Cell* c) { return st.strings.text(c[cols::events::event.no - 1]) == name; });
  };
  CHECK(event_named("RUN_START") == 1);
  CHECK(event_named("TRACK_CONFIRM") == 1);
  CHECK(event_named("SCENARIO_END") == 1);

  // EQ-13-005 / TV-GUI-002 property: the closed OCC bins cover [0, T_end) and add up, kind by kind, to the
  // cumulative EQ-08-038 occupancy. The END snapshot's beam.occupancy is TimelineView::occupancy() (13.3b.4), which
  // the plug-in host evaluates at its own now(), the time of its last call (the last dispatch, about 164.1 s here),
  // so its idle time stops there; the busy kinds are complete, and idle to T_end is T_end minus them.
  const gui::RecordStore& occ = st[gui::Ring::OCC];
  REQUIRE(occ.size() == 165);
  gui::Occupancy sum;
  for (std::size_t i = 0; i < occ.size(); ++i) {
    const gui::OccBin b = gui::occ_from_cells(occ.row(i));
    CHECK(b.j == static_cast<std::int64_t>(i));
    sum.track_us += b.o.track_us;
    sum.init_us += b.o.init_us;
    sum.confirm_us += b.o.confirm_us;
    sum.search_us += b.o.search_us;
    sum.sw_us += b.o.sw_us;
    sum.stop_decision_us += b.o.stop_decision_us;
    sum.reserved_us += b.o.reserved_us;
    sum.idle_us += b.o.idle_us;
  }
  const gui::Occupancy& o = end.beam.occupancy;
  CHECK(sum.track_us == o.track_us);
  CHECK(sum.init_us == o.init_us);
  CHECK(sum.confirm_us == o.confirm_us);
  CHECK(sum.search_us == o.search_us);
  CHECK(sum.sw_us == o.sw_us);
  CHECK(sum.stop_decision_us == o.stop_decision_us);
  CHECK(sum.reserved_us == o.reserved_us);
  const Time busy =
      o.track_us + o.init_us + o.confirm_us + o.search_us + o.sw_us + o.stop_decision_us + o.reserved_us;
  CHECK(sum.idle_us == 165'000'000 - busy);
  CHECK(o.idle_us <= sum.idle_us);
  CHECK(sum.track_us + sum.init_us + sum.confirm_us + sum.search_us + sum.sw_us + sum.stop_decision_us +
            sum.reserved_us + sum.idle_us ==
        165'000'000);
}

TEST_CASE("REQ-ARC-011: SCN-ARC-SINGLE (k = 2, NCI) through the GUI equals --run", "[gui_engine][live][REQ-ARC-011]") {
  const apptest::RunOut run = apptest::run(apptest::Case{.scenario = "scn_arc_single", .tag = "arc_run", .observe = false});
  gtest::GuiRunCase c;
  c.scenario = "scn_arc_single";
  c.master_seed = 1101;
  c.tag = "arc_gui";
  c.gui = big_rings();
  const gtest::GuiRunOut g = gtest::run_gui(c);
  check_session(g);
  check_same_as_run(g, run);
}

// The other golden scenario of REQ-ARC-011 / REQ-GUI-002 (a generator scenario, L3 logs, 180 s): hidden because it
// takes minutes. Run: pu_gui_engine_tests "[golden]". REQ-GUI-002 runs it at x1 and at maximum speed: x1 under the
// scripted clock of 13.3b.9 (the pacing waits jump to their deadlines), maximum speed under the steady clock. The
// --run result must be OK; each GUI run equals it in streams, result hash, rng.draws, resolved files and log files.
TEST_CASE("REQ-ARC-011 golden: SCN-OVERLOAD-DEMO through the GUI equals --run",
          "[.golden][gui_engine][live][REQ-ARC-011]") {
  struct Golden {
    const char* scenario;
    std::int64_t seed;
  };
  for (const Golden& s : {Golden{"scn_overload_demo", 20270303}}) {
    INFO(s.scenario);
    const std::string tag = s.scenario;
    const apptest::RunOut run = apptest::run(
        apptest::Case{.scenario = s.scenario, .tag = tag + "_run", .observe = false});
    REQUIRE(run.result.status == sim::log::RunStatus::OK);
    for (const std::int64_t speed_pm : {std::int64_t{1000}, std::int64_t{0}}) {
      INFO("speed_pm " << speed_pm);
      gtest::JumpClock scripted;
      gtest::GuiRunCase c;
      c.scenario = s.scenario;
      c.master_seed = s.seed;
      c.speed_pm = speed_pm;
      c.clock = speed_pm != 0 ? &scripted : nullptr;
      c.tag = tag + (speed_pm != 0 ? "_gui_x1" : "_gui_max");
      const gtest::GuiRunOut g = gtest::run_gui(c);
      check_session(g);
      check_same_as_run(g, run);
    }
  }
}

TEST_CASE("REQ-ARC-020 / TST-ARC-011: a render thread that takes no snapshot does not hold the engine",
          "[gui_engine][live][REQ-ARC-020]") {
  const apptest::RunOut run = apptest::run(apptest::Case{.scenario = "scn_blair_t1", .tag = "t1_run_hold", .observe = false});
  gtest::GuiRunCase c;
  c.tag = "t1_gui_hold";
  // No snapshot is taken until the run folder holds DONE, which the engine writes after its END publication and
  // before engine_done (CH12 Algorithm 12.1, 13.3b.10).
  const std::string h = gtest::config_hash_of("scn_blair_t1", 1996, 0);
  const fs::path done = gtest::test_out_root() / "t1_gui_hold" / ("h" + h.substr(0, 12)) / "SCN-BLAIR-T1" /
                        "s1996-r00000" / "DONE";
  c.render_hold_until = [done] {
    std::error_code ec;
    return fs::exists(done, ec);
  };
  const gtest::GuiRunOut g = gtest::run_gui(c);
  check_session(g);
  check_same_as_run(g, run);
  // The first snapshot the render thread took was the END snapshot: START_OK, then SCENARIO_END, then FINALIZED.
  const std::vector<gui::GuiEvent> want{gui::GuiEvent::START_OK, gui::GuiEvent::SCENARIO_END, gui::GuiEvent::FINALIZED};
  CHECK(g.events == want);
  CHECK(g.snapshots == 1);
  // The tap rings are sized by the run's GuiParams values (RunStatic::gui), 8192 looks here, so the END
  // snapshot alone carries every row of the run: one LOOK row per job, the 174 looks of SCN-BLAIR-T1 (8 INIT and 166
  // TRACK at the periods of table blair6, tests/unit/app/test_closed_loop.cpp) and the unserved job after T_end.
  CHECK(g.stores[gui::Ring::LOOK].received() == 175);
  CHECK(g.stores[gui::Ring::LOOK].missed() == 0);
}

TEST_CASE("REQ-GUI-009, 13.1.3: pause, STEP_EVENT, STEP_LOOK and resume on the real engine leave the result unchanged",
          "[gui_engine][live][REQ-GUI-009]") {
  const apptest::RunOut run = apptest::run(apptest::Case{.scenario = "scn_blair_t1", .tag = "t1_run_steps", .observe = false});
  gtest::GuiRunCase c;
  c.tag = "t1_gui_steps";
  c.gui = big_rings();
  c.speed_pm = 0;
  int phase = 0;
  std::uint64_t step_seq = 0;
  std::int64_t step_boundaries = 0;
  Time t_step = -1;
  c.on_frame = [&](gui::EngineSession& s, const gui::Snapshot* sn) {
    using gui::CommandKind;
    if (sn == nullptr) return true;
    const gui::SnapshotHeader& h = sn->head;
    switch (phase) {
      case 0:   // pause as soon as the run is going
        s.send(gui::Command{CommandKind::PAUSE, 0, gui::StepFilter::ANY});
        phase = 1;
        break;
      case 1:   // paused: one event step
        if (h.run_state == gui::RunState::PAUSED) {
          step_seq = h.step_done_seq;
          s.send(gui::Command{CommandKind::STEP_EVENT, 0, gui::StepFilter::ANY});
          phase = 2;
        }
        break;
      case 2:   // the step stopped inside an instant: boundary STEP
        if (h.step_done_seq > step_seq && h.run_state == gui::RunState::PAUSED) {
          step_boundaries += h.boundary == gui::Boundary::STEP ? 1 : 0;
          t_step = h.t_us;
          step_seq = h.step_done_seq;
          s.send(gui::Command{CommandKind::STEP_LOOK, 0, gui::StepFilter::TRACK});
          phase = 3;
        }
        break;
      case 3:   // a TRACK look ended: paused at the next instant boundary
        if (h.step_done_seq > step_seq && h.run_state == gui::RunState::PAUSED) {
          CHECK(h.boundary == gui::Boundary::INSTANT);
          CHECK(h.t_us >= t_step);
          CHECK(h.t_hold_us == h.t_us);
          s.send(gui::Command{CommandKind::RESUME, 0, gui::StepFilter::ANY});
          phase = 4;
        }
        break;
      default:
        return false;
    }
    return true;
  };
  const gtest::GuiRunOut g = gtest::run_gui(c);
  CHECK(phase == 4);
  CHECK(step_boundaries == 1);
  check_session(g);
  check_same_as_run(g, run);
  CHECK(std::count(g.events.begin(), g.events.end(), gui::GuiEvent::STEP_REACHED) == 2);
}

TEST_CASE("REQ-GUI-009, 13.1.3: Stop ends the run ABORT_USER with run.stop {null, STOP_USER, step} in END and manifest",
          "[gui_engine][live][REQ-GUI-009]") {
  gtest::GuiRunCase c;
  c.tag = "t1_gui_stop";
  c.gui = big_rings();
  c.speed_pm = 10'000;   // x10: the run is still going when Stop arrives
  bool sent = false;
  c.on_frame = [&](gui::EngineSession& s, const gui::Snapshot* sn) {
    if (sn != nullptr && sn->head.t_us >= 5'000'000 && !sent) {
      s.send(gui::Command{gui::CommandKind::STOP, 0, gui::StepFilter::ANY});
      sent = true;
    }
    return !sent;
  };
  const gtest::GuiRunOut g = gtest::run_gui(c);
  check_session(g);
  REQUIRE(sent);
  CHECK(g.outcome.result.status == sim::log::RunStatus::ABORT_USER);
  CHECK(g.state == gui::GuiState::ABORTED);
  REQUIRE(g.last.has_value());
  REQUIRE(g.last->head.stop.has_value());
  const gui::StopInfo& stop = *g.last->head.stop;
  REQUIRE(g.outcome.diagnosis.stop.has_value());
  CHECK(g.outcome.diagnosis.stop->t_us == stop.t_us);
  CHECK(g.outcome.diagnosis.stop->code == stop.code);
  CHECK(g.outcome.diagnosis.stop->rule == stop.rule);
  CHECK(g.outcome.diagnosis.stop->message == stop.message);
  CHECK_FALSE(stop.code.has_value());
  CHECK(stop.rule == "STOP_USER");
  CHECK(stop.message.rfind("STOP_USER: step=", 0) == 0);
  CHECK(gtest::json_text(g.manifest_text, "run", "status") == "ABORT_USER");
  CHECK(gtest::json_text(g.manifest_text, "run", "stop", "rule") == "STOP_USER");
  CHECK(gtest::json_text(g.manifest_text, "run", "stop", "message") == stop.message);
  CHECK(gtest::json_text(g.manifest_text, "run", "stop", "t_us") == std::to_string(stop.t_us));
  CHECK(gtest::json_text(g.manifest_text, "run", "stop", "code") == "null");
  CHECK(gtest::read_file(g.run_dir / "DONE").rfind("status=ABORT_USER\n", 0) == 0);
}

namespace {

// A decorator of the GUI observer that records every instant start of the run (Algorithm 13.5 before_instant).
struct InstantStart {
  std::int64_t w;
  Time t_n;
  gui::pacing::Anchor anchor;
  std::int64_t s_pm;
  std::int64_t drop_before;
  std::int64_t drop_after;
  std::uint64_t reanchors_before;
  std::uint64_t reanchors_after;
};

class Recorder final : public app::IRunObserver {
 public:
  Recorder(app::GuiObserver& g, const gui::IWallClock& clock, std::vector<InstantStart>& out)
      : g_(g), clock_(clock), out_(out) {}
  void on_run_start(const app::RunStatic& rs) override { g_.on_run_start(rs); }
  sim::core::Control before_instant(Time t, const sim::core::EngineReadView& v) override {
    const gui::ObserverCore* core = g_.core();
    const std::int64_t d0 = core->drop_us();
    const std::uint64_t r0 = core->reanchors();
    const sim::core::Control c = g_.before_instant(t, v);
    out_.push_back(InstantStart{clock_.now_us(), t, core->anchor(), core->speed_pm(), d0, core->drop_us(), r0,
                                core->reanchors()});
    return c;
  }
  sim::core::Control at_step(sim::core::StepKind k, Time t, std::int64_t i, const sim::core::EngineReadView& v) override {
    return g_.at_step(k, t, i, v);
  }
  void after_instant(Time t, Time n, const sim::core::EngineReadView& v) override { g_.after_instant(t, n, v); }
  void on_run_ending(sim::log::RunStatus s, const sim::core::EngineReadView& v) override { g_.on_run_ending(s, v); }
  void on_run_end(const app::RunEnd& e) override { g_.on_run_end(e); }
  sim::core::IRecordSink* tap() override { return g_.tap(); }
  std::vector<std::pair<std::string, double>> perf() override { return g_.perf(); }

 private:
  app::GuiObserver& g_;
  const gui::IWallClock& clock_;
  std::vector<InstantStart>& out_;
};

// The engine-thread function of the launcher with the recorder around the observer.
gui::EngineSession::RunFn recorded_run(const gui::StartRequest& req, const gui::IWallClock& clock,
                                       std::vector<InstantStart>& out) {
  const app::RunSpec spec = app::gui_run_spec(req, apptest::repo_root());
  return [spec, req, &clock, &out](gui::EngineChannels& ch) {
    app::GuiObserver g(ch, app::GuiObserverConfig{req.speed_pm, true});
    Recorder r(g, clock, out);
    gui::RunOutcome o;
    o.result = app::run_one(spec, gtest::shared_data(), &r);
    o.perf = g.last_perf();
    if (!o.result.run_id.empty()) {
      const std::u8string u = (spec.out_root / o.result.run_id).u8string();
      o.run_folder.assign(u.begin(), u.end());
    }
    return o;
  };
}

gui::StartRequest start_request(const std::string& tag, std::int64_t speed) {
  gui::StartRequest req;
  const std::u8string s = (apptest::repo_root() / "scenarios" / "scn_blair_t1.toml").u8string();
  req.scenario_file.assign(s.begin(), s.end());
  req.master_seed = 1996;
  req.run_index = 0;
  const std::u8string o = (gtest::test_out_root() / tag).u8string();
  req.out_root.assign(o.begin(), o.end());
  req.speed_pm = speed;
  req.config_hash = gtest::config_hash_of("scn_blair_t1", 1996, 0);
  return req;
}

}  // namespace

TEST_CASE("REQ-GUI-011 / TV-GUI-004 on the engine: under a scripted clock no instant starts before H(w) reaches it",
          "[gui_engine][live][REQ-GUI-011][TV-GUI-004][TST-GUI-008]") {
  const apptest::RunOut run = apptest::run(apptest::Case{.scenario = "scn_blair_t1", .tag = "t1_run_pacing", .observe = false});
  for (const std::int64_t speed : {std::int64_t{100}, std::int64_t{1000}, std::int64_t{3000}, std::int64_t{10'000}}) {
    INFO("S_pm " << speed);
    gtest::JumpClock clock;   // SCRIPTED-RATE-like: the pacing wait jumps to w_ok, no processing time
    std::vector<InstantStart> starts;
    const std::string tag = "t1_gui_pacing_" + std::to_string(speed);
    gtest::GuiRunCase c;
    c.tag = tag;
    c.gui = big_rings();
    c.speed_pm = speed;
    c.clock = &clock;
    c.run_fn = recorded_run(start_request(tag, speed), clock, starts);
    const gtest::GuiRunOut g = gtest::run_gui(c);
    check_session(g);
    check_same_as_run(g, run);
    REQUIRE(starts.size() > 1000);
    std::size_t bad = 0;
    for (const InstantStart& s : starts) {   // EQ-13-008: H(w) >= t_n when processing of t_n starts
      gui::pacing::Anchor a = s.anchor;
      gui::pacing::rebase(a, s.s_pm, s.w);
      if (s.s_pm > 0 && gui::pacing::horizon(a, s.s_pm, s.w) < s.t_n) ++bad;
    }
    CHECK(bad == 0);
    CHECK(starts.back().reanchors_after == 0);   // a clock with no processing time never lags
  }
}

TEST_CASE("REQ-GUI-012, REQ-GUI-041: a slow scripted clock re-anchors only above L_max; Lambda_drop goes to env.perf",
          "[gui_engine][live][REQ-GUI-012][TST-GUI-008]") {
  const apptest::RunOut run = apptest::run(apptest::Case{.scenario = "scn_blair_t1", .tag = "t1_run_lag", .observe = false});
  // with 2 ms per instant SCN-BLAIR-T1 never lags at x1; 60 ms per instant (about 23 instants per
  // simulated second) makes the engine fall behind, so the re-anchoring rule is exercised.
  gtest::JumpClock clock(60'000);
  std::vector<InstantStart> starts;
  gtest::GuiRunCase c;
  c.tag = "t1_gui_lag";
  c.gui = big_rings();
  c.speed_pm = 1000;
  c.clock = &clock;
  c.run_fn = recorded_run(start_request("t1_gui_lag", 1000), clock, starts);
  const gtest::GuiRunOut g = gtest::run_gui(c);
  check_session(g);
  check_same_as_run(g, run);
  const std::int64_t l_max = 250'000;   // GuiParams::pacing_max_lag_us default
  std::int64_t drops = 0;
  std::uint64_t reanchors = 0;
  for (const InstantStart& s : starts) {
    const bool reanchored = s.reanchors_after > s.reanchors_before;
    const std::int64_t lag_s = s.drop_after - s.drop_before;
    if (reanchored) {
      ++reanchors;
      CHECK(lag_s * 1000 / s.s_pm > l_max);   // EQ-13-011: only when Lambda_w > L_max
      CHECK(s.anchor.t_a == s.t_n);
      CHECK(s.anchor.w_a == s.w);
    } else {
      CHECK(lag_s == 0);
    }
    drops += lag_s;
  }
  CHECK(reanchors >= 3);
  REQUIRE(!g.outcome.perf.empty());
  double perf_drop = -1.0;
  for (const auto& [name, value] : g.outcome.perf)
    if (name == "gui_drop_us") perf_drop = value;
  CHECK(perf_drop == static_cast<double>(drops));   // REQ-GUI-041: Lambda_drop = the sum of Lambda_s at re-anchors
}
