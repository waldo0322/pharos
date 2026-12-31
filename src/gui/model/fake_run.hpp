// SPDX-License-Identifier: MIT
// The fake run source drives ObserverCore at the same call points as run_one and the kernel
// (Algorithm 13.1: on_run_start, before_instant, at_step for a queue item and a dispatch, after_instant,
// on_run_ending, perf) over a small synthetic world: targets on straight range / bearing paths, one track per target
// (INIT ACQUIRE -> CONFIRMING -> CONFIRMED, one deleted), periodic track jobs served by EDF on one beam, search dwells
// in the gaps, occupancy bins, and GUI tap rows for DWELL, LOOK, EVENT, TRUTH and OCC. The snapshots it publishes
// follow the 13.3b.4 contract and supply the demo GUI and the shell self-test.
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
  Time t_d_us = 1000;              // shortest dwell; one instant per t_d_us
  bool dwell_by_range = false;     // dwells of one, two or three t_d_us: target below 50 km, below 100 km, farther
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
