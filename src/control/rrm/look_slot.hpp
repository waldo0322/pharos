// SPDX-License-Identifier: MIT
// src/control/rrm/look_slot.hpp (sim_control, internal). The look the resource manager started last: its dwell
// commands (CH06 6.13.1, CH08 8.3a.3) and its look execution info (CH02 2.4.3 LookExec, CH07 7.1.1), handed to the
// run assembler as control::StartedLook (IResourceManager::started_look). The beam is single, so one slot exists
// per run (CH02 2.2.2). A SEARCH look makes no dwell command (CH08 Algorithm 8.5).
#pragma once

#include <array>

#include <pharos/track_view.hpp>

#include "control/control_api.hpp"
#include "core/messages.hpp"

namespace sim::control::rrm {

struct LookSlot {
  JobId job = 0;
  std::array<core::DwellCommand, core::kMaxLookDwells> cmd{};   // cmd[0 .. k-1] of a TRACK, INIT or CONFIRM look
  StartedLook started{};                    // exec, and cmd[0 .. k-1] (empty for a SEARCH look)
  PredictResult pred0{};                    // prediction of dwell 0 (TRACK, INIT, CONFIRM), for before_pointing
};

}  // namespace sim::control::rrm
