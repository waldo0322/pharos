// SPDX-License-Identifier: MIT
// src/app/engine_read_view.hpp (sim_app). The implementation of core::EngineReadView (CH13 13.3b.4, CH02 2.4.1): the
// read-only view of the run objects that the kernel hands to the step observer and run_one hands to
// IRunObserver::on_run_ending. It reads the components through their interfaces and the run assembler's own look
// state (LiveState); it owns nothing of the run and changes nothing.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <pharos/plugin_api.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "control/control_api.hpp"
#include "core/engine.hpp"
#include "core/engine_read_view.hpp"
#include "core/messages.hpp"
#include "eval/evaluator_api.hpp"

namespace sim::app {

// What the run assembler itself contributes to the read view: the started dwells of the running look, the kind of
// the item handled last, the look finished last and the counts known during the run.
struct LiveState {
  // Count rows known during the run, in the summary.csv order of CH12 12.6.4 (run totals over the task kinds), then
  // DEADLINE_MISS. SPEC-GAP: CounterValue carries a name only, so the per-kind rows of summary.csv are summed here;
  // the per-kind values of a finished run are the summary.csv rows.
  enum Counter : std::size_t {
    N_TRACKS = 0, N_LOOKS, N_JOBS_DISCARDED, N_JOBS_CANCELLED, N_JOBS_UNSERVED, N_CLAMP, N_STOPS, N_DECISIONS,
    DEADLINE_MISS, kCounterCount };

  LiveState() noexcept {
    constexpr std::array<std::string_view, kCounterCount> kNames = {
        "N_TRACKS", "N_LOOKS", "N_JOBS_DISCARDED", "N_JOBS_CANCELLED", "N_JOBS_UNSERVED", "N_CLAMP", "N_STOPS",
        "N_DECISIONS", "DEADLINE_MISS"};
    for (std::size_t i = 0; i < kCounterCount; ++i) counters[i] = core::CounterValue{kNames[i], 0};
  }
  void add(Counter c) noexcept { ++counters[c].value; }

  std::array<core::RunningDwell, core::kMaxLookDwells> running_dwells{};
  std::size_t n_running_dwells = 0;
  std::uint16_t last_kind = 0;                        // kind of the item handled last; 0 after a dispatch step or
                                                      // the idle hook (meaningful inside at_step(QUEUE_ITEM) only)
  std::uint64_t generation = 0;                       // counts the processings that can change the run objects
                                                      // (queue item, dispatch step, idle hook, run-end stage):
                                                      // what the view derived at one value holds until the next
  std::optional<core::FinishedLook> last_look;
  std::array<core::CounterValue, kCounterCount> counters{};
};

class EngineReadViewImpl final : public core::EngineReadView {
 public:
  EngineReadViewImpl(const core::Engine& engine, const control::IPluginHost& plugins,
                     const control::IResourceManager& rrm, const control::ITrackManager& tracks,
                     const eval::IEvalReadView& eval, const LiveState& live) noexcept
      : engine_(engine), plugins_(plugins), rrm_(rrm), tracks_(tracks), eval_(eval), live_(live) {}

  Time next_time() const override { return engine_.next_time(); }
  const plugin::TimelineView& timeline() const override { return plugins_.timeline(); }
  std::span<const plugin::JobView> host_jobs() const override { return rrm_.host_jobs(); }
  std::span<const TrackId> tracks() const override { return tracks_.live_tracks(); }
  // The view of track management with `pending` filled from the job table (CH13 13.3b.4). The returned object
  // is one buffer of this view: it is valid until the next track() call. The unstarted TRACK jobs are read from the
  // job table once per processing (LiveState::generation), not once per track: an observer call that reads every
  // track costs one pass over the host jobs and one view copy per track.
  const TrackView* track(TrackId id) const override;
  std::uint8_t init_phase(TrackId id) const override { return static_cast<std::uint8_t>(tracks_.init_phase(id)); }
  std::span<const core::RunningDwell> running_dwells() const override {
    return {live_.running_dwells.data(), live_.n_running_dwells};
  }
  const eval::IEvalReadView* eval() const override { return &eval_; }
  std::span<const core::CounterValue> counters() const override { return live_.counters; }
  std::span<const core::PluginCounterValue> plugin_counters() const override { return plugins_.counter_sums(); }
  std::uint16_t last_queue_item_kind() const override { return live_.last_kind; }
  std::optional<core::FinishedLook> last_finished_look() const override { return live_.last_look; }

 private:
  const core::Engine& engine_;
  const control::IPluginHost& plugins_;
  const control::IResourceManager& rrm_;
  const control::ITrackManager& tracks_;
  const eval::IEvalReadView& eval_;
  const LiveState& live_;
  mutable TrackView track_buf_{};
  struct PendingOf { TrackId track; JobId job; PendingInfo info; };
  mutable std::vector<PendingOf> pending_;              // unstarted TRACK jobs by TrackId, as of pending_generation_
  mutable std::uint64_t pending_generation_ = ~std::uint64_t{0};
};

}  // namespace sim::app
