// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/control/plugin_host/hook_slots.hpp (sim_control, internal). The hook data slots of CH02 2.3.2a: a pool of
// fixed-capacity slots that hold the LookOutcome, TrackView, JobView and end reason of one HOOK_* queue item, whose
// payload word a is the slot number. The smallest free slot is used; the pool doubles when full and never shrinks.
// The plugin host owns the pool; the producers of hook items (track management, resource manager) reach it through
// control::IHookSink (CH02 2.3.2a).
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <set>
#include <vector>

#include <pharos/plugin_api.hpp>
#include <pharos/track_view.hpp>

namespace sim::control::plugin_host {

struct HookSlot {
  TrackId track = 0;
  EndReason reason = EndReason::NONE;
  TrackView view{};             // HOOK_TRACK_CONFIRMED
  LookOutcome outcome{};        // HOOK_LOOK_COMPLETE
  plugin::JobView job{};        // HOOK_LOOK_COMPLETE, HOOK_JOB_DISCARDED
  std::uint64_t chain = 0;      // chain position of the zero-delay timer in whose delivery the item was made, else 0
};

class HookSlotPool {
 public:
  std::size_t take() {
    if (free_.empty()) {
      const std::size_t old = slots_.size();
      const std::size_t grown = old == 0 ? 16 : 2 * old;
      slots_.resize(grown);
      for (std::size_t i = old; i < grown; ++i) free_.insert(i);
    }
    const std::size_t i = *free_.begin();
    free_.erase(free_.begin());
    return i;
  }
  HookSlot& at(std::size_t i) { return slots_.at(i); }
  void give_back(std::size_t i) { free_.insert(i); }
  [[nodiscard]] std::size_t capacity() const noexcept { return slots_.size(); }

 private:
  std::deque<HookSlot> slots_;   // deque: growing keeps references to slots being delivered valid
  std::set<std::size_t> free_;
};

}  // namespace sim::control::plugin_host
