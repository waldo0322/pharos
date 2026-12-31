// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/test_observer.cpp: the GUI observer without an engine. The Algorithm 13.1 call points are
// driven by hand with a read view over hand-made state (engine_test_util.hpp); the snapshots are taken from the
// triple buffer as the render thread would. Covers the 13.3b.4 content (beam and jobs, tracks, evaluation, truth,
// counters, open bins, increments), the RunStatic copy with the GuiParams values, the
// LOOK_END step filter through the view (Algorithm 13.5 at_step), the STOP_USER rules of 13.1.3 and the observer
// failure of 13.1.3.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <string>
#include <utility>

#include "app/gui_observer.hpp"
#include "core/event_queue.hpp"
#include "core/records/log_columns.hpp"
#include "unit/gui_engine/engine_test_util.hpp"

namespace {

namespace gui = sim::gui;
namespace app = sim::app;
namespace fid = sim::core::file_id;
namespace cols = sim::core::records::cols;
using sim::Time;
using sim::serial::TomlValue;

TomlValue gui_table() {
  TomlValue g;
  g.set("snapshot_period_us", TomlValue::integer(20'000));
  for (const char* k : {"dwell_ring_size", "dwell_truth_ring_size", "look_ring_size", "det_ring_size", "event_ring_size",
                        "eval_ring_size", "truth_ring_size"}) {
    g.set(k, TomlValue::integer(128));
  }
  TomlValue pacing;
  pacing.set("max_lag_us", TomlValue::integer(300'000));
  g.set("pacing", pacing);
  TomlValue console;
  console.set("level", TomlValue::string("L3"));
  g.set("console", console);
  TomlValue track;
  track.set("ended_fade_us", TomlValue::integer(2'000'000));
  g.set("track", track);
  g.set("util_bin_us", TomlValue::integer(1'000'000));
  return g;
}

app::RunStatic run_static() {
  app::RunStatic r;
  r.scenario_id = "SCN-GUI-ENGINE";
  r.master_seed = 77;
  r.run_index = 3;
  r.run_rel_path = "SCN-GUI-ENGINE/s77-r00003";
  r.policy_name = "EDF";
  r.log_level = "L2";
  r.exploratory_reasons = {"REFERENCE_CHANGED"};
  r.t_end_us = 60'000'000;
  r.t_d_us = 1000;
  r.k_max = 6;
  r.t_min_us = 100'000;
  r.t_sw_us = 2000;
  r.radar.tau_e_us = 40.0;
  r.radar.r_min_m = 1500.0;
  r.radar.r_max_m = 150'000.0;
  r.radar.r_max_long_m = 300'000.0;
  r.radar.eta = {13.0, 9.0, 7.5};
  r.radar.b_max_rad = 1.0;
  r.radar.e_max_rad = 0.9;
  r.radar.e_b_rad = 0.1;
  r.radar.alpha_f_rad = 0.2;
  r.radar.gate_half_m = 750.0;
  r.radar.bw_x = {0.0, 0.1};
  r.radar.bw_one_way_b = {0.03, 0.031};
  r.radar.bw_two_way_b = {0.02, 0.021};
  r.radar.bw_one_way_e = {0.04, 0.041};
  r.radar.bw_two_way_e = {0.05, 0.051};
  r.site = app::SiteStatic{0.6, 2.2, 50.0};
  r.search.variant = "SCHEDULED";
  r.search.rho_s = 0.25;
  r.classes = {app::ClassStatic{"aircraft", 1.5, 2}};
  r.tau_del = 0.05;
  r.targets = {app::TargetStatic{1, "aircraft", "t", 0, 60'000'000}};
  r.target_range_max_m = 240'000.0;
  r.plugins = {app::PluginStatic{"ALG-EDF-v1", "STANDARD", "EDF", 1, {"decisions", "drops"}}};
  r.models = {app::ModelStatic{"MDL-TGT-BLAIR6-v1", "RECON-FIG"}};
  r.rt_quantiles = {0.5, 0.9};
  r.maneuver_thr_mps2 = {5.0};
  r.gui = gui_table();
  return r;
}

// The render side of the triple buffer: the latest fresh snapshot, or nullptr.
const gui::Snapshot* take(gui::EngineChannels& ch) {
  bool fresh = false;
  const gui::Snapshot* s = ch.snapshots.acquire_latest(&fresh);
  if (!fresh) return nullptr;
  for (std::size_t q = 0; q < gui::kRingCount; ++q) {   // 13.3b.6: acknowledge what was merged
    if (s->rings[q].n_rows > 0) ch.ack[q].store(s->ring_head[q]);
  }
  if (!s->strings.entries.empty()) ch.ack_str.store(s->strings.entries.back().index);
  return s;
}

// A view at about 1 s: one running TRACK look of track 2 with two started dwells, one PENDING and one RELEASED job, a
// CONFIRMED and an INIT (CONFIRMING) track, their evaluation, counters and a plug-in counter.
gtest::FakeView busy_view() {
  using sim::plugin::JobKind;
  using sim::plugin::JobState;
  gtest::FakeView v;
  v.next = 1'050'000;
  v.tl.t_now = 1'000'000;
  v.tl.state = sim::plugin::BeamState::LOOK;
  v.tl.busy_until = 1'004'000;
  v.tl.occ = sim::plugin::OccupancyUs{.track_us = 400'000, .init_us = 50'000, .confirm_us = 20'000, .search_us = 0,
                                      .sw_us = 30'000, .stop_decision_us = 0, .reserved_us = 0, .idle_us = 500'000};
  v.tl.u_nom = 0.42;
  v.tl.overhead = 0;
  v.tl.next_block = sim::plugin::kNoTime;
  sim::plugin::JobView running = gtest::job_view(5, JobKind::TRACK, 2, JobState::RUNNING, 990'000, 1'990'000, 2);
  running.start_us = 1'000'000;
  v.tl.run = running;
  v.tl.run->track = 2;
  v.jobs = {gtest::job_view(5, JobKind::TRACK, 2, JobState::RUNNING, 990'000, 1'990'000, 2),
            gtest::job_view(6, JobKind::CONFIRM, 3, JobState::PENDING, 1'200'000, 2'200'000, 1),
            gtest::job_view(7, JobKind::SEARCH, 0, JobState::RELEASED, 900'000, 1'900'000, 1)};
  v.jobs[0].start_us = 1'000'000;
  v.jobs[1].exec_us = 3'500;   // one dwell of 1.5 ms after the beam switch of 2 ms
  v.dwells = {sim::core::RunningDwell{50'000.0, 0.1, 0.05, 1'002'000}, sim::core::RunningDwell{50'001.0, 0.11, 0.051, 1'003'000}};
  v.ids = {2, 3};
  v.views = {gtest::track_view(2, sim::TrackStatus::CONFIRMED, "aircraft"), gtest::track_view(3, sim::TrackStatus::INIT, "aircraft")};
  v.phases = {0, 1};
  v.ev.tracks = {{2, sim::eval::TrackEval{1, true, 800'000, false}}, {3, sim::eval::TrackEval{sim::world::kNoTarget, false, -1, true}}};
  v.ev.targets = {{1, sim::eval::TargetEval{sim::eval::TargetEvalState::FAILED, sim::core::records::Cause::F2A, 100'000}}};
  v.counts = {sim::core::CounterValue{"N_TRACKS", 3}, sim::core::CounterValue{"N_LOOKS", 11},
              sim::core::CounterValue{"DEADLINE_MISS", 2}};
  v.plugin_counts = {sim::core::PluginCounterValue{0, 1, 4.0}};
  return v;
}

struct Rig {
  gtest::JumpClock clock;
  gui::EngineChannels ch{clock};
  std::unique_ptr<app::GuiObserver> obs;
  explicit Rig(std::int64_t speed = 0) {
    ch.timer_res_us = 1000;
    obs = std::make_unique<app::GuiObserver>(ch, app::GuiObserverConfig{speed, true});
  }
};

}  // namespace

TEST_CASE("gui_run_static: every RunStatic member reaches the GUI copy; the [gui] table becomes GuiParams",
          "[gui_engine][observer]") {
  const app::RunStatic r = run_static();
  const gui::RunStatic g = app::gui_run_static(r);
  CHECK(g.scenario_id == r.scenario_id);
  CHECK(g.master_seed == 77);
  CHECK(g.run_index == 3);
  CHECK(g.run_rel_path == r.run_rel_path);
  CHECK(g.policy_name == "EDF");
  CHECK(g.log_level == "L2");
  CHECK(g.exploratory_reasons == r.exploratory_reasons);
  CHECK(g.t_end_us == r.t_end_us);
  CHECK(g.t_d_us == 1000);
  CHECK(g.k_max == 6);
  CHECK(g.t_min_us == 100'000);
  CHECK(g.t_sw_us == 2000);
  CHECK(g.radar.tau_e_us == 40.0);
  CHECK(g.radar.r_min_m == 1500.0);
  CHECK(g.radar.r_max_m == 150'000.0);
  CHECK(g.radar.r_max_long_m == 300'000.0);
  CHECK(g.radar.eta == r.radar.eta);
  CHECK(g.radar.b_max_rad == 1.0);
  CHECK(g.radar.e_max_rad == 0.9);
  CHECK(g.radar.e_b_rad == 0.1);
  CHECK(g.radar.alpha_f_rad == 0.2);
  CHECK(g.radar.gate_half_m == 750.0);
  CHECK(g.radar.bw_x == r.radar.bw_x);
  CHECK(g.radar.bw_one_way_b == r.radar.bw_one_way_b);
  CHECK(g.radar.bw_two_way_b == r.radar.bw_two_way_b);
  CHECK(g.radar.bw_one_way_e == r.radar.bw_one_way_e);
  CHECK(g.radar.bw_two_way_e == r.radar.bw_two_way_e);
  CHECK(g.site.lat_rad == 0.6);
  CHECK(g.site.lon_rad == 2.2);
  CHECK(g.site.h_m == 50.0);
  CHECK(g.search.variant == "SCHEDULED");
  CHECK(g.search.rho_s == 0.25);
  REQUIRE(g.classes.size() == 1);
  CHECK(g.classes[0].name == "aircraft");
  CHECK(g.classes[0].weight == 1.5);
  CHECK(g.classes[0].k_decl == 2);
  CHECK(g.tau_del == 0.05);
  REQUIRE(g.targets.size() == 1);
  CHECK(g.targets[0].target_id == 1);
  CHECK(g.targets[0].cls == "aircraft");
  CHECK(g.targets[0].label == "t");
  CHECK(g.targets[0].t_end_us == 60'000'000);
  CHECK(g.target_range_max_m == 240'000.0);
  REQUIRE(g.plugins.size() == 1);
  CHECK(g.plugins[0].alg_id == "ALG-EDF-v1");
  CHECK(g.plugins[0].variant == "STANDARD");
  CHECK(g.plugins[0].short_name == "EDF");
  CHECK(g.plugins[0].layers == 1);
  CHECK(g.plugins[0].counter_names == r.plugins[0].counter_names);
  REQUIRE(g.models.size() == 1);
  CHECK(g.models[0].id == "MDL-TGT-BLAIR6-v1");
  CHECK(g.models[0].variant == "RECON-FIG");
  CHECK(g.rt_quantiles == r.rt_quantiles);
  CHECK(g.maneuver_thr_mps2 == r.maneuver_thr_mps2);
  CHECK(g.gui.snapshot_period_us == 20'000);
  CHECK(g.gui.pacing_max_lag_us == 300'000);
  CHECK(g.gui.look_ring_size == 128);
  CHECK(g.gui.console_level == gui::ConsoleLevel::L3);
  CHECK(g.gui.track_ended_fade_us == 2'000'000);
  CHECK(g.gui.pacing_speed_permille == 1000);   // a key the table does not hold keeps its 13.6.1 default
  CHECK(app::gui_params_of_table(TomlValue::integer(1)).look_ring_size == 8192);   // not a table: all defaults
}

TEST_CASE("GuiObserver: START carries the RunStatic copy and empty tables; INSTANT carries the 13.3b.4 content",
          "[gui_engine][observer][13.3b.4]") {
  Rig rig;
  app::GuiObserver& obs = *rig.obs;
  sim::core::IRecordSink* tap = obs.tap();
  REQUIRE(tap != nullptr);
  obs.on_run_start(run_static());
  const gui::Snapshot* s = take(rig.ch);
  REQUIRE(s != nullptr);
  CHECK(s->head.boundary == gui::Boundary::START);
  CHECK(s->head.t_us == -1);
  CHECK(s->head.t_next_us == 0);   // the START header
  REQUIRE(s->head.run_static != nullptr);
  CHECK(s->head.run_static == rig.ch.run_static.get());   // one copy owned by the session's channels
  CHECK(s->head.run_static->scenario_id == "SCN-GUI-ENGINE");
  CHECK(s->head.run_static->gui.snapshot_period_us == 20'000);
  CHECK(s->tracks.empty());
  CHECK(s->unstarted.empty());
  CHECK_FALSE(s->beam.has_running);
  CHECK(gui::check_snapshot(*s).empty());
  CHECK(s->rings[0].cells.capacity() >= 128 * 22);   // 13.3b.5: the slot is sized from RunStatic.gui

  // Rows of the first instant reach the tap before the publication.
  gtest::Row truth(fid::kTruth);
  truth.set(cols::truth::run, std::int64_t{3}).set(cols::truth::t_us, Time{1'000'000}).set(cols::truth::target_id, std::int64_t{1});
  truth.set(cols::truth::p_e_m, 1234.5).set(cols::truth::in_cov, true);
  tap->row(fid::kTruth, truth.view());
  gtest::Row del(fid::kEvents);
  del.set(cols::events::run, std::int64_t{3}).set(cols::events::t_us, Time{900'000}).set(cols::events::event, std::string_view("TRACK_DELETE"));
  del.set(cols::events::source, std::string_view("TRACK_MGMT")).set(cols::events::track_id, std::int64_t{1});
  del.set(cols::events::reason, std::string_view("EXISTENCE"));
  tap->row(fid::kEvents, del.view());
  gtest::Row warn(fid::kEvents);
  warn.set(cols::events::run, std::int64_t{3}).set(cols::events::t_us, Time{950'000}).set(cols::events::event, std::string_view("WARNING"));
  warn.set(cols::events::source, std::string_view("SENSOR")).set(cols::events::code, std::string_view("W-SAMEBIN"));
  tap->warn("W-SAMEBIN", 950'000, warn.view());

  gtest::FakeView v = busy_view();
  CHECK(obs.before_instant(1'000'000, v) == sim::core::Control::CONTINUE);   // maximum speed: no wait, no publication
  CHECK(take(rig.ch) == nullptr);
  CHECK(obs.at_step(sim::core::StepKind::QUEUE_ITEM, 1'000'000, 1, v) == sim::core::Control::CONTINUE);
  rig.clock.advance(20'000);   // P_snap since the START publication
  obs.after_instant(1'000'000, 1'050'000, v);
  s = take(rig.ch);
  REQUIRE(s != nullptr);
  CHECK(gui::check_snapshot(*s).empty());
  CHECK(s->head.boundary == gui::Boundary::INSTANT);
  CHECK(s->head.t_us == 1'000'000);
  CHECK(s->head.t_next_us == 1'050'000);
  CHECK(s->head.checksum == gui::snapshot_checksum(*s));

  // beam and jobs: running and unstarted[] from the host jobs, never from TimelineView (real TrackIds)
  CHECK(s->beam.state == sim::plugin::BeamState::LOOK);
  CHECK(s->beam.busy_until_us == 1'004'000);
  CHECK(s->beam.occupancy.track_us == 400'000);
  CHECK(s->beam.occupancy.idle_us == 500'000);
  CHECK(s->beam.u_nom == 0.42);
  REQUIRE(s->beam.has_running);
  CHECK(s->beam.running.job.id == 5);
  CHECK(s->beam.running.job.track == 2);
  CHECK(s->beam.running.job.state == sim::plugin::JobState::RUNNING);
  CHECK(s->beam.running.first_dwell_us == 1'002'000);   // s_J + t_sw
  CHECK(s->beam.running.threshold_lin == 9.0);           // eta_k of RunStatic, k = 2
  REQUIRE(s->beam.running.dwells.size() == 2);
  CHECK(s->beam.running.dwells[1].start_us == 1'003'000);
  CHECK(s->beam.running.dwells[1].r_hat_m == 50'001.0);
  REQUIRE(s->unstarted.size() == 2);
  CHECK(s->unstarted[0].id == 6);
  CHECK(s->unstarted[0].track == 3);                     // a CONFIRM job keeps its real TrackId
  CHECK(s->unstarted[0].state == sim::plugin::JobState::PENDING);
  CHECK(s->unstarted[0].exec_us == 3'500);               // the time of the look itself
  CHECK(s->unstarted[1].state == sim::plugin::JobState::RELEASED);

  // tracks with the display init_phase, the upper triangle of P and the class
  REQUIRE(s->tracks.size() == 2);
  const gui::TrackRow& t2 = s->tracks[0];
  CHECK(t2.id == 2);
  CHECK(t2.init_phase == gui::InitPhase::NONE);
  CHECK(s->tracks[1].init_phase == gui::InitPhase::CONFIRMING);
  CHECK(t2.p_exist == 0.875);
  CHECK(t2.x_upd[5] == 6002.0);
  CHECK(t2.p_upd[0] == 0.0);    // (0, 0)
  CHECK(t2.p_upd[5] == 5.0);    // (0, 5)
  CHECK(t2.p_upd[6] == 11.0);   // (1, 1)
  CHECK(t2.p_upd[20] == 55.0);  // (5, 5)
  CHECK(t2.mu[0] == 0.75);
  CHECK(std::isnan(t2.mu[2]));
  CHECK(t2.has_pending);
  CHECK(t2.pending.deadline_us == 3'000'000);
  CHECK(std::strcmp(t2.cls.name, "aircraft") == 0);
  REQUIRE(s->eval_tracks.size() == 2);
  CHECK(s->eval_tracks[0].target_id == 1);
  CHECK(s->eval_tracks[0].has_target());
  CHECK(s->eval_tracks[0].f1_lost);
  CHECK(s->eval_tracks[1].target_id == gui::kNoTargetId);   // world::kNoTarget -> -1 (TargetId 0 is a target)
  CHECK_FALSE(s->eval_tracks[1].has_target());
  CHECK(s->eval_tracks[1].misassoc);

  // truth from the tap's last-truth table with the evaluator's target state
  REQUIRE(s->truth.size() == 1);
  CHECK(gui::cell_as_float(s->truth[0].cells[cols::truth::p_e_m.no - 1]) == 1234.5);
  CHECK(s->truth[0].state == sim::eval::TargetEvalState::FAILED);
  CHECK(s->truth[0].t_in_us == 100'000);
  // ended within GuiParams::track_ended_fade_us = 2 s
  REQUIRE(s->ended.size() == 1);
  CHECK(s->ended[0].id == 1);
  // counters: DEADLINE_MISS separate, names as string indices; plug-in counter name from RunStatic
  REQUIRE(s->counters.counts.size() == 2);
  CHECK(s->counters.counts[1].value == 11);
  CHECK(s->counters.deadline_misses == 2);
  REQUIRE(s->counters.warnings.size() == 1);
  CHECK(s->counters.warnings[0].value == 1);
  REQUIRE(s->counters.plugin_counters.size() == 1);
  CHECK(s->counters.plugin_counters[0].sum == 4.0);
  // the string increment holds every index the tables use
  std::vector<std::string> strings(s->strings.str_head + 1);
  for (const gui::StringEntry& e : s->strings.entries) strings[e.index] = s->strings.bytes.substr(e.offset, e.size);
  CHECK(strings[s->counters.counts[0].name] == "N_TRACKS");
  CHECK(strings[s->counters.plugin_counters[0].name] == "drops");
  CHECK(strings[s->truth[0].cause] == "F2A");
  CHECK(strings[s->ended[0].reason] == "EXISTENCE");
  CHECK(strings[s->counters.warnings[0].name] == "W-SAMEBIN");
  // the running look's part [s_J, t_last) enters the open bin copy: nothing yet at t_last = s_J
  REQUIRE(s->occ_open.size() == 1);
  CHECK(s->occ_open[0].j == 1);
  // rings: the EVENT ring holds the TRACK_DELETE and the WARNING row (console level L3), TRUTH none (m = 20, every 20)
  CHECK(s->ring_head[gui::ring_index(gui::Ring::EVENT)] == 2);
}

TEST_CASE("GuiObserver: STEP_LOOK with the TRACK_ID filter reads LOOK_END from the view (Algorithm 13.5 at_step)",
          "[gui_engine][observer][algorithm-13.5]") {
  Rig rig(1000);
  app::GuiObserver& obs = *rig.obs;
  obs.on_run_start(run_static());
  take(rig.ch);
  gtest::FakeView v = busy_view();
  rig.ch.commands.send(gui::Command{gui::CommandKind::PAUSE, 0, gui::StepFilter::ANY});
  rig.ch.commands.send(gui::Command{gui::CommandKind::STEP_LOOK, 3, gui::StepFilter::TRACK_ID});
  // the first before_instant drains PAUSE then STEP_LOOK and runs on; a LOOK_END of track 2 does not stop it
  CHECK(obs.before_instant(1'000'000, v) == sim::core::Control::CONTINUE);
  v.last_kind = static_cast<std::uint16_t>(sim::core::EventKind::LOOK_END);
  v.last_look = sim::core::FinishedLook{sim::plugin::JobKind::TRACK, 2};
  obs.at_step(sim::core::StepKind::QUEUE_ITEM, 1'000'000, 1, v);
  obs.after_instant(1'000'000, 1'050'000, v);
  int waits = 0;
  rig.clock.on_wait = [&] {   // the render thread: answer the PAUSED wait with STOP
    ++waits;
    rig.ch.commands.send(gui::Command{gui::CommandKind::STOP, 0, gui::StepFilter::ANY});
  };
  CHECK(obs.before_instant(1'050'000, v) == sim::core::Control::CONTINUE);
  CHECK(waits == 0);
  // a LOOK_END of a CONFIRM look of track 3 matches: the next before_instant stops in PAUSED and publishes
  v.last_look = sim::core::FinishedLook{sim::plugin::JobKind::CONFIRM, 3};
  obs.at_step(sim::core::StepKind::QUEUE_ITEM, 1'050'000, 1, v);
  v.last_kind = 0;
  obs.after_instant(1'050'000, 1'100'000, v);
  CHECK(obs.before_instant(1'100'000, v) == sim::core::Control::STOP_USER);
  CHECK(waits == 1);
  const gui::Snapshot* s = take(rig.ch);
  REQUIRE(s != nullptr);
  CHECK(s->head.step_done_seq == 1);   // STEP_REACHED (13.3b.10)
  CHECK(s->head.run_state == gui::RunState::PAUSED);
  CHECK(s->head.t_hold_us == 1'050'000);
  obs.on_run_ending(sim::log::RunStatus::ABORT_USER, v);
  s = take(rig.ch);
  REQUIRE(s != nullptr);
  CHECK(s->head.boundary == gui::Boundary::END);
  REQUIRE(s->head.stop.has_value());
  CHECK_FALSE(s->head.stop->code.has_value());   // 13.1.3: code null, rule STOP_USER
  CHECK(s->head.stop->rule == "STOP_USER");
  CHECK(s->head.stop->message == "STOP_USER: step=-1");   // stopped in before_instant: step -1, t = t_last
  CHECK(s->head.stop->t_us == 1'050'000);
  CHECK(s->occ_open.empty());   // END closes every bin
  CHECK(gui::check_snapshot(*s).empty());
  CHECK(obs.perf().size() == 4);
}

TEST_CASE("GuiObserver: an observer failure stops publishing and tap copying; commands still work (13.1.3)",
          "[gui_engine][observer][13.1.3]") {
  Rig rig;
  app::GuiObserver& obs = *rig.obs;
  obs.on_run_start(run_static());
  take(rig.ch);
  const std::string huge(gui::kStringAreaBytes + 1, 'y');
  gtest::Row big(fid::kEvents);
  big.set(cols::events::run, std::int64_t{3}).set(cols::events::t_us, Time{0}).set(cols::events::event, std::string_view("TRACK_INIT"));
  big.set(cols::events::source, std::string_view("TRACK_MGMT")).set(cols::events::tag, std::string_view(huge));
  obs.tap()->row(fid::kEvents, big.view());
  gtest::FakeView v = busy_view();
  obs.before_instant(0, v);
  rig.clock.advance(50'000);
  obs.after_instant(0, 50'000, v);   // the publication throws inside the content: display_failed
  CHECK(rig.ch.display_failed.load());
  CHECK(obs.failed());
  CHECK(take(rig.ch) == nullptr);
  const std::uint64_t head = obs.gui_tap().ring(gui::Ring::EVENT).head();
  obs.tap()->row(fid::kEvents, big.view());
  CHECK(obs.gui_tap().ring(gui::Ring::EVENT).head() == head);   // no tap copying after the failure
  rig.ch.commands.send(gui::Command{gui::CommandKind::STOP, 0, gui::StepFilter::ANY});
  CHECK(obs.at_step(sim::core::StepKind::DISPATCH, 50'000, 2, v) == sim::core::Control::STOP_USER);
  obs.on_run_ending(sim::log::RunStatus::ABORT_USER, v);
  CHECK(take(rig.ch) == nullptr);   // no END snapshot either; the render side finishes from engine_done (13.3b.10)
  CHECK(obs.perf().size() == 4);
}

TEST_CASE("GuiObserver: perf() of a run that never reached on_run_start (REJECTED) gives the four pacing entries",
          "[gui_engine][observer][13.3b.2]") {
  // CH12 12.7.1 env.perf and CH13 13.3b.2: in v1 the GUI observer supplies gui_lag_w_us_q99, gui_lag_w_us_max,
  // gui_drop_us and gui_timer_res_us, and nothing of the frame measurement deferred by 13.5.1.
  Rig rig;
  const auto perf = rig.obs->perf();
  REQUIRE(perf.size() == 4);
  CHECK(perf[0] == std::pair<std::string, double>{"gui_lag_w_us_q99", 0.0});
  CHECK(perf[1] == std::pair<std::string, double>{"gui_lag_w_us_max", 0.0});
  CHECK(perf[2] == std::pair<std::string, double>{"gui_drop_us", 0.0});
  CHECK(perf[3] == std::pair<std::string, double>{"gui_timer_res_us", 1000.0});
}
