// SPDX-License-Identifier: MIT
// Fake run source: an engine-thread stand-in that drives ObserverCore exactly as run_one and the kernel will
// (Algorithm 13.1 call points: on_run_start, before_instant, at_step for a queue item and a dispatch, after_instant,
// on_run_ending, perf) over a small synthetic world: targets on straight range / bearing paths, one track per target
// (INIT ACQUIRE -> CONFIRMING -> CONFIRMED, one deleted), periodic track jobs served by EDF on one beam, search dwells
// in the gaps, occupancy bins, and GUI tap rows for DWELL, LOOK, EVENT, TRUTH and OCC. The snapshots it publishes
// follow the 13.3b.4 contract, so the shell and the screens can be built and tested before the engine exists.
// Pilot only; not part of the product (it is not the GuiObserver and computes nothing a run would compute).
#pragma once

#include <cstdint>
#include <string>

#include <pharos/types.hpp>

#include "gui/model/engine_channels.hpp"
#include "gui/model/gui_params.hpp"
#include "gui/model/observer_core.hpp"

namespace sim::gui {

struct FakeRunConfig {
  std::string scenario_id = "SCN-FAKE-DEMO";
  std::int64_t master_seed = 20261023;
  std::uint32_t run_index = 0;
  int n_targets = 16;
  Time t_end_us = 120'000'000;
  Time t_d_us = 1000;              // dwell length; one instant per dwell boundary
  Time track_period_us = 1'000'000;
  int k_track = 2;                 // dwells per track look
  GuiParams gui;                   // ring sizes, P_snap, L_max, start_paused, Delta_u, ended fade
  ObserverConfig observer;         // speed and observer options
  Time abort_at_us = -1;           // >= 0: the run ends with ABORT_PLUGIN at that instant (RunAbort path)
  bool reject_output_exists = false;  // the run is REJECTED with OUTPUT_EXISTS before its first snapshot
};

// Runs the fake world on the calling (engine) thread until SCENARIO_END, STOP or the configured abort.
RunOutcome run_fake(EngineChannels& ch, const FakeRunConfig& cfg);

}  // namespace sim::gui
