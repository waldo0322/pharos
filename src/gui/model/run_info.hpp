// SPDX-License-Identifier: MIT
// What the shell knows about the open scenario and the last run beyond the snapshot (ViewModel::run): the identity,
// H_cfg, session.out_root, the status-bar speed, the consumed-snapshot count, the RunResult, the RERUN_SAME memory and
// the open existing-folder question. RUN-CONTROL (13.2.4) and the status bar (13.2.0) read it.
// SPEC-GAP: 13.2.4 lists these as the screen's data ("state machine, snapshot header") without a
// view-model member; ShellCore fills this structure every frame.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "gui/model/engine_channels.hpp"
#include "gui/model/session.hpp"
#include "gui/model/shell_services.hpp"

namespace sim::gui {

// 13.3a.2: RERUN_SAME remembers the old result hash until the next FINALIZED; "different" is a determinism defect.
struct RerunVerdict {
  std::string old_hash;
  std::string new_hash;  // empty until the rerun has finished
  bool finished = false;
  bool same() const noexcept { return finished && old_hash == new_hash; }
};

struct RunInfo {
  ScenarioIdentity identity;            // the run's RunStatic while one is on screen, else the open scenario
  std::string config_hash;              // H_cfg recorded with H_in (64 lower-case hex digits); "" while unknown
  std::string out_root;                 // session.out_root (UTF-8)
  Theme theme = Theme::DARK;            // session.theme
  std::int64_t speed_pm = 1000;         // status-bar speed, the speed of the next Start (13.3.1)
  std::uint64_t consumed = 0;           // snapshots the render side took (EngineSession::consumed)
  const RunOutcome* outcome = nullptr;  // the RunResult of the last finished run (EngineSession::outcome)
  std::optional<RerunVerdict> rerun;    // the RERUN_SAME memory
  // The existing-folder question of 13.3a.2 is open (after START_FOLDER_EXISTS, before RERUN_SAME).
  bool folder_question = false;
  UserEventArgs::StartChoice question_choice = UserEventArgs::StartChoice::NONE;  // choice of the Start that collided
  std::string question_root;            // OTHER_ROOT root of that Start
  bool stand_in_services = false;       // the demo services run (the notice line says so)
};

}  // namespace sim::gui
