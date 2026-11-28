// SPDX-License-Identifier: MIT
// Test support: an EngineReadView (src/core/engine_read_view.hpp) with nothing in it, for test programs that drive
// the kernel with handlers of their own. Every accessor returns the empty value; next_time() can be set.
// Other units' tests may include this header as "unit/kernel/null_read_view.hpp" (tests/ on the include path).
#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include <pharos/plugin_api.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "core/engine_read_view.hpp"

namespace kt {

class NullTimelineView final : public sim::plugin::TimelineView {
 public:
  sim::Time now() const override { return 0; }
  sim::plugin::BeamState beam_state() const override { return sim::plugin::BeamState::FREE; }
  sim::Time busy_until_us() const override { return 0; }
  std::optional<sim::plugin::JobView> running() const override { return std::nullopt; }
  std::span<const sim::plugin::JobView> unstarted_jobs() const override { return {}; }
  sim::Time last_deadline_us(sim::TrackId) const override { return sim::plugin::kNoTime; }
  std::span<const sim::plugin::DeletedTrack> deleted_tracks() const override { return {}; }
  sim::plugin::OccupancyUs occupancy() const override { return {}; }
  std::span<const sim::plugin::StopRecord> stops() const override { return {}; }
  double nominal_utilization() const override { return 0.0; }
  sim::Time next_block_start_us() const override { return sim::plugin::kNoTime; }
  sim::Time pending_overhead_us() const override { return 0; }
};

class NullReadView final : public sim::core::EngineReadView {
 public:
  sim::Time next_time() const override { return next_time_us; }
  const sim::plugin::TimelineView& timeline() const override { return timeline_; }
  std::span<const sim::plugin::JobView> host_jobs() const override { return {}; }
  std::span<const sim::TrackId> tracks() const override { return {}; }
  const sim::TrackView* track(sim::TrackId) const override { return nullptr; }
  std::uint8_t init_phase(sim::TrackId) const override { return 0; }
  std::span<const sim::core::RunningDwell> running_dwells() const override { return {}; }
  const sim::eval::IEvalReadView* eval() const override { return nullptr; }
  std::span<const sim::core::CounterValue> counters() const override { return {}; }
  std::span<const sim::core::PluginCounterValue> plugin_counters() const override { return {}; }
  std::uint16_t last_queue_item_kind() const override { return 0; }
  std::optional<sim::core::FinishedLook> last_finished_look() const override { return std::nullopt; }

  sim::Time next_time_us = -1;

 private:
  NullTimelineView timeline_;
};

}  // namespace kt
