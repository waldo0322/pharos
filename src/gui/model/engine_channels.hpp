// SPDX-License-Identifier: MIT
// The channels between the render thread and the engine thread of one GUI run (CH13 13.3b.1): command queue,
// acknowledged sequence numbers, snapshot triple buffer, end flags with the RunResult cell.
// The render-side session owns one EngineChannels per run and keeps it until the next START or CLOSE, so the last
// snapshot and the RunStatic copy stay readable in FINISHED and ABORTED.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "gui/command_queue.hpp"
#include "gui/model/ring.hpp"
#include "gui/model/run_result.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/snapshot_buffer.hpp"
#include "gui/wall_clock.hpp"

namespace sim::gui {

using PerfEntries = std::vector<std::pair<std::string, double>>;  // env.perf name - value list (13.3b.2)

// What the engine thread leaves in the render-side cell before it releases engine_done (13.3b.10).
struct RunOutcome {
  RunResult result{RunStatus::OK, RejectRule::NONE, {}, {}};
  PerfEntries perf;        // copy of the entries the observer handed to run_one (also written to manifest env.perf)
  std::string run_folder;  // UTF-8 path of the run folder (<out>/<run_id>); empty without a folder or for the fake
  RunDiagnosis diagnosis;
};

struct EngineChannels {
  explicit EngineChannels(IWallClock& c) : clock(c) {}
  EngineChannels(const EngineChannels&) = delete;
  EngineChannels& operator=(const EngineChannels&) = delete;

  IWallClock& clock;                                          // one instance for both threads (13.1.3)
  std::int64_t timer_res_us = 0;                              // set on the engine thread before the run (13.3b.1)
  std::optional<bool> start_paused;
  CommandChannel commands;                                    // render -> engine
  std::array<std::atomic<std::uint64_t>, kRingCount> ack{};   // a_q, render -> engine (release / acquire)
  std::atomic<std::uint64_t> ack_str{0};                      // a_str
  TripleBuffer<Snapshot> snapshots;                           // engine (writer) -> render (reader)
  std::map<std::int64_t, std::string> target_names;  // Names in the validated scenario, keyed by recorded ID.
  std::unique_ptr<const RunStatic> run_static;                // written once by the engine before its first publish
  std::atomic<bool> display_failed{false};                    // observer failure (13.1.3)
  RunOutcome outcome;                                         // written by the engine before engine_done
  std::atomic<bool> engine_done{false};                       // release by the engine, acquire by the render thread
};

}  // namespace sim::gui
