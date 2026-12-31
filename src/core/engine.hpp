// SPDX-License-Identifier: MIT
// src/core/engine.hpp (sim_core) -- generic kernel of CH03 Algorithm 3.3a/3.3b; knows no WORLD/CONTROL types.
// Declarations of CH02 2.4.1. The loop of Algorithm 3.3a only: no FP check, no construction, no initial items, no
// finalisation (CH02 Algorithm 2.3 does those). Observer call points: CH13 Algorithm 13.1 (= CH02 Algorithm 2.5a).
#pragma once

#include <cstddef>
#include <cstdint>

#include <pharos/types.hpp>

#include "core/event_queue.hpp"  // QueueKey, QueueItem (CH02 2.4.1), EventQueue

namespace sim::core {

enum class StepKind : std::uint8_t { QUEUE_ITEM = 0, DISPATCH = 1, IDLE_HOOK = 2 };   // CH03 3.9.1, CH13 13.1.3
enum class Control  : std::uint8_t { CONTINUE = 0, STOP_USER = 1 };                    // CH13 13.1.3
enum class DispatchResult : std::uint8_t { BEAM_BUSY = 0, NOT_STARTED = 1, STARTED = 2 };
// BEAM_BUSY: beam not FREE; CH08 Algorithm 8.4 not run; no step, no step (c).
// NOT_STARTED: Algorithm 8.4 ran and started nothing (empty eligible set, SELECT chose none in PLANNED,
//              fixed job past T_end); one step, then step (c).   STARTED: a look or a stop started; one step.

class EngineReadView;             // const accessors only (CH13 13.3b.4); valid only during the call that receives it.
                                  // The kernel only passes the reference it gets from IEngineHandlers::read_view().
// CH02 2.4.1: an abstract interface of sim_core declared in src/core/engine_read_view.hpp and implemented by the run
// assembler (sim_app). This header does not include it.

class IEngineHandlers {           // implemented by sim::app::RunContext
 public:
  virtual ~IEngineHandlers() = default;
  virtual bool stale(const QueueItem&) const = 0;               // version mismatch
  virtual bool wakes_control(const QueueItem&) const = 0;       // classes 2, 4, 5, 6, 7 (CH03 'ctrl')
  virtual void handle(const QueueItem&) = 0;                    // 2.3.2a; may call Engine::enqueue with t >= now
  virtual DispatchResult dispatch(Time now) = 0;  // step (b) of CH03 Algorithm 3.3b; see DispatchResult
  // Step (c) after NOT_STARTED. True at most once per uninterrupted idle interval (CH03 3.3.3), and only if a plug-in
  // receives BEAM_IDLE on any layer. The call marks the interval as considered.
  virtual bool idle_hook_due(Time now) = 0;
  // After the step count, call the recipients in L2, L1, L3 order unless policy.order overrides it.
  virtual void call_idle_hook(Time now) = 0;
  virtual const EngineReadView& read_view() const = 0;
};

// Step-level part of the run observer. The kernel calls it; sim::app::IRunObserver (CH13 13.1.3) derives from it.
// nullptr in every headless run. Parameter names are comments so that the defaults compile under /W4 /WX (C4100).
class IStepObserver {
 public:
  virtual ~IStepObserver() = default;
  // CH02 2.4.1: the observer publishes a full snapshot at this point (CH13 Algorithm 13.5), so the read view is passed
  // as in the other two calls.
  virtual Control before_instant(Time /*t_next*/, const EngineReadView&) {
    return Control::CONTINUE; }                                                   // may block; must not throw
  virtual Control at_step(StepKind, Time /*t*/, std::int64_t /*step_in_instant*/, const EngineReadView&) {
    return Control::CONTINUE; }                                                   // after each step of CH03 3.9.1
  virtual void after_instant(Time /*t*/, Time /*t_next_or_minus1*/, const EngineReadView&) {}
};

struct EngineLimits { std::int64_t queue_max; std::int64_t instant_step_max; };    // CH03 INF-EVENTQ-v1

// Internal constants of INF-EVENTQ-v1 (CH03 3.3, not configuration keys): N_Q = 2^22 and N_I. A run uses
// kEngineLimits; only the tests of REQ-EXE-012 lower the limits through EngineLimits.
inline constexpr std::int64_t kEventQueueMax = 4194304;   // engine.event_queue_max, N_Q
inline constexpr std::int64_t kInstantStepMax = 1000000;  // engine.instant_step_max, N_I
inline constexpr EngineLimits kEngineLimits{kEventQueueMax, kInstantStepMax};

enum class EndState : std::uint8_t { SCENARIO_END = 0, STOPPED_BY_OBSERVER = 1 };
struct StopPoint { Time t_us; std::int64_t step_in_instant; };   // run.stop of the STOP_USER row (2.4b.3)

class Engine {
 public:
  // limits is kEngineLimits in a run; a test passes lower values (REQ-EXE-012).
  Engine(const EngineLimits&, IEngineHandlers&, IStepObserver* observer_or_null);
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

  void enqueue(QueueItem item);   // assigns key.seq; t < now or queue_max exceeded -> RunAbort(E-RES)
  Time now() const;               // -1 before run() takes the first instant; the instant being processed after that;
                                  // T_end after run() returned SCENARIO_END
  EndState run();                 // the loop of CH03 Algorithm 3.3a only: no FP check, no construction,
                                  // no initial items, no finalisation (Algorithm 2.3 does those)
  StopPoint stop_point() const;   // valid after run() returned STOPPED_BY_OBSERVER (2.4b.3 STOP_USER row)

  // CH02 2.4.1: the number of items in the queue (stale ones included, the |Q| of CH03 3.3.3) and the time of the
  // minimum key (-1 if empty; the t_next_us of the CH13 13.3b.4 snapshot header).
  std::size_t queue_size() const noexcept;
  Time next_time() const noexcept;

 private:
  enum class InstantOut : std::uint8_t { DONE = 0, END = 1, STOPPED = 2 };
  InstantOut process_instant(Time t, bool first);
  void count_step(std::int64_t& steps, Time t) const;
  bool stop_requested(StepKind kind, Time t, std::int64_t steps);

  EngineLimits limits_;
  IEngineHandlers& handlers_;
  IStepObserver* observer_;
  EventQueue queue_;
  std::uint64_t seq_ = 0;      // q of the last enqueued item; the first item gets 1 (CH03 3.3.1)
  Time now_ = -1;
  StopPoint stop_{-1, -1};
  bool started_ = false;
};

}  // namespace sim::core
