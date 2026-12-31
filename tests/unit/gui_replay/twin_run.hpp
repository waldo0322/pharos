// SPDX-License-Identifier: MIT
// A run source for the REQ-GUI-019 test (TST-GUI-013): a small deterministic world in the style of the shell's fake
// run source (gui/model/fake_run), driving ObserverCore through the Algorithm 13.1 call points exactly as run_one will,
// and at the same time writing the L3 run folder of the same run through the log unit's writers. Every row goes to the
// file and, encoded as the GUI tap does (13.1.4), to the tap rings, so the live view and the replay view see one run.
//
// The world: five targets on straight paths (one ends at 9 s), one track per target created 0.4 s after the spawn
// (INIT looks in ACQUIRE without posterior columns, the second INIT look initialises the filter and moves the track to
// CONFIRMING, two CONFIRM looks confirm it, then periodic TRACK looks of two dwells), EDF on one beam, search looks in
// the gaps every 20 ms, a 0.7 s decision stop at 5 s that makes jobs expire (DISCARDED rows), a 0.3 s search block at
// 12 s, misses and the deletion of the track whose target ended, and the run end of CH12 Algorithm 12.1b (tracks
// deleted with SCENARIO_END, unstarted jobs written as JOB_UNSERVED with their state). With dwell_by_range the dwells
// of a look are longer for a farther target; two targets cross a boundary, so that the looks of their tracks change.
#pragma once

#include <filesystem>
#include <string>

#include <pharos/types.hpp>

#include "gui/model/engine_channels.hpp"
#include "gui/model/gui_params.hpp"
#include "gui/model/observer_core.hpp"

namespace replay_test {

struct TwinConfig {
  sim::Time t_end_us = 20'000'000;
  sim::Time t_d_us = 1000;
  bool dwell_by_range = false;     // dwells of one, two or three t_d_us: target below 25 km, below 35 km, farther
  sim::Time period_us = 500'000;   // TRACK revisit period
  sim::gui::GuiParams gui;         // ring sizes, P_snap, wedge count, trail and fade
  sim::gui::ObserverConfig observer;
  std::filesystem::path folder;    // the run folder to write
};

sim::gui::RunOutcome run_twin(sim::gui::EngineChannels& ch, const TwinConfig& cfg);

// The resolved configuration and scenario files the twin writes (and gives to build_run_static).
std::string twin_config_toml(const TwinConfig& cfg);
std::string twin_scenario_toml();

}  // namespace replay_test
