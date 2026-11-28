// SPDX-License-Identifier: MIT
// src/core/engine.cpp (sim_core). CH03 Algorithm 3.3a (loop) and 3.3b (one instant) with the kernel/handler boundary
// and step order of CH02 2.4.1 and the observer call points of CH13 Algorithm 13.1.
#include "core/engine.hpp"

#include <algorithm>
#include <cstddef>

#include "core/errors.hpp"

namespace sim::core {

namespace {
// Items the queue holds without growing: 4 096 items of 64 bytes, 256 KiB.
constexpr std::int64_t kQueueReserveItems = 4096;
}  // namespace

Engine::Engine(const EngineLimits& limits, IEngineHandlers& handlers, IStepObserver* observer_or_null)
    : limits_(limits), handlers_(handlers), observer_(observer_or_null) {
  // CH02 REQ-ARC-005: the stores of the look path are reserved at construction, so that the
  // queue of an ordinary run does not allocate while it runs. A run that holds more items than this grows it.
  queue_.reserve(static_cast<std::size_t>(std::clamp<std::int64_t>(limits.queue_max, 0, kQueueReserveItems)));
}

void Engine::enqueue(QueueItem item) {
  // ENQUEUE of Algorithm 3.3a. Before the first instant the current time is 0 (initial items, plugin init).
  const Time floor = now_ < 0 ? Time{0} : now_;
  // SPEC-GAP: the kernel does not know what a kind means, but it does check that the key is the one CH03 3.2.2 gives
  // that kind; this is also where a target ID of 2^48 or more (CH03 3.3.1: "E-RES") is caught. No rule token is
  // given for either case; INTERNAL is used, as for the other internal errors of CH03 3.3.
  if (!key_matches_kind(item)) {
    abort_run(ErrorClass::RES, now_, "INTERNAL", "queue item kind {} has key class {} rank {}", item.kind,
              item.key.cls, rank_of(item.key));
  }
  if (item.key.t_us < floor) {  // CH03 3.3.1: "internal error, E-RES"
    abort_run(ErrorClass::RES, now_, "INTERNAL", "queue item kind {} at t = {} is before the current instant {}",
              item.kind, item.key.t_us, floor);
  }
  // SPEC-GAP: event times must lie in [0, 2^62) (INF-EVENTQ-v1 domain), but the rule token for a time at or above
  // 2^62 is not given. Such a time can only come from an unchecked addition, so the token is TIME_OVERFLOW (CH03 3.1.1).
  if (item.key.t_us >= kTimeEnd) {
    abort_run(ErrorClass::RES, now_, "TIME_OVERFLOW", "queue item kind {} at t = {}", item.kind, item.key.t_us);
  }
  // |Q| counts stale items still in the queue (CH03 3.3.1).
  // SPEC-GAP: the message templates of QUEUE_LIMIT and STEP_LIMIT are not given; these name the key and its value.
  if (static_cast<std::int64_t>(queue_.size()) >= limits_.queue_max) {
    abort_run(ErrorClass::RES, now_, "QUEUE_LIMIT", "engine.event_queue_max = {}", limits_.queue_max);
  }
  item.key.seq = ++seq_;
  queue_.push(item);
}

Time Engine::now() const { return now_; }

StopPoint Engine::stop_point() const { return stop_; }

std::size_t Engine::queue_size() const noexcept { return queue_.size(); }

Time Engine::next_time() const noexcept { return queue_.empty() ? Time{-1} : queue_.top().key.t_us; }

void Engine::count_step(std::int64_t& steps, Time t) const {
  ++steps;
  if (steps > limits_.instant_step_max) {
    abort_run(ErrorClass::RES, t, "STEP_LIMIT", "engine.instant_step_max = {}", limits_.instant_step_max);
  }
}

bool Engine::stop_requested(StepKind kind, Time t, std::int64_t steps) {
  if (observer_ == nullptr) return false;
  if (observer_->at_step(kind, t, steps, handlers_.read_view()) != Control::STOP_USER) return false;
  stop_ = StopPoint{t, steps};
  return true;
}

EndState Engine::run() {
  // SPEC-GAP: the spec does not say whether run() may be called again; a second call is an internal error.
  if (started_) abort_run(ErrorClass::RES, now_, "INTERNAL", "Engine::run called twice");
  started_ = true;
  bool first = true;
  for (;;) {
    // "Q always holds SCENARIO_END until it is processed" (Algorithm 3.3a); an empty queue is an engine defect.
    if (queue_.empty()) abort_run(ErrorClass::RES, now_, "INTERNAL", "event queue empty before SCENARIO_END");
    const Time t = queue_.top().key.t_us;
    // Step boundary before the instant (CH03 3.9.1). A stop here reports the last finished instant (-1 if none) and
    // step -1 (CH02 2.4b.3); now_ still holds that instant.
    if (observer_ != nullptr && observer_->before_instant(t, handlers_.read_view()) == Control::STOP_USER) {
      stop_ = StopPoint{now_, -1};
      return EndState::STOPPED_BY_OBSERVER;
    }
    now_ = t;
    const InstantOut out = process_instant(t, first);
    first = false;
    if (out == InstantOut::END) return EndState::SCENARIO_END;      // now_ = T_end
    if (out == InstantOut::STOPPED) return EndState::STOPPED_BY_OBSERVER;
    // Not called for the instant that processed SCENARIO_END or stopped with STOP_USER (CH13 13.1.3).
    if (observer_ != nullptr) observer_->after_instant(t, next_time(), handlers_.read_view());
  }
}

// CH03 Algorithm 3.3b with the kernel/handler boundary of CH02 2.4.1:
//   (a) drain every item with time t, minimum key first; one step per popped item (stale ones included), N_I check
//       before anything else; at_step after each handled item except SCENARIO_END;
//   if ctrl: r <- dispatch(t); r != BEAM_BUSY -> step, N_I check, at_step(DISPATCH); STARTED -> (a) again;
//            NOT_STARTED and idle_hook_due(t) -> step, N_I check, call_idle_hook(t), at_step(IDLE_HOOK), (a) again;
//   otherwise the instant ends.
Engine::InstantOut Engine::process_instant(Time t, bool first) {
  std::int64_t steps = 0;
  bool ctrl = first;  // the first instant counts as "beam became FREE"
  for (;;) {
    while (!queue_.empty() && queue_.top().key.t_us == t) {
      const QueueItem e = queue_.pop_min();
      count_step(steps, t);
      if (handlers_.stale(e)) continue;          // stale items never set ctrl and are no step boundary
      handlers_.handle(e);                       // may enqueue items with time >= t, any class
      if (handlers_.wakes_control(e)) ctrl = true;
      // SPEC-GAP: IEngineHandlers has no "is this the end item" query and the kernel knows no kinds. The kernel
      // recognises SCENARIO_END by its class: class 9 holds only SCENARIO_END (CH03 3.2.2).
      if (e.key.cls == kClassScenarioEnd) return InstantOut::END;
      if (stop_requested(StepKind::QUEUE_ITEM, t, steps)) return InstantOut::STOPPED;
    }
    if (!ctrl) return InstantOut::DONE;          // truth-, evaluator-, sensor- or stale-only instant (REQ-EXE-035)
    const DispatchResult r = handlers_.dispatch(t);
    if (r == DispatchResult::BEAM_BUSY) return InstantOut::DONE;
    count_step(steps, t);
    if (stop_requested(StepKind::DISPATCH, t, steps)) return InstantOut::STOPPED;
    if (r == DispatchResult::STARTED) continue;  // a look or a decision stop started
    if (!handlers_.idle_hook_due(t)) return InstantOut::DONE;
    count_step(steps, t);                        // N_I check before on_beam_idle (CH02 2.4.1)
    handlers_.call_idle_hook(t);
    if (stop_requested(StepKind::IDLE_HOOK, t, steps)) return InstantOut::STOPPED;
    // (a) again, then (b) once more
  }
}

}  // namespace sim::core
