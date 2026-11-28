// SPDX-License-Identifier: MIT
// The run constants of the view model (CH13 13.3b.4) read from a run folder's files alone: the configuration-only form
// that replay uses when no RunStaticBuilder is given (replay_index.hpp), that is in builds without the engine (unit
// tests, the demo program). The program on the engine gives replay sim_app's build_run_static (13.2.15, ADR-0137:
// the function of the live run's on_run_start value), so live and replay hold the same RunStatic there. This form
// reads the identity from the manifest (RunIdentity) and leaves the values the world models compute empty.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"
#include "gui/model/gui_params.hpp"
#include "gui/model/run_static.hpp"

namespace sim::gui::replay {

// The "run identity" row of 13.3b.4 (manifest run.*, log.level, flags.exploratory_reasons).
struct RunIdentity {
  std::string scenario_id;
  std::int64_t master_seed = 0;
  std::uint32_t run_index = 0;
  std::string run_rel_path;                       // run.run_id: "<scenario_id>/s<M>-r<run>" (EQ-13-006 below h<hash12>)
  std::string policy_name;
  std::string log_level;                          // "L0" ... "L3"
  std::vector<std::string> exploratory_reasons;   // CH12 Algorithm 12.3
};

// The identity fields of a manifest (members that are missing or of another type are left empty).
RunIdentity run_identity(const serial::Value& manifest);

// The 40 gui.* keys of 13.6.1 from a resolved configuration; a missing key keeps its 13.6.1 default (GuiParams).
GuiParams gui_params_from_config(const serial::TomlValue& config);

// RunStatic from the resolved configuration and scenario without the world models: R_min / R_max of CH04 EQ-04-037,
// the eta table, the CH06 EQ-06-027 beamwidth tables and the plug-in counter names stay empty.
RunStatic run_static_without_models(const RunIdentity& id, const serial::TomlValue& config,
                                    const serial::TomlValue& scenario);

}  // namespace sim::gui::replay
