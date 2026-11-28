// SPDX-License-Identifier: MIT
// Test helpers of the unit "kernel": a recording observer and small formatters. The empty EngineReadView that the
// test handlers hand out is kt::NullReadView (null_read_view.hpp).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/engine.hpp"
#include "core/engine_read_view.hpp"
#include "core/event_queue.hpp"
#include "null_read_view.hpp"

namespace kt {

using sim::Time;
using sim::core::EventKind;
using sim::core::QueueItem;

inline QueueItem item(EventKind k, Time t, std::uint64_t target, std::uint64_t a = 0, std::uint64_t b = 0,
                      std::uint32_t version = 0) {
  return sim::core::make_item(k, t, target, version, a, b, 0);
}

// "class/rank/target/seq" as in the key column of TV-EXE-005.
inline std::string key_text(const QueueItem& e) {
  return std::to_string(e.key.cls) + "/" + std::to_string(sim::core::rank_of(e.key)) + "/" +
         std::to_string(sim::core::target_of(e.key)) + "/" + std::to_string(e.key.seq);
}

inline std::string name_of(const QueueItem& e) { return std::string(sim::core::kind_name(e.kind)); }

struct StepRecord {
  sim::core::StepKind kind;
  Time t;
  std::int64_t step;
};

// Observer that records every call and can stop at a chosen point.
class RecordingObserver : public sim::core::IStepObserver {
 public:
  sim::core::Control before_instant(Time t_next, const sim::core::EngineReadView& view) override {
    before.push_back(t_next);
    views.push_back(&view);
    return (stop_before_time >= 0 && t_next >= stop_before_time) ? sim::core::Control::STOP_USER
                                                                  : sim::core::Control::CONTINUE;
  }
  sim::core::Control at_step(sim::core::StepKind kind, Time t, std::int64_t step,
                             const sim::core::EngineReadView& view) override {
    steps.push_back({kind, t, step});
    views.push_back(&view);
    return (t == stop_at_time && step == stop_at_step) ? sim::core::Control::STOP_USER : sim::core::Control::CONTINUE;
  }
  void after_instant(Time t, Time t_next, const sim::core::EngineReadView& view) override {
    after.push_back({t, t_next});
    views.push_back(&view);
  }

  // Largest step number reported by at_step for instant t (0 if none).
  std::int64_t max_step(Time t) const {
    std::int64_t m = 0;
    for (const StepRecord& s : steps)
      if (s.t == t && s.step > m) m = s.step;
    return m;
  }

  Time stop_before_time = -1;  // STOP_USER from before_instant once t_next >= this (if >= 0)
  Time stop_at_time = -1;      // STOP_USER from at_step at this (t, step)
  std::int64_t stop_at_step = -1;
  std::vector<Time> before;
  std::vector<StepRecord> steps;
  std::vector<const sim::core::EngineReadView*> views;  // the view of every call, in call order
  struct After {
    Time t;
    Time t_next;
  };
  std::vector<After> after;
};

}  // namespace kt
