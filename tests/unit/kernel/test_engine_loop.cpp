// SPDX-License-Identifier: MIT
// INF-EVENTQ-v1 processing loop (CH03 Algorithm 3.3a/3.3b, 3.4) through the kernel/handler boundary of CH02 2.4.1,
// driven by stub handlers: TV-EXE-005 (REQ-EXE-007, REQ-EXE-008), the closed-loop cycle with t_sw > 0, the ctrl rule
// (REQ-EXE-035), the limits (REQ-EXE-012), the observer call points (CH13 Algorithm 13.1) and the enqueue rules.
#include "core/engine.hpp"  // first: the header must be self-contained

#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/errors.hpp"
#include "kernel_test_util.hpp"

using sim::Time;
using sim::core::DispatchResult;
using sim::core::Engine;
using sim::core::EngineLimits;
using sim::core::EventKind;
using sim::core::QueueItem;
using sim::core::RunAbort;

namespace {

constexpr EngineLimits kDefaultLimits = sim::core::kEngineLimits;  // the limits of a run (CH03 3.3)

enum class Kind { TRACK, INIT, CONFIRM, SEARCH };

struct Job {
  Kind kind;
  std::uint64_t track;
  Time k;
  Time release;
  Time deadline;
};

struct Row {
  Time t;
  std::string action;
  std::string key;
  std::string effect;
  bool operator==(const Row&) const = default;
};

// Stand-in for RunContext with the handler rules of CH03 3.3.7 (TV-EXE-005). The physics of every handler is
// replaced by those rules; dispatch is the host NP-EDF of EQ-08-013 with the L2 key (0, 0), START_LOOK enqueues the
// dwells and LOOK_END of EQ-03-010 (CH08 Algorithm 8.5).
class LoopStub : public sim::core::IEngineHandlers {
 public:
  LoopStub(Time t_end, Time t_sw, Time t_d) : t_end_(t_end), t_sw_(t_sw), t_d_(t_d) {}
  void attach(Engine& e) { eng_ = &e; }

  bool stale(const QueueItem&) const override { return false; }
  bool wakes_control(const QueueItem& e) const override { return sim::core::wakes_control_class(e.key.cls); }

  void handle(const QueueItem& e) override {
    const Time t = e.key.t_us;
    REQUIRE(eng_->now() == t);
    std::string effect;
    switch (static_cast<EventKind>(e.kind)) {
      case EventKind::LOOK_END: {
        beam_free_ = true;
        const Job& j = jobs.at(e.a);
        if (e.a == delete_job) {  // miss, existence below threshold: the track is deleted
          put(EventKind::HOOK_LOOK_COMPLETE, t, j.track);
          put(EventKind::HOOK_TRACK_DELETED, t, j.track);
          effect = "TRACK_DELETE(" + std::to_string(j.track) + ", EXISTENCE)";
        } else if (j.kind == Kind::TRACK) {  // hooks only for TRACK looks (CH08 8.6a.2)
          put(EventKind::HOOK_LOOK_COMPLETE, t, j.track);
          effect = "HOOK_LOOK_COMPLETE(" + std::to_string(j.track) + ")";
        }
        break;
      }
      case EventKind::EVAL_TICK:
      case EventKind::TM_TICK:
        if (t + 50000 <= t_end_) put(static_cast<EventKind>(e.kind), t + 50000, 0);
        effect = "next";
        break;
      case EventKind::CUE: {
        const std::uint64_t tid = next_track++;
        put(EventKind::TRACK_INIT, t, tid);
        effect = "target " + std::to_string(sim::core::target_of(e.key)) + " -> TrackId " + std::to_string(tid);
        break;
      }
      case EventKind::TRACK_INIT: {
        const std::uint64_t id = next_job++;
        jobs[id] = Job{Kind::INIT, sim::core::target_of(e.key), 2, t, t + 200000};
        put(EventKind::JOB_RELEASE, t, id, id);
        effect = "JobId " + std::to_string(id);
        break;
      }
      case EventKind::PLUGIN_TIMER:
        if (first_timer) {  // L1 timer: request a look of track 3
          first_timer = false;
          const std::uint64_t id = next_job++;
          jobs[id] = Job{Kind::TRACK, 3, 2, t, t + 100000};
          put(EventKind::JOB_RELEASE, t, id, id);
          effect = "track 3 JobId " + std::to_string(id) + " d=" + std::to_string(t + 100000);
        } else {
          effect = "no request";
        }
        break;
      case EventKind::JOB_RELEASE:
        ready.push_back(e.a);
        effect = "ready";
        break;
      default:
        break;
    }
    log.push_back({t, kt::name_of(e), kt::key_text(e), effect});
  }

  DispatchResult dispatch(Time t) override {
    REQUIRE(eng_->now() == t);
    dispatch_calls.push_back(t);
    if (!beam_free_) return DispatchResult::BEAM_BUSY;
    if (ready.empty()) return DispatchResult::NOT_STARTED;
    // (deadline, release, JobId) lexicographic minimum: EQ-08-013 with key (0, 0) for every job
    std::size_t best = 0;
    for (std::size_t i = 1; i < ready.size(); ++i) {
      const Job& a = jobs.at(ready[i]);
      const Job& b = jobs.at(ready[best]);
      if (std::tuple(a.deadline, a.release, ready[i]) < std::tuple(b.deadline, b.release, ready[best])) best = i;
    }
    const std::uint64_t id = ready[best];
    ready.erase(ready.begin() + static_cast<std::ptrdiff_t>(best));
    start_look(id, t);
    log.push_back({t, "dispatch", "-", "JobId " + std::to_string(id)});
    return DispatchResult::STARTED;
  }

  bool idle_hook_due(Time) override {
    if (idle_called_) return false;
    idle_called_ = true;
    return has_l2;
  }

  void call_idle_hook(Time t) override {
    std::string effect;
    if (first_idle) {  // the first on_beam_idle sets an L2 timer 5000 us later
      first_idle = false;
      put(EventKind::PLUGIN_TIMER, t + 5000, 0, /*tag*/ 1, /*layer L2*/ 2);
      effect = "timer " + std::to_string(t + 5000);
    }
    idle_calls.push_back(t);
    log.push_back({t, "on_beam_idle", "-", effect});
  }

  const sim::core::EngineReadView& read_view() const override { return view_; }

  void put(EventKind k, Time t, std::uint64_t target, std::uint64_t a = 0, std::uint64_t b = 0) {
    eng_->enqueue(kt::item(k, t, target, a, b));
  }

  // START_LOOK (CH08 Algorithm 8.5, CH03 Algorithm 3.4 steps 2-5): dwells at t0 + t_sw + i t_d, LOOK_END at
  // t0 + t_sw + k t_d with target TrackId (JobId for SEARCH), payload a = JobId, b = t_s (CH02 2.3.2a).
  void start_look(std::uint64_t id, Time t0) {
    const Job& j = jobs.at(id);
    const Time ts = t0 + t_sw_;
    for (Time i = 0; i < j.k; ++i)
      put(EventKind::DWELL_START, ts + i * t_d_, static_cast<std::uint64_t>(i), static_cast<std::uint64_t>(i));
    put(EventKind::LOOK_END, ts + j.k * t_d_, j.kind == Kind::SEARCH ? id : j.track, id, static_cast<std::uint64_t>(ts));
    beam_free_ = false;
    idle_called_ = false;
  }

  void set_beam_busy() { beam_free_ = false; }

  std::map<std::uint64_t, Job> jobs;
  std::vector<std::uint64_t> ready;
  std::uint64_t next_track = 4;
  std::uint64_t next_job = 10;
  std::uint64_t delete_job = 0;
  bool first_timer = true;
  bool first_idle = true;
  bool has_l2 = true;
  std::vector<Row> log;
  std::vector<Time> dispatch_calls;
  std::vector<Time> idle_calls;

 private:
  Engine* eng_ = nullptr;
  Time t_end_;
  Time t_sw_;
  Time t_d_;
  bool beam_free_ = true;
  bool idle_called_ = false;
  kt::NullReadView view_;
};

// Initial state of CH03 3.3.7: t_d 1000, t_sw 0, T_end 2 000 000; job 9 of track 2 (TRACK, k = 2) ends at 1 000 000
// with the beam in LOOK; TrackId counter 4, JobId counter 10; queue items seq 1-7.
void seed_tv005(LoopStub& s, Engine& eng) {
  s.attach(eng);
  s.jobs[9] = Job{Kind::TRACK, 2, 2, 0, 0};
  s.delete_job = 9;
  s.set_beam_busy();
  s.put(EventKind::LOOK_END, 1000000, 2, 9, 998000);
  s.put(EventKind::EVAL_TICK, 1000000, 0);
  s.put(EventKind::CUE, 1000000, 3);
  s.put(EventKind::CUE, 1000000, 1);
  s.put(EventKind::TM_TICK, 1000000, 0);
  s.put(EventKind::PLUGIN_TIMER, 1000000, 0, /*tag*/ 0, /*layer L1*/ 1);
  s.put(EventKind::SCENARIO_END, 2000000, 0);
}

// CH03 3.3.7 expected record (rows 1-28). The effect strings are this stub's spelling of the "effect" column.
const std::vector<Row> kTv005 = {
    {1000000, "LOOK_END", "2/0/2/1", "TRACK_DELETE(2, EXISTENCE)"},
    {1000000, "EVAL_TICK", "3/0/0/2", "next"},
    {1000000, "HOOK_LOOK_COMPLETE", "4/0/2/8", ""},
    {1000000, "HOOK_TRACK_DELETED", "4/1/2/9", ""},
    {1000000, "CUE", "5/0/1/4", "target 1 -> TrackId 4"},
    {1000000, "CUE", "5/0/3/3", "target 3 -> TrackId 5"},
    {1000000, "TRACK_INIT", "5/1/4/11", "JobId 10"},
    {1000000, "TRACK_INIT", "5/1/5/12", "JobId 11"},
    {1000000, "TM_TICK", "6/4/0/5", "next"},
    {1000000, "PLUGIN_TIMER", "6/5/0/6", "track 3 JobId 12 d=1100000"},
    {1000000, "JOB_RELEASE", "7/0/10/13", "ready"},
    {1000000, "JOB_RELEASE", "7/0/11/14", "ready"},
    {1000000, "JOB_RELEASE", "7/0/12/16", "ready"},
    {1000000, "dispatch", "-", "JobId 12"},
    {1000000, "DWELL_START", "8/0/0/17", ""},
    {1001000, "DWELL_START", "8/0/1/18", ""},
    {1002000, "LOOK_END", "2/0/3/19", "HOOK_LOOK_COMPLETE(3)"},
    {1002000, "HOOK_LOOK_COMPLETE", "4/0/3/20", ""},
    {1002000, "dispatch", "-", "JobId 10"},
    {1002000, "DWELL_START", "8/0/0/21", ""},
    {1003000, "DWELL_START", "8/0/1/22", ""},
    {1004000, "LOOK_END", "2/0/4/23", ""},
    {1004000, "dispatch", "-", "JobId 11"},
    {1004000, "DWELL_START", "8/0/0/24", ""},
    {1005000, "DWELL_START", "8/0/1/25", ""},
    {1006000, "LOOK_END", "2/0/5/26", ""},
    {1006000, "on_beam_idle", "-", "timer 1011000"},
    {1011000, "PLUGIN_TIMER", "6/5/0/27", "no request"},
};

}  // namespace

TEST_CASE("TV-EXE-005 one-instant loop and idle hook", "[kernel][loop][TV-EXE-005][TST-EXE-006]") {
  LoopStub s(2000000, 0, 1000);
  kt::RecordingObserver obs;
  Engine eng(kDefaultLimits, s, &obs);
  CHECK(eng.now() == -1);
  seed_tv005(s, eng);
  REQUIRE(eng.run() == sim::core::EndState::SCENARIO_END);
  CHECK(eng.now() == 2000000);

  REQUIRE(s.log.size() >= kTv005.size());
  for (std::size_t i = 0; i < kTv005.size(); ++i) {
    INFO("TV-EXE-005 row " << (i + 1));
    CHECK(s.log[i] == kTv005[i]);
  }
  // Effects that the expected record shows as "next round (seq 10/15)": the queue still holds those items after
  // 1 011 000 and they are the next ones processed (CH03 3.3.7, first bullet under the table).
  REQUIRE(s.log.size() > kTv005.size() + 1);
  CHECK(s.log[28] == Row{1050000, "EVAL_TICK", "3/0/0/10", "next"});
  CHECK(s.log[29] == Row{1050000, "TM_TICK", "6/4/0/15", "next"});
  CHECK(s.log.back() == Row{2000000, "SCENARIO_END", "9/0/0/7", ""});
  CHECK(s.log.size() == 28 + 2 * 20 + 1);  // 1 050 000 .. 2 000 000: EVAL_TICK and TM_TICK at 20 grid points

  // REQ-EXE-008: on_beam_idle once, at 1 006 000; not again after the timer at 1 011 000 or later.
  CHECK(s.idle_calls == std::vector<Time>{1006000});

  // CH03 3.3.7 [INFO]: steps per instant. at_step reports the step number after each counted step except stale
  // items and SCENARIO_END, so its largest value is the instant's step count here.
  const std::map<Time, std::int64_t> want = {{1000000, 15}, {1001000, 1}, {1002000, 4}, {1003000, 1},
                                             {1004000, 3},  {1005000, 1}, {1006000, 4}, {1011000, 2}};
  for (const auto& [t, n] : want) {
    INFO("instant " << t);
    CHECK(obs.max_step(t) == n);
  }
  // The four steps of 1 006 000 are LOOK_END, dispatch, on_beam_idle, second dispatch.
  std::vector<sim::core::StepKind> k1006;
  for (const kt::StepRecord& r : obs.steps)
    if (r.t == 1006000) k1006.push_back(r.kind);
  CHECK(k1006 == std::vector<sim::core::StepKind>{sim::core::StepKind::QUEUE_ITEM, sim::core::StepKind::DISPATCH,
                                                  sim::core::StepKind::IDLE_HOOK, sim::core::StepKind::DISPATCH});
  // A DWELL_START-only instant has no dispatch call at all (ctrl stays false).
  for (Time t : s.dispatch_calls) {
    CHECK(t != 1001000);
    CHECK(t != 1003000);
    CHECK(t != 1005000);
  }
  // after_instant: every instant but the SCENARIO_END one, with the next key time.
  REQUIRE(!obs.after.empty());
  CHECK(obs.after.front().t == 1000000);
  CHECK(obs.after.front().t_next == 1001000);
  CHECK(obs.after[7].t == 1011000);
  CHECK(obs.after[7].t_next == 1050000);
  CHECK(obs.after.back().t == 2000000 - 50000);
  CHECK(obs.after.back().t_next == 2000000);
  CHECK(obs.before.back() == 2000000);
}

TEST_CASE("TV-EXE-005 record does not depend on the observer", "[kernel][loop][TV-EXE-005][TST-EXE-006]") {
  LoopStub a(2000000, 0, 1000);
  Engine ea(kDefaultLimits, a, nullptr);
  seed_tv005(a, ea);
  ea.run();
  LoopStub b(2000000, 0, 1000);
  kt::RecordingObserver obs;
  Engine eb(kDefaultLimits, b, &obs);
  seed_tv005(b, eb);
  eb.run();
  CHECK(a.log == b.log);
  CHECK(a.dispatch_calls == b.dispatch_calls);
}

TEST_CASE("Every observer call gets the read view of the handlers, before_instant included",
          "[kernel][loop][observer]") {
  LoopStub s(2000000, 0, 1000);
  kt::RecordingObserver obs;
  Engine eng(kDefaultLimits, s, &obs);
  seed_tv005(s, eng);
  REQUIRE(eng.run() == sim::core::EndState::SCENARIO_END);
  REQUIRE(obs.views.size() == obs.before.size() + obs.steps.size() + obs.after.size());
  REQUIRE_FALSE(obs.before.empty());
  for (const sim::core::EngineReadView* v : obs.views) CHECK(v == &s.read_view());
}

TEST_CASE("Stop from before_instant reports the last finished instant and step -1", "[kernel][loop][observer]") {
  LoopStub s(2000000, 0, 1000);
  kt::RecordingObserver obs;
  obs.stop_before_time = 1050000;  // the instant after the TV-EXE-005 record
  Engine eng(kDefaultLimits, s, &obs);
  seed_tv005(s, eng);
  REQUIRE(eng.run() == sim::core::EndState::STOPPED_BY_OBSERVER);
  CHECK(eng.stop_point().t_us == 1011000);
  CHECK(eng.stop_point().step_in_instant == -1);
  CHECK(s.log == kTv005);  // exactly the expected record, nothing after 1 011 000
  CHECK(eng.queue_size() == 3);  // EVAL_TICK and TM_TICK at 1 050 000, SCENARIO_END
  CHECK(eng.next_time() == 1050000);
  const sim::core::StopRecord r = sim::core::stop_of_user(eng.stop_point().t_us, eng.stop_point().step_in_instant);
  CHECK(r.message.view() == "STOP_USER: step=-1");
}

TEST_CASE("Stop from before_instant of the first instant: t = -1", "[kernel][loop][observer]") {
  LoopStub s(2000000, 0, 1000);
  kt::RecordingObserver obs;
  obs.stop_before_time = 0;
  Engine eng(kDefaultLimits, s, &obs);
  seed_tv005(s, eng);
  REQUIRE(eng.run() == sim::core::EndState::STOPPED_BY_OBSERVER);
  CHECK(eng.stop_point().t_us == -1);
  CHECK(eng.stop_point().step_in_instant == -1);
  CHECK(eng.now() == -1);
  CHECK(s.log.empty());
}

TEST_CASE("Stop from at_step: the instant and step of that call", "[kernel][loop][observer]") {
  LoopStub s(2000000, 0, 1000);
  kt::RecordingObserver obs;
  obs.stop_at_time = 1000000;
  obs.stop_at_step = 14;  // the dispatch of job 12
  Engine eng(kDefaultLimits, s, &obs);
  seed_tv005(s, eng);
  REQUIRE(eng.run() == sim::core::EndState::STOPPED_BY_OBSERVER);
  CHECK(eng.stop_point().t_us == 1000000);
  CHECK(eng.stop_point().step_in_instant == 14);
  CHECK(obs.steps.back().kind == sim::core::StepKind::DISPATCH);
  REQUIRE(s.log.size() == 14);  // the DWELL_START of row 15 is not processed
  CHECK(s.log.back().action == "dispatch");
  CHECK(obs.after.empty());  // no after_instant for the stopped instant
  CHECK(sim::core::stop_of_user(1000000, 14).message.view() == "STOP_USER: step=14");
}

TEST_CASE("Algorithm 3.4 closed-loop cycle with t_sw > 0", "[kernel][loop][cycle]") {
  // One TRACK job (k = 3) released at 0; t_sw = 300, t_d = 1000, T_end = 10 000.
  LoopStub s(10000, 300, 1000);
  s.first_timer = false;  // the L2 timer requests nothing
  kt::RecordingObserver obs;
  Engine eng(kDefaultLimits, s, &obs);
  s.attach(eng);
  s.jobs[1] = Job{Kind::TRACK, 7, 3, 0, 100000};
  s.put(EventKind::JOB_RELEASE, 0, 1, 1);
  s.put(EventKind::SCENARIO_END, 10000, 0);
  REQUIRE(eng.run() == sim::core::EndState::SCENARIO_END);
  const std::vector<Row> want = {
      {0, "JOB_RELEASE", "7/0/1/1", "ready"},
      {0, "dispatch", "-", "JobId 1"},
      {300, "DWELL_START", "8/0/0/3", ""},     // t_0^dw = t0 + t_sw (EQ-03-010)
      {1300, "DWELL_START", "8/0/1/4", ""},    // + t_d
      {2300, "DWELL_START", "8/0/2/5", ""},
      {3300, "LOOK_END", "2/0/7/6", "HOOK_LOOK_COMPLETE(7)"},   // t^end = t0 + t_sw + k t_d, target TrackId
      {3300, "HOOK_LOOK_COMPLETE", "4/0/7/7", ""},              // Algorithm 3.4 step 9 (class 4)
      {3300, "on_beam_idle", "-", "timer 8300"},                // step 10: nothing eligible, idle hook
      {8300, "PLUGIN_TIMER", "6/5/0/8", "no request"},
      {10000, "SCENARIO_END", "9/0/0/2", ""},
  };
  CHECK(s.log == want);
  // Dispatch calls: at 0 STARTED, then BEAM_BUSY after (a) again; none at the dwell-only instants (ctrl false);
  // at 3300 NOT_STARTED, then once more after on_beam_idle; at 8300 NOT_STARTED and no idle hook (same idle period).
  CHECK(s.dispatch_calls == std::vector<Time>{0, 0, 3300, 3300, 8300});
  CHECK(s.idle_calls == std::vector<Time>{3300});
  CHECK(obs.max_step(0) == 2);     // JOB_RELEASE, dispatch
  CHECK(obs.max_step(300) == 1);   // the dwell only
  CHECK(obs.max_step(3300) == 5);  // LOOK_END, HOOK_LOOK_COMPLETE, dispatch, on_beam_idle, dispatch
  CHECK(obs.max_step(8300) == 2);  // PLUGIN_TIMER, dispatch
}

namespace {

// Handlers for the ctrl rule: version mismatch = stale; dispatch never starts anything; L2 plugin present.
class CtrlProbe : public sim::core::IEngineHandlers {
 public:
  bool stale(const QueueItem& e) const override { return e.version != 0; }
  bool wakes_control(const QueueItem& e) const override { return sim::core::wakes_control_class(e.key.cls); }
  void handle(const QueueItem& e) override { handled.push_back(e.key.t_us); }
  DispatchResult dispatch(Time t) override {
    dispatch_calls.push_back(t);
    return beam_busy ? DispatchResult::BEAM_BUSY : DispatchResult::NOT_STARTED;
  }
  bool idle_hook_due(Time) override {
    if (idle_called) return false;
    idle_called = true;
    return has_l2;
  }
  void call_idle_hook(Time t) override { idle_calls.push_back(t); }
  const sim::core::EngineReadView& read_view() const override { return view; }

  std::vector<Time> handled, dispatch_calls, idle_calls;
  bool idle_called = false;
  bool has_l2 = true;
  bool beam_busy = false;
  kt::NullReadView view;
};

}  // namespace

TEST_CASE("REQ-EXE-035: no dispatch or idle hook in truth-only, evaluator-only, sensor-only and stale-only instants",
          "[kernel][loop][ctrl]") {
  CtrlProbe h;
  kt::RecordingObserver obs;
  Engine eng(kDefaultLimits, h, &obs);
  eng.enqueue(kt::item(EventKind::EVAL_TICK, 0, 0));            // first instant: ctrl by 'first'
  eng.enqueue(kt::item(EventKind::TRUTH_SPAWN, 100, 3));
  eng.enqueue(kt::item(EventKind::TRUTH_END, 200, 3, 2));
  eng.enqueue(kt::item(EventKind::JOB_RELEASE, 300, 5, 5, 0, /*version*/ 1));   // stale
  eng.enqueue(kt::item(EventKind::JOB_EXPIRE, 300, 5, 5, 0, /*version*/ 1));    // stale
  eng.enqueue(kt::item(EventKind::DWELL_START, 400, 0));
  eng.enqueue(kt::item(EventKind::TM_TICK, 500, 0));
  eng.enqueue(kt::item(EventKind::EVAL_TICK, 600, 0));
  eng.enqueue(kt::item(EventKind::SCENARIO_END, 1000, 0));
  REQUIRE(eng.run() == sim::core::EndState::SCENARIO_END);
  // 0: dispatch, idle hook, dispatch again; 500: dispatch only (same idle period, idle hook not due).
  CHECK(h.dispatch_calls == std::vector<Time>{0, 0, 500});
  CHECK(h.idle_calls == std::vector<Time>{0});
  // Stale items are not handled and are no step boundary (no at_step), but they count as steps.
  CHECK(h.handled == std::vector<Time>{0, 100, 200, 400, 500, 600, 1000});
  CHECK(obs.max_step(300) == 0);
  // No dispatch after SCENARIO_END.
  CHECK(h.dispatch_calls.back() == 500);
}

TEST_CASE("Stale items count as steps (CH03 3.3.1)", "[kernel][loop][limits]") {
  CtrlProbe h;
  Engine eng({1024, 2}, h, nullptr);
  for (int i = 0; i < 3; ++i) eng.enqueue(kt::item(EventKind::JOB_RELEASE, 7, 5, 5, 0, /*version*/ 1));
  eng.enqueue(kt::item(EventKind::SCENARIO_END, 10, 0));
  try {
    eng.run();
    FAIL("no RunAbort");
  } catch (const RunAbort& a) {
    CHECK(a.error().cls == sim::core::ErrorClass::RES);
    CHECK(a.error().rule == "STEP_LIMIT");
    CHECK(a.error().t_us == 7);
  }
  CHECK(h.handled.empty());
}

TEST_CASE("INF-EVENTQ-v1 internal constants N_Q and N_I (CH03 3.3)", "[kernel][limits]") {
  STATIC_REQUIRE(sim::core::kEventQueueMax == 4194304);  // 2^22
  STATIC_REQUIRE(sim::core::kInstantStepMax == 1000000);
  STATIC_REQUIRE(sim::core::kEngineLimits.queue_max == sim::core::kEventQueueMax);
  STATIC_REQUIRE(sim::core::kEngineLimits.instant_step_max == sim::core::kInstantStepMax);
}

TEST_CASE("REQ-EXE-012 QUEUE_LIMIT: 2000 timers with engine.event_queue_max = 1024", "[kernel][limits]") {
  CtrlProbe h;
  Engine eng({1024, 1000000}, h, nullptr);
  eng.enqueue(kt::item(EventKind::SCENARIO_END, 100000, 0));
  int accepted = 0;
  try {
    for (int d = 1; d <= 2000; ++d) {  // init calls set_timer with delays 1 - 2000 us
      eng.enqueue(kt::item(EventKind::PLUGIN_TIMER, d, 0));
      ++accepted;
    }
    FAIL("no RunAbort");
  } catch (const RunAbort& a) {
    CHECK(a.error().cls == sim::core::ErrorClass::RES);
    CHECK(a.error().rule == "QUEUE_LIMIT");
    CHECK(a.error().t_us == -1);  // before the first instant (see the report: REQ-EXE-022 says "time 0" for init)
    CHECK(std::string(a.what()) == "QUEUE_LIMIT: engine.event_queue_max = 1024");
    const sim::core::StopRecord r = sim::core::stop_of(a.error());
    CHECK(r.status == "ABORT_RESOURCE");
    CHECK(r.code == "E-RES");
  }
  CHECK(accepted == 1023);  // |Q| = 1024 when the 1024th timer arrives
  CHECK(eng.queue_size() == 1024);
}

TEST_CASE("REQ-EXE-012 STEP_LIMIT: 1001 timers of 1 us with engine.instant_step_max = 1000", "[kernel][limits]") {
  CtrlProbe h;
  h.beam_busy = true;  // isolate the queue-item steps
  Engine eng({1024, 1000}, h, nullptr);
  eng.enqueue(kt::item(EventKind::SCENARIO_END, 100000, 0));
  for (int i = 0; i < 1001; ++i) eng.enqueue(kt::item(EventKind::PLUGIN_TIMER, 1, 0));
  try {
    eng.run();
    FAIL("no RunAbort");
  } catch (const RunAbort& a) {
    CHECK(a.error().cls == sim::core::ErrorClass::RES);
    CHECK(a.error().rule == "STEP_LIMIT");
    CHECK(a.error().t_us == 1);
    CHECK(std::string(a.what()) == "STEP_LIMIT: engine.instant_step_max = 1000");
  }
  CHECK(h.handled.size() == 1000);  // the 1001st item is popped, counted, and not handled
}

TEST_CASE("The N_I check comes before at_step and before on_beam_idle (CH02 2.4.1)", "[kernel][limits]") {
  CtrlProbe h;
  kt::RecordingObserver obs;
  Engine eng({1024, 2}, h, &obs);
  eng.enqueue(kt::item(EventKind::TM_TICK, 5, 0));
  eng.enqueue(kt::item(EventKind::SCENARIO_END, 10, 0));
  CHECK_THROWS_AS(eng.run(), RunAbort);
  CHECK(h.dispatch_calls == std::vector<Time>{5});   // step 2
  CHECK(h.idle_calls.empty());                        // step 3 > N_I: on_beam_idle is not called
  REQUIRE(obs.steps.size() == 2);
  CHECK(obs.steps.back().kind == sim::core::StepKind::DISPATCH);
}

TEST_CASE("Enqueue rules: time, key and same-instant smaller keys", "[kernel][enqueue]") {
  SECTION("before run, a negative time is an internal error at t = -1") {
    CtrlProbe h;
    Engine eng(kDefaultLimits, h, nullptr);
    try {
      eng.enqueue(kt::item(EventKind::TM_TICK, -5, 0));
      FAIL("no RunAbort");
    } catch (const RunAbort& a) {
      CHECK(a.error().rule == "INTERNAL");
      CHECK(a.error().t_us == -1);
    }
    CHECK(eng.queue_size() == 0);
  }
  SECTION("time at or above 2^62") {
    CtrlProbe h;
    Engine eng(kDefaultLimits, h, nullptr);
    eng.enqueue(kt::item(EventKind::TM_TICK, sim::kTimeEnd - 1, 0));  // largest legal time
    try {
      eng.enqueue(kt::item(EventKind::TM_TICK, sim::kTimeEnd, 0));
      FAIL("no RunAbort");
    } catch (const RunAbort& a) {
      CHECK(a.error().cls == sim::core::ErrorClass::RES);
      CHECK(a.error().rule == "TIME_OVERFLOW");
    }
  }
  SECTION("target ID of 2^48 or a key that does not match its kind") {
    CtrlProbe h;
    Engine eng(kDefaultLimits, h, nullptr);
    CHECK_THROWS_AS(eng.enqueue(kt::item(EventKind::JOB_RELEASE, 0, sim::core::kTargetLimit)), RunAbort);
    QueueItem e = kt::item(EventKind::CUE, 0, 1);
    e.key.cls = 6;
    CHECK_THROWS_AS(eng.enqueue(e), RunAbort);
    e = kt::item(EventKind::CUE, 0, 1);
    e.kind = 99;
    CHECK_THROWS_AS(eng.enqueue(e), RunAbort);
    CHECK(eng.queue_size() == 0);
  }
  SECTION("during an instant: earlier time aborts; same time with a smaller key is processed next") {
    class Probe : public CtrlProbe {
     public:
      void handle(const QueueItem& e) override {
        CtrlProbe::handle(e);
        order.push_back(kt::name_of(e) + "@" + std::to_string(e.key.t_us));
        if (e.kind == static_cast<std::uint16_t>(EventKind::TM_TICK)) {
          engine->enqueue(kt::item(EventKind::CUE, e.key.t_us, 1));  // class 5 < class 6, same instant
        }
        if (e.kind == static_cast<std::uint16_t>(EventKind::FRAME_BOUNDARY)) {
          engine->enqueue(kt::item(EventKind::CUE, e.key.t_us - 1, 1));  // in the past
        }
      }
      Engine* engine = nullptr;
      std::vector<std::string> order;
    };
    Probe h;
    Engine eng(kDefaultLimits, h, nullptr);
    h.engine = &eng;
    eng.enqueue(kt::item(EventKind::TM_TICK, 50, 0));
    eng.enqueue(kt::item(EventKind::PLUGIN_TIMER, 50, 0));
    eng.enqueue(kt::item(EventKind::FRAME_BOUNDARY, 60, 0));
    eng.enqueue(kt::item(EventKind::SCENARIO_END, 100, 0));
    try {
      eng.run();
      FAIL("no RunAbort");
    } catch (const RunAbort& a) {
      CHECK(a.error().rule == "INTERNAL");
      CHECK(a.error().t_us == 60);
    }
    CHECK(h.order == std::vector<std::string>{"TM_TICK@50", "CUE@50", "PLUGIN_TIMER@50", "FRAME_BOUNDARY@60"});
  }
}

TEST_CASE("Engine::run preconditions", "[kernel][loop]") {
  SECTION("empty queue") {
    CtrlProbe h;
    Engine eng(kDefaultLimits, h, nullptr);
    CHECK_THROWS_AS(eng.run(), RunAbort);
  }
  SECTION("second call") {
    CtrlProbe h;
    Engine eng(kDefaultLimits, h, nullptr);
    eng.enqueue(kt::item(EventKind::SCENARIO_END, 0, 0));
    CHECK(eng.run() == sim::core::EndState::SCENARIO_END);
    CHECK(eng.now() == 0);
    CHECK_THROWS_AS(eng.run(), RunAbort);
  }
  SECTION("items after T_end stay unprocessed") {
    CtrlProbe h;
    Engine eng(kDefaultLimits, h, nullptr);
    eng.enqueue(kt::item(EventKind::SCENARIO_END, 1000, 0));
    eng.enqueue(kt::item(EventKind::PLUGIN_TIMER, 1001, 0));
    eng.enqueue(kt::item(EventKind::JOB_RELEASE, 5000, 3, 3));
    CHECK(eng.run() == sim::core::EndState::SCENARIO_END);
    CHECK(eng.now() == 1000);
    CHECK(h.handled == std::vector<Time>{1000});
    CHECK(eng.queue_size() == 2);
  }
}

TEST_CASE("Stop from at_step(IDLE_HOOK): the step of the idle hook, no second dispatch", "[kernel][loop][observer]") {
  CtrlProbe h;   // dispatch never starts anything, an L2 plug-in is present
  kt::RecordingObserver obs;
  obs.stop_at_time = 5;
  obs.stop_at_step = 3;
  Engine eng(kDefaultLimits, h, &obs);
  eng.enqueue(kt::item(EventKind::SCENARIO_END, 99, 0));
  eng.enqueue(kt::item(EventKind::TM_TICK, 5, 0));
  REQUIRE(eng.run() == sim::core::EndState::STOPPED_BY_OBSERVER);
  CHECK(eng.stop_point().t_us == 5);
  CHECK(eng.stop_point().step_in_instant == 3);
  CHECK(h.handled == std::vector<Time>{5});
  CHECK(h.dispatch_calls == std::vector<Time>{5});   // the dispatch after the idle hook is not made
  CHECK(h.idle_calls == std::vector<Time>{5});
  REQUIRE(obs.steps.size() == 3);
  CHECK(obs.steps[0].kind == sim::core::StepKind::QUEUE_ITEM);
  CHECK(obs.steps[1].kind == sim::core::StepKind::DISPATCH);
  CHECK(obs.steps[2].kind == sim::core::StepKind::IDLE_HOOK);
  CHECK(obs.steps[2].step == 3);
  CHECK(obs.after.empty());   // no after_instant for the stopped instant
  CHECK(eng.queue_size() == 1);
}

TEST_CASE("The dispatch after the idle hook is a step: N_I = 3 stops there, N_I = 4 completes", "[kernel][limits]") {
  SECTION("N_I = 3: STEP_LIMIT at the second dispatch") {
    CtrlProbe h;
    kt::RecordingObserver obs;
    Engine eng({1024, 3}, h, &obs);
    eng.enqueue(kt::item(EventKind::SCENARIO_END, 99, 0));
    eng.enqueue(kt::item(EventKind::TM_TICK, 5, 0));
    try {
      eng.run();
      FAIL("no RunAbort");
    } catch (const RunAbort& a) {
      CHECK(a.error().cls == sim::core::ErrorClass::RES);
      CHECK(a.error().rule == "STEP_LIMIT");
      CHECK(a.error().t_us == 5);
    }
    CHECK(h.handled == std::vector<Time>{5});
    CHECK(h.dispatch_calls == std::vector<Time>{5, 5});   // the second dispatch ran, its step was refused
    CHECK(h.idle_calls == std::vector<Time>{5});
    REQUIRE(obs.steps.size() == 3);                        // at_step for steps 1 - 3 only
    CHECK(obs.steps.back().kind == sim::core::StepKind::IDLE_HOOK);
    CHECK(obs.steps.back().step == 3);
  }
  SECTION("N_I = 4: the instant has exactly four steps") {
    CtrlProbe h;
    kt::RecordingObserver obs;
    Engine eng({1024, 4}, h, &obs);
    eng.enqueue(kt::item(EventKind::SCENARIO_END, 99, 0));
    eng.enqueue(kt::item(EventKind::TM_TICK, 5, 0));
    REQUIRE(eng.run() == sim::core::EndState::SCENARIO_END);
    using K = sim::core::StepKind;
    REQUIRE(obs.steps.size() == 4);   // SCENARIO_END is no step boundary
    const K kinds[] = {K::QUEUE_ITEM, K::DISPATCH, K::IDLE_HOOK, K::DISPATCH};
    for (std::size_t i = 0; i < 4; ++i) {
      INFO("step " << (i + 1));
      CHECK(obs.steps[i].kind == kinds[i]);
      CHECK(obs.steps[i].t == 5);
      CHECK(obs.steps[i].step == static_cast<std::int64_t>(i + 1));
    }
    CHECK(h.dispatch_calls == std::vector<Time>{5, 5});
    CHECK(h.idle_calls == std::vector<Time>{5});
  }
}

TEST_CASE("QUEUE_LIMIT raised by an enqueue inside a handler carries the instant's time", "[kernel][limits]") {
  // N_Q = 2. SCENARIO_END (seq 1) and TM_TICK at 5 (seq 2) fill the queue. Every TM_TICK handler enqueues the next
  // TM_TICK one microsecond later; the third handler (t = 7) also enqueues one at t + 2, which finds |Q| = N_Q.
  class Chain : public CtrlProbe {
   public:
    void handle(const QueueItem& e) override {
      CtrlProbe::handle(e);
      seqs.push_back(e.key.seq);
      engine->enqueue(kt::item(EventKind::TM_TICK, e.key.t_us + 1, 0));
      if (seqs.size() == 3) engine->enqueue(kt::item(EventKind::TM_TICK, e.key.t_us + 2, 0));
    }
    Engine* engine = nullptr;
    std::vector<std::uint64_t> seqs;
  };
  Chain h;
  h.beam_busy = true;
  Engine eng({2, 1000}, h, nullptr);
  h.engine = &eng;
  eng.enqueue(kt::item(EventKind::SCENARIO_END, 99, 0));
  eng.enqueue(kt::item(EventKind::TM_TICK, 5, 0));
  try {
    eng.run();
    FAIL("no RunAbort");
  } catch (const RunAbort& a) {
    CHECK(a.error().cls == sim::core::ErrorClass::RES);
    CHECK(a.error().rule == "QUEUE_LIMIT");
    CHECK(a.error().t_us == 7);
    CHECK(std::string(a.what()) == "QUEUE_LIMIT: engine.event_queue_max = 2");
  }
  CHECK(h.handled == std::vector<Time>{5, 6, 7});
  CHECK(h.seqs == std::vector<std::uint64_t>{2, 3, 4});   // one sequence number per accepted item
  CHECK(eng.queue_size() == 2);                           // SCENARIO_END and the TM_TICK at 8; the refused item is not in
  CHECK(eng.next_time() == 8);
}
