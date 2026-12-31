// SPDX-License-Identifier: MIT
// Engine session and fake run source on two threads (CH13 13.3b.10 event derivation and frame order, 13.3b.6 stores
// and acknowledgements, 13.3b.4 snapshot contract): every snapshot the render side takes is checked.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "gui/model/engine_session.hpp"
#include "gui/model/fake_run.hpp"
#include "gui/model/view_model.hpp"

using namespace sim::gui;
using sim::Time;

namespace {

GuiParams small_rings() {
  GuiParams p;
  p.dwell_ring_size = p.dwell_truth_ring_size = p.look_ring_size = p.det_ring_size = 1024;
  p.event_ring_size = p.eval_ring_size = p.truth_ring_size = 1024;
  return p;
}

FakeRunConfig fake(Time t_end, std::int64_t speed, const GuiParams& gui = small_rings()) {
  FakeRunConfig c;
  c.n_targets = 4;
  c.t_end_us = t_end;
  c.gui = gui;
  c.observer.speed_pm = speed;
  return c;
}

// The render thread: one frame = 13.3b.10 steps (1) to (3), events applied to a state machine.
struct Render {
  EngineSession& s;
  GuiFsm fsm;
  std::vector<GuiEvent> events;
  std::vector<std::string> errors;
  std::uint64_t last_seq = 0;
  int frames = 0;

  explicit Render(EngineSession& session) : s(session) {
    EventAttrs a;
    a.s0_ok = a.valid = a.saved = a.hashes_match = true;
    fsm.apply(GuiEvent::OPEN_SCENARIO, a);
    fsm.apply(GuiEvent::VALIDATION_DONE, a);
    fsm.apply(GuiEvent::START, a);
  }
  void apply(const std::vector<SystemEvent>& ev) {
    for (const SystemEvent& e : ev) {
      events.push_back(e.event);
      fsm.apply(e.event, e.attrs);
    }
  }
  bool frame() {
    ++frames;
    std::vector<SystemEvent> ev;
    const bool done = s.poll_snapshot(ev);
    apply(ev);
    if (const Snapshot* sn = s.snapshot(); sn != nullptr && sn->head.seq != last_seq) {
      last_seq = sn->head.seq;
      const std::string e = check_snapshot(*sn);
      if (!e.empty()) errors.push_back(e);
    }
    if (!done) return false;
    ev.clear();
    s.poll_done(fsm.state(), ev);
    apply(ev);
    return true;
  }
  void until_done(int frame_ms = 1, int limit = 60000) {
    for (int i = 0; i < limit; ++i) {
      if (frame()) return;
      std::this_thread::sleep_for(std::chrono::milliseconds(frame_ms));
    }
    FAIL("the run did not end");
  }
  bool until(const std::function<bool()>& cond, int limit = 20000) {
    for (int i = 0; i < limit; ++i) {
      frame();
      if (cond()) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
  }
};

void check_stores_invariant(const EngineSession& s) {
  const Snapshot* sn = s.snapshot();
  REQUIRE(sn != nullptr);
  for (std::size_t q = 0; q < kRingCount; ++q) {
    INFO("ring " << to_token(static_cast<Ring>(q)));
    CHECK(sn->ring_head[q] == s.stores().rings[q].received() + s.stores().rings[q].missed());  // REQ-GUI-027
  }
}

}  // namespace

TEST_CASE("fake run at maximum speed: START_OK, SCENARIO_END, FINALIZED(OK), every snapshot valid",
          "[gui_shell][session][REQ-GUI-013]") {
  SteadyWallClock clock;
  EngineSession s(clock);
  const FakeRunConfig cfg = fake(5'000'000, 0);
  s.start([cfg](EngineChannels& ch) { return run_fake(ch, cfg); }, cfg.gui, false);
  Render r(s);
  r.until_done();
  CHECK(r.errors.empty());
  REQUIRE(r.events.size() == 3);
  CHECK(r.events[0] == GuiEvent::START_OK);
  CHECK(r.events[1] == GuiEvent::SCENARIO_END);
  CHECK(r.events[2] == GuiEvent::FINALIZED);
  CHECK(r.fsm.state() == GuiState::FINISHED);
  CHECK(s.checksum_errors() == 0);
  CHECK(s.seq_decreases() == 0);
  REQUIRE(s.outcome() != nullptr);
  CHECK(s.outcome()->result.status == RunStatus::OK);
  CHECK(s.outcome()->perf.size() == 4);
  const Snapshot* sn = s.snapshot();
  REQUIRE(sn != nullptr);
  CHECK(sn->head.boundary == Boundary::END);  // I3: the last snapshot reached the render thread before FINALIZED
  CHECK(sn->head.run_state == RunState::FINALIZING);
  CHECK_FALSE(sn->head.stop.has_value());
  check_stores_invariant(s);
  // The stores hold rows of every ring the fake writes, and their string cells resolve.
  for (Ring q : {Ring::DWELL, Ring::LOOK, Ring::EVENT, Ring::TRUTH, Ring::OCC}) CHECK(s.stores()[q].received() > 0);
  const RecordStore& ev = s.stores()[Ring::EVENT];
  REQUIRE(ev.size() > 0);
  CHECK(s.stores().strings.text(ev.row(0)[2]) == "RUN_START");
  CHECK(s.stores().strings.text(ev.row(ev.size() - 1)[2]) == "SCENARIO_END");
  // TV-GUI-002 property on the fake's bins: the closed bins add up to T_end (idle = |B_j| minus the rest).
  const RecordStore& occ = s.stores()[Ring::OCC];
  Time total = 0;
  for (std::size_t i = 0; i < occ.size(); ++i) {
    const OccBin b = occ_from_cells(occ.row(i));
    CHECK(b.j == static_cast<std::int64_t>(i));
    total += b.o.track_us + b.o.init_us + b.o.confirm_us + b.o.search_us + b.o.sw_us + b.o.stop_decision_us +
             b.o.reserved_us + b.o.idle_us;
  }
  CHECK(total == cfg.t_end_us);
  CHECK(sn->beam.occupancy.track_us + sn->beam.occupancy.init_us + sn->beam.occupancy.confirm_us +
            sn->beam.occupancy.search_us + sn->beam.occupancy.idle_us ==
        cfg.t_end_us);
}

TEST_CASE("fake run with dwell lengths by range: rows, waiting looks and occupancy have the length of each look",
          "[gui_shell][session]") {
  SteadyWallClock clock;
  EngineSession s(clock);
  FakeRunConfig cfg = fake(30'000'000, 0, GuiParams{});   // the default rings hold every row of this run
  cfg.n_targets = 16;
  cfg.t_d_us = 5000;
  cfg.dwell_by_range = true;
  s.start([cfg](EngineChannels& ch) { return run_fake(ch, cfg); }, cfg.gui, false);
  Render r(s);
  r.until_done();
  CHECK(r.errors.empty());
  REQUIRE(s.stores().missed_total() == 0);

  // looks.csv columns: task_kind 3, start_us 12, end_us 13, k 19, dwell_us 126.
  const RecordStore& looks = s.stores()[Ring::LOOK];
  std::set<Time> track_lengths, search_lengths;
  Time track_us = 0, search_us = 0;
  for (std::size_t i = 0; i < looks.size(); ++i) {
    const Cell* c = looks.row(i);
    const std::string_view kind = s.stores().strings.text(c[2]);
    const Time used = cell_as_int(c[12]) - cell_as_int(c[11]);
    INFO("look at " << cell_as_int(c[11]));
    CHECK(used == cell_as_int(c[18]) * cell_as_int(c[125]));
    (kind == "SEARCH" ? search_lengths : track_lengths).insert(cell_as_int(c[125]));
    if (kind == "TRACK") track_us += used;
    if (kind == "SEARCH") search_us += used;
  }
  CHECK(track_lengths == std::set<Time>{5000, 10'000, 15'000});
  CHECK(search_lengths == std::set<Time>{5000});

  // dwells.csv columns: start_us 2, end_us 3, task_kind 7, r_hat_m 14. The length follows the range at the release,
  // less than 1 s earlier; the targets fly at up to 300 m/s.
  const RecordStore& dwells = s.stores()[Ring::DWELL];
  std::set<Time> seen;
  for (std::size_t i = 0; i < dwells.size(); ++i) {
    const Cell* c = dwells.row(i);
    const double range = cell_as_float(c[13]);
    if (s.stores().strings.text(c[6]) == "SEARCH" || std::abs(range - 50'000.0) < 500.0 ||
        std::abs(range - 100'000.0) < 500.0)
      continue;
    INFO("dwell at " << cell_as_int(c[1]) << ", range " << range);
    const Time length = cell_as_int(c[2]) - cell_as_int(c[1]);
    CHECK(length == (range < 50'000.0 ? 5000 : range < 100'000.0 ? 10'000 : 15'000));
    seen.insert(length);
  }
  CHECK(seen.size() == 3);

  // The END snapshot: the looks that still wait, and the occupancy of the finished and the running look.
  const Snapshot& end = *s.snapshot();
  REQUIRE(end.head.boundary == Boundary::END);
  std::set<Time> waiting;
  for (const JobRow& j : end.unstarted) waiting.insert(job_dwell_us(j, 0));
  CHECK(waiting == std::set<Time>{5000, 10'000, 15'000});
  if (end.beam.has_running) {
    const JobRow& j = end.beam.running.job;
    (j.kind == JobKindCode::SEARCH ? search_us : track_us) += cfg.t_end_us - j.start_us;
  }
  CHECK(end.beam.occupancy.track_us == track_us);
  CHECK(end.beam.occupancy.search_us == search_us);
}

TEST_CASE("x1 run: PAUSE holds the display time, RESUME continues, STOP ends with ABORT_USER",
          "[gui_shell][session][REQ-GUI-009]") {
  SteadyWallClock clock;
  EngineSession s(clock);
  const FakeRunConfig cfg = fake(60'000'000, 1000);
  s.start([cfg](EngineChannels& ch) { return run_fake(ch, cfg); }, cfg.gui, true);
  Render r(s);
  REQUIRE(r.until([&] { return r.fsm.state() == GuiState::RUNNING && s.snapshot()->head.t_us > 100'000; }));
  s.send(Command{CommandKind::PAUSE, 0, StepFilter::ANY});
  r.fsm.apply(GuiEvent::PAUSE, {});
  REQUIRE(r.until([&] { return s.snapshot()->head.run_state == RunState::PAUSED; }));
  const Time held = display_time(s.snapshot()->head, clock.now_us(), cfg.t_end_us);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  r.frame();
  CHECK(display_time(s.snapshot()->head, clock.now_us(), cfg.t_end_us) == held);
  CHECK(held >= s.snapshot()->head.t_us);  // t_hold is not behind the discrete state
  s.send(Command{CommandKind::RESUME, 0, StepFilter::ANY});
  r.fsm.apply(GuiEvent::RESUME, {});
  REQUIRE(r.until([&] { return s.snapshot()->head.run_state == RunState::RUNNING; }));
  REQUIRE(r.until([&] { return display_time(s.snapshot()->head, clock.now_us(), cfg.t_end_us) > held + 50'000; }));
  EventAttrs yes;
  yes.confirmed = true;
  r.fsm.apply(GuiEvent::STOP, yes);  // row 22
  s.send(Command{CommandKind::STOP, 0, StepFilter::ANY});
  r.until_done();
  CHECK(r.fsm.state() == GuiState::ABORTED);
  REQUIRE(s.outcome() != nullptr);
  CHECK(s.outcome()->result.status == RunStatus::ABORT_USER);
  const SnapshotHeader& h = s.snapshot()->head;
  CHECK(h.boundary == Boundary::END);
  REQUIRE(h.stop.has_value());
  CHECK(h.stop->rule == "STOP_USER");
  CHECK(std::find(r.events.begin(), r.events.end(), GuiEvent::SCENARIO_END) == r.events.end());
  CHECK(r.errors.empty());
  check_stores_invariant(s);
}

TEST_CASE("OUTPUT_EXISTS gives START_FOLDER_EXISTS and no START_OK", "[gui_shell][session]") {
  SteadyWallClock clock;
  EngineSession s(clock);
  FakeRunConfig cfg = fake(1'000'000, 0);
  cfg.reject_output_exists = true;
  s.start([cfg](EngineChannels& ch) { return run_fake(ch, cfg); }, cfg.gui, false);
  Render r(s);
  r.until_done();
  REQUIRE(r.events.size() == 1);
  CHECK(r.events[0] == GuiEvent::START_FOLDER_EXISTS);
  CHECK(r.fsm.state() == GuiState::READY);
  CHECK(s.snapshot() == nullptr);
}

TEST_CASE("a stop error (RunAbort) gives ENGINE_ERROR then FINALIZED without an END snapshot", "[gui_shell][session]") {
  SteadyWallClock clock;
  EngineSession s(clock);
  FakeRunConfig cfg = fake(5'000'000, 0);
  cfg.abort_at_us = 2'000'000;
  s.start([cfg](EngineChannels& ch) { return run_fake(ch, cfg); }, cfg.gui, false);
  Render r(s);
  r.until_done();
  REQUIRE(r.events.size() == 3);
  CHECK(r.events[0] == GuiEvent::START_OK);
  CHECK(r.events[1] == GuiEvent::ENGINE_ERROR);
  CHECK(r.events[2] == GuiEvent::FINALIZED);
  CHECK(r.fsm.state() == GuiState::ABORTED);
  CHECK(s.snapshot()->head.boundary != Boundary::END);
  CHECK(s.outcome()->result.status == RunStatus::ABORT_PLUGIN);
  CHECK(s.outcome()->perf.size() == 4);  // perf() from the RunAbort path
}

TEST_CASE("13.3b.10: a run that ends without any snapshot does not leave the GUI in STARTING", "[gui_shell][session]") {
  SteadyWallClock clock;
  EngineSession s(clock);
  s.start([](EngineChannels& ch) {
            ch.display_failed.store(true);  // the observer failed before its first publication
            return RunOutcome{};            // status OK
          },
          small_rings(), false);
  Render r(s);
  r.until_done();
  REQUIRE(r.events.size() == 2);
  CHECK(r.events[0] == GuiEvent::ENGINE_ERROR);  // row 37 carries STARTING to FINALIZING
  CHECK(r.events[1] == GuiEvent::FINALIZED);
  CHECK(r.fsm.state() == GuiState::FINISHED);
  CHECK(s.display_failed());
}

TEST_CASE("TST-GUI-021 style: small rings at maximum speed with a slow reader count missed records exactly",
          "[gui_shell][session][REQ-GUI-027]") {
  SteadyWallClock clock;
  EngineSession s(clock);
  FakeRunConfig cfg = fake(30'000'000, 0);
  cfg.n_targets = 16;
  s.start([cfg](EngineChannels& ch) { return run_fake(ch, cfg); }, cfg.gui, false);
  Render r(s);
  r.until_done(40);  // a reader every 40 ms
  CHECK(r.errors.empty());
  check_stores_invariant(s);
  std::uint64_t missed = 0;
  for (const RecordStore& st : s.stores().rings) missed += st.missed();
  INFO("missed records " << missed);
  CHECK(s.stores().missed_total() == missed);
}
