// SPDX-License-Identifier: MIT
// Engine-side observer core (CH13 Algorithm 13.5, 13.3b.2, 13.3b.3) driven synchronously with a scripted clock: the
// clock's waits run "render-side" actions (commands) while the lock is released, so every case is deterministic.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include "gui/model/observer_core.hpp"
#include "gui/model/view_model.hpp"

using namespace sim::gui;
using sim::Time;

namespace {

// SCRIPTED-PER-INSTANT-like clock (13.3b.9): the pacing wait jumps to its deadline, each instant adds per_instant, the
// real wait adds its duration. on_wait plays the render thread while the engine waits.
struct ScriptClock final : IWallClock {
  std::int64_t w = 0;
  std::int64_t per_instant = 0;
  std::function<void()> on_wait;
  int pacing_waits = 0;
  int real_waits = 0;
  std::int64_t now_us() const override { return w; }
  void wait_pacing_until_us(std::condition_variable&, std::unique_lock<std::mutex>& lock, std::int64_t w_us) override {
    ++pacing_waits;
    lock.unlock();
    if (on_wait) on_wait();
    lock.lock();
    if (w_us > w) w = w_us;
  }
  void wait_real_for_us(std::condition_variable&, std::unique_lock<std::mutex>& lock, std::int64_t d_us) override {
    ++real_waits;
    lock.unlock();
    if (on_wait) on_wait();
    lock.lock();
    w += d_us;
  }
  void on_instant_processed() override { w += per_instant; }
};

struct Content final : ISnapshotContent {
  bool throw_now = false;
  int fills = 0;
  void fill(Snapshot& s, Boundary, Time) override {
    if (throw_now) throw std::runtime_error("slot allocation failed");
    ++fills;
    for (auto& r : s.rings) {
      r.n_rows = 0;
      r.first_seq = 0;
      r.cells.clear();
    }
  }
};

struct Rig {
  ScriptClock clock;
  EngineChannels ch{clock};
  Content content;
  ObserverConfig cfg;
  std::unique_ptr<ObserverCore> core;
  std::vector<SnapshotHeader> seen;  // every snapshot the "render thread" took
  RunStatic rs;

  explicit Rig(std::int64_t speed = 1000) {
    cfg.speed_pm = speed;
    rs.t_end_us = 10'000'000;
    rs.gui.dwell_ring_size = rs.gui.dwell_truth_ring_size = rs.gui.look_ring_size = rs.gui.det_ring_size = 1024;
    rs.gui.event_ring_size = rs.gui.eval_ring_size = rs.gui.truth_ring_size = 1024;
    core = std::make_unique<ObserverCore>(ch, content, cfg);
  }
  bool take() {  // render side: acquire the latest snapshot if there is a new one
    bool fresh = false;
    const Snapshot* s = ch.snapshots.acquire_latest(&fresh);
    if (fresh) seen.push_back(s->head);
    return fresh;
  }
  void send(CommandKind k, std::int64_t arg = 0, StepFilter f = StepFilter::ANY) { ch.commands.send(Command{k, arg, f}); }
  // One instant at t: before_instant, one queue-item step, after_instant (next instant t + dt).
  bool instant(Time t, Time dt, const FinishedLook* look = nullptr) {
    if (core->before_instant(t)) return true;
    if (core->at_step(true, t, 1, look)) return true;
    core->after_instant(t, t + dt);
    return false;
  }
};

}  // namespace

TEST_CASE("START snapshot: header, RunStatic copy, t_next_us = 0", "[gui_shell][observer]") {
  Rig r;
  r.core->on_run_start(r.rs);
  REQUIRE(r.take());
  const SnapshotHeader& h = r.seen.back();
  CHECK(h.seq == 1);
  CHECK(h.boundary == Boundary::START);
  CHECK(h.run_state == RunState::RUNNING);
  CHECK(h.t_us == -1);
  CHECK(h.t_next_us == 0);
  REQUIRE(h.run_static != nullptr);
  CHECK(h.run_static != &r.rs);  // an owned copy
  CHECK(h.run_static->t_end_us == 10'000'000);
}

TEST_CASE("13.3b.3: PERIODIC publications every P_snap, skipped while FRESH is set", "[gui_shell][observer][REQ-GUI-013]") {
  Rig r(0);  // maximum speed: no pacing wait
  r.core->on_run_start(r.rs);
  REQUIRE(r.take());
  r.clock.per_instant = 1000;  // 1 ms of wall time per instant
  for (Time t = 0; t < 200'000; t += 1000) REQUIRE_FALSE(r.instant(t, 1000));
  // 200 instants = 200 ms of wall time; nobody read: one PERIODIC publication, every later one skipped.
  CHECK(r.core->published() == 2);
  CHECK(r.core->periodic_skipped() > 0);
  CHECK(r.clock.pacing_waits == 0);
  CHECK(r.clock.real_waits == 0);  // REQ-GUI-005: no wait on the engine thread while the reader is away
  REQUIRE(r.take());
  CHECK(r.seen[1].wall_us - r.seen[0].wall_us == r.cfg.snapshot_period_us);  // the first instant P_snap after START
  for (Time t = 200'000; t < 400'000; t += 1000) {
    REQUIRE_FALSE(r.instant(t, 1000));
    r.take();  // a reader every instant: a publication at the first instant P_snap after the one before
  }
  REQUIRE(r.seen.size() > 4);
  for (std::size_t i = 3; i < r.seen.size(); ++i) CHECK(r.seen[i].wall_us - r.seen[i - 1].wall_us == r.cfg.snapshot_period_us);
  for (std::size_t i = 1; i < r.seen.size(); ++i) CHECK(r.seen[i].seq > r.seen[i - 1].seq);
}

TEST_CASE("TV-GUI-004 C3b through the observer: PAUSE inside an instant", "[gui_shell][observer][TV-GUI-004][TST-GUI-008]") {
  Rig r(1000);
  r.core->on_run_start(r.rs);
  r.take();
  // x1 with the clock on the instant grid: w = t at each instant, so H(w) = t and nothing waits.
  for (Time t = 0; t <= 600'000; t += 50'000) {
    r.clock.w = t;
    REQUIRE_FALSE(r.instant(t, 50'000));
  }
  r.clock.w = 650'000;
  REQUIRE_FALSE(r.core->before_instant(650'000));
  r.clock.w = 655'000;
  r.send(CommandKind::PAUSE);
  REQUIRE_FALSE(r.core->at_step(true, 650'000, 1, nullptr));  // drained here: t_hold = t_disp with t_n := t = 649 999
  r.core->after_instant(650'000, 700'000);
  int waits = 0;
  r.clock.on_wait = [&] {
    if (++waits == 1) {
      r.take();
      r.send(CommandKind::RESUME);
    }
  };
  REQUIRE_FALSE(r.core->before_instant(700'000));
  REQUIRE_FALSE(r.seen.empty());
  const SnapshotHeader& paused = r.seen.back();
  CHECK(paused.run_state == RunState::PAUSED);
  CHECK(paused.t_us == 650'000);
  CHECK(paused.t_hold_us == 650'000);  // max(649 999, t_last) after the instant (TV-GUI-004 C3b)
  CHECK(r.core->anchor().t_a == 650'000);  // RESUME: (t_a, w_a) = (t_hold, w)
}

TEST_CASE("STEP_EVENT stops at the next step boundary with a STEP snapshot", "[gui_shell][observer][REQ-GUI-013]") {
  Rig r(0);
  r.core->on_run_start(r.rs);
  r.take();
  REQUIRE_FALSE(r.instant(0, 1000));
  r.send(CommandKind::PAUSE);
  int phase = 0;
  r.clock.on_wait = [&] {
    r.take();
    if (phase == 0) {
      r.send(CommandKind::STEP_EVENT);
    } else if (phase == 1) {
      r.send(CommandKind::RESUME);
    }
    ++phase;
  };
  REQUIRE_FALSE(r.core->before_instant(1000));  // pauses, then STEP_EVENT leaves the wait
  REQUIRE_FALSE(r.core->at_step(true, 1000, 1, nullptr));  // stops here, publishes STEP, waits, RESUME
  bool step_seen = false;
  for (const SnapshotHeader& h : r.seen) {
    if (h.boundary != Boundary::STEP) continue;
    step_seen = true;
    CHECK(h.t_us == 1000);
    CHECK(h.step_in_instant == 1);
    CHECK(h.step_done_seq == 1);
    CHECK(h.run_state == RunState::PAUSED);
    CHECK(h.t_hold_us == 1000);
  }
  CHECK(step_seen);
}

TEST_CASE("An interrupted step holds the last displayed boundary before an unobserved instant",
          "[gui_shell][observer]") {
  Rig r;
  r.core->on_run_start(r.rs);
  r.take();
  REQUIRE_FALSE(r.instant(0, 1000));
  r.clock.w = 900;
  r.send(CommandKind::PAUSE);
  int waits = 0;
  r.clock.on_wait = [&] {
    r.take();
    if (waits++ == 0) {
      r.send(CommandKind::STEP_LOOK, 7, StepFilter::TRACK_ID);
      r.send(CommandKind::PAUSE);
    } else {
      r.send(CommandKind::RESUME);
    }
  };
  REQUIRE_FALSE(r.core->before_instant(1000));
  const auto interrupt = std::find_if(r.seen.begin(), r.seen.end(), [](const auto& h) {
    return h.step_interrupt_seq == 1;
  });
  REQUIRE(interrupt != r.seen.end());
  CHECK(interrupt->step_done_seq == 0);
  CHECK(interrupt->t_us == 0);
  CHECK(interrupt->t_hold_us == 900);
  CHECK(display_time(*interrupt, r.clock.w, r.rs.t_end_us) == interrupt->t_hold_us);
}

TEST_CASE("STEP_LOOK with the TRACK_ID filter stops after the matching LOOK_END instant", "[gui_shell][observer]") {
  Rig r(0);
  r.core->on_run_start(r.rs);
  r.take();
  REQUIRE_FALSE(r.instant(0, 1000));
  r.send(CommandKind::PAUSE);
  int phase = 0;
  r.clock.on_wait = [&] {
    r.take();
    if (phase++ == 0) r.send(CommandKind::STEP_LOOK, 7, StepFilter::TRACK_ID);
  };
  REQUIRE_FALSE(r.core->before_instant(1000));  // PAUSED, then STEP_LOOK
  const FinishedLook other{JobKindCode::TRACK, 3};
  const FinishedLook search{JobKindCode::SEARCH, 0};
  const FinishedLook mine{JobKindCode::CONFIRM, 7};
  REQUIRE_FALSE(r.core->at_step(true, 1000, 1, &other));
  r.core->after_instant(1000, 2000);
  REQUIRE_FALSE(r.instant(2000, 1000, &search));
  r.take();
  const std::uint64_t before = r.seen.back().step_done_seq;
  REQUIRE_FALSE(r.core->before_instant(3000));
  REQUIRE_FALSE(r.core->at_step(true, 3000, 1, &mine));
  r.core->after_instant(3000, 4000);
  r.clock.on_wait = [&] {
    r.take();
    r.send(CommandKind::STOP);
  };
  CHECK(r.core->before_instant(4000));  // the step ends here (PAUSED), then STOP
  bool found = false;
  for (const SnapshotHeader& h : r.seen) {
    if (h.step_done_seq == before + 1 && h.run_state == RunState::PAUSED) {
      found = true;
      CHECK(h.t_us == 3000);
      CHECK(h.t_hold_us == 3000);
    }
  }
  CHECK(found);
}

TEST_CASE("REQ-GUI-012: lag above L_max re-anchors and adds to Lambda_drop", "[gui_shell][observer][REQ-GUI-012][TST-GUI-008]") {
  Rig r(1000);
  r.cfg.max_lag_us = 250'000;
  r.core = std::make_unique<ObserverCore>(r.ch, r.content, r.cfg);
  r.core->on_run_start(r.rs);
  r.clock.per_instant = 2000;  // 2 ms of wall time per 1 ms instant: the run falls behind
  std::int64_t prev_drop = 0;
  std::int64_t sum_lag_s_at_reanchor = 0;
  for (Time t = 0; t < 2'000'000; t += 1000) {
    const std::int64_t w = r.clock.w;
    const pacing::Anchor a = r.core->anchor();
    const std::uint64_t n_before = r.core->reanchors();
    REQUIRE_FALSE(r.instant(t, 1000));
    if (r.core->reanchors() != n_before) {
      const pacing::Lag l = pacing::lag(a, 1000, w, t, 250'000);
      CHECK(l.lag_w > 250'000);  // every re-anchor had Lambda_w > L_max
      sum_lag_s_at_reanchor += l.lag_s;
      CHECK(r.core->drop_us() - prev_drop == l.lag_s);
      prev_drop = r.core->drop_us();
    }
    r.take();
  }
  CHECK(r.core->reanchors() >= 3);  // the case must happen at least once
  CHECK(r.core->drop_us() == sum_lag_s_at_reanchor);  // REQ-GUI-041
  const PerfEntries perf = r.core->perf();   // the pacing entries of 13.3b.2, the only env.perf entries of v1
  REQUIRE(perf.size() == 4);
  CHECK(perf[0].first == "gui_lag_w_us_q99");
  CHECK(perf[1].first == "gui_lag_w_us_max");
  CHECK(perf[1].second > 250'000.0);
  CHECK(perf[2].first == "gui_drop_us");
  CHECK(perf[2].second == static_cast<double>(sum_lag_s_at_reanchor));
  CHECK(perf[3].first == "gui_timer_res_us");
}

TEST_CASE("STOP: run.stop rules of 13.1.3 for before_instant and at_step", "[gui_shell][observer][REQ-GUI-009]") {
  SECTION("before_instant: t = last processed instant, step -1") {
    Rig r(0);
    r.core->on_run_start(r.rs);
    REQUIRE_FALSE(r.instant(0, 5000));
    REQUIRE_FALSE(r.instant(5000, 5000));
    r.send(CommandKind::STOP);
    CHECK(r.core->before_instant(10'000));
    r.core->on_run_ending(RunStatus::ABORT_USER);
    r.take();
    const SnapshotHeader& h = r.seen.back();
    CHECK(h.boundary == Boundary::END);
    CHECK(h.run_state == RunState::FINALIZING);
    REQUIRE(h.stop.has_value());
    CHECK(h.stop->t_us == 5000);
    CHECK_FALSE(h.stop->code.has_value());
    CHECK(h.stop->rule == "STOP_USER");
    CHECK(h.stop->message == "STOP_USER: step=-1");
  }
  SECTION("at_step: the instant in progress and its step number") {
    Rig r(0);
    r.core->on_run_start(r.rs);
    REQUIRE_FALSE(r.core->before_instant(0));
    r.send(CommandKind::STOP);
    CHECK(r.core->at_step(false, 0, 2, nullptr));
    r.core->on_run_ending(RunStatus::ABORT_USER);
    r.take();
    REQUIRE(r.seen.back().stop.has_value());
    CHECK(r.seen.back().stop->t_us == 0);
    CHECK(r.seen.back().stop->message == "STOP_USER: step=2");
  }
  SECTION("SCENARIO_END: END snapshot without stop") {
    Rig r(0);
    r.core->on_run_start(r.rs);
    REQUIRE_FALSE(r.instant(0, 1000));
    r.core->on_run_ending(RunStatus::OK);
    r.take();
    CHECK(r.seen.back().boundary == Boundary::END);
    CHECK_FALSE(r.seen.back().stop.has_value());
  }
}

TEST_CASE("observer failure: display_failed, no more snapshots, commands still work", "[gui_shell][observer]") {
  Rig r(0);
  r.core->on_run_start(r.rs);
  REQUIRE(r.take());
  r.content.throw_now = true;
  r.clock.per_instant = 20'000;
  REQUIRE_FALSE(r.instant(0, 1000));  // the PERIODIC publication fails
  CHECK(r.core->failed());
  CHECK(r.ch.display_failed.load());
  const std::uint64_t n = r.core->published();
  REQUIRE_FALSE(r.instant(1000, 1000));
  CHECK(r.core->published() == n);
  r.send(CommandKind::STOP);
  CHECK(r.core->before_instant(2000));  // STOP still reaches the engine
  CHECK(r.core->perf().size() == 4);   // perf() after a failure must not throw
}

TEST_CASE("SET_SPEED while running re-anchors at t_disp (EQ-13-012)", "[gui_shell][observer][TV-GUI-004][TST-GUI-008]") {
  Rig r(1000);
  r.core->on_run_start(r.rs);
  r.clock.w = 1'000'000;
  REQUIRE_FALSE(r.core->before_instant(0));  // anchor (0, 1 000 000)
  REQUIRE_FALSE(r.core->at_step(true, 0, 1, nullptr));
  r.core->after_instant(0, 150'000);
  r.clock.w = 1'150'000;
  REQUIRE_FALSE(r.instant(150'000, 100'000));
  r.clock.w = 1'200'000;
  r.send(CommandKind::SET_SPEED, 10'000);
  REQUIRE_FALSE(r.core->before_instant(250'000));  // TV-GUI-004 C2: new anchor (200 000, 1 200 000)
  CHECK(r.core->anchor().t_a == 200'000);
  CHECK(r.core->anchor().w_a == 1'200'000);
  CHECK(r.core->speed_pm() == 10'000);
}

TEST_CASE("lag samples: nearest-rank quantiles (CH11 EQ-11-041) across a bin block and above the exact range",
          "[gui_shell][observer][13.3b.2]") {
  SampleHistogram h(512);   // 1 us bins for 0 - 511, blocks of 256 bins, a sorted list from 512 on
  CHECK(h.quantile(0.99) == 0);   // no sample
  for (const std::int64_t v : {std::int64_t{300}, std::int64_t{2000}, std::int64_t{5}, std::int64_t{-3},
                               std::int64_t{1000}, std::int64_t{300}}) {
    h.add(v);
  }
  // Sorted samples 0 (the negative one), 5, 300, 300, 1000, 2000; Q_p is element ceil(6 p).
  CHECK(h.quantile(0.1) == 0);      // ceil(0.6) = 1
  CHECK(h.quantile(0.5) == 300);    // ceil(3) = 3
  CHECK(h.quantile(0.6) == 300);    // ceil(3.6) = 4
  CHECK(h.quantile(0.8) == 1000);   // ceil(4.8) = 5
  CHECK(h.quantile(0.99) == 2000);  // ceil(5.94) = 6
  CHECK(h.max() == 2000);
}
