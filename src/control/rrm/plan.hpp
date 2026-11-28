// SPDX-License-Identifier: MIT
// src/control/rrm/plan.hpp (sim_control, internal). MDL-RRM-TIMELINE-v1:PLANNED (CH08 8.3.5): the submit_plan check
// EQ-08-007 (P0 - P3, P5 - P7) in the order of 8.3.5. Pure function of its arguments.
#pragma once

#include <optional>
#include <span>
#include <string_view>

#include <pharos/plugin_api.hpp>

#include "control/rrm/rrm_types.hpp"

namespace sim::control::rrm {

struct PlanJobFacts {               // what EQ-08-007 needs of the job of one entry
  bool unstarted = false;           // PENDING or RELEASED
  Time release_us = kNoTime;        // r_J (after the clamp)
  Time expiry_us = kNoTime;         // x_J, kNoTime if none
  Time exec_us = 0;                 // C_J
  std::optional<Time> s_prev;       // s_prev of the job's track (none for SEARCH jobs or a track without a look)
};

struct PlanBlocks {                 // RESERVED blocks b_m = phi + m P_s, length B_s; absent: no blocks
  Time phase_us = 0, block_us = 0, period_us = 0;
};

struct PlanVerdict {
  bool ok = true;
  JobId failed_job = 0;
  std::string_view condition;       // "P0" .. "P3", "P5" .. "P7"
};

// entries: the submitted list; facts[i]: the facts of entries[i].job, nullopt if no such job exists (fails P0).
// t: call time; busy_until: u(t), the end of the current look, stop or block (t if the beam is FREE).
// SPEC-GAP: P5 tests the nominal blocks phi + m P_s for all m >= 0, not cut at T_end: the check may not read T_end
// (8.3.5, P4 removed), and the TimelineView shows nominal block times for the same reason (8.15.4).
[[nodiscard]] PlanVerdict check_plan(std::span<const plugin::PlanEntry> entries,
                                     std::span<const std::optional<PlanJobFacts>> facts, Time t, Time busy_until,
                                     const std::optional<PlanBlocks>& blocks, Time t_min_us);

}  // namespace sim::control::rrm
