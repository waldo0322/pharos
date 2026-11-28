// SPDX-License-Identifier: MIT
// src/control/rrm/relook.hpp (sim_control, internal). MDL-RRM-RELOOK-v1 (CH08 8.11): the relook interval and the
// EQ-08-029 decision for a miss look. The resource manager applies the decision (ResourceManager::apply_relook).
#pragma once

#include <cstdint>

#include "control/rrm/job.hpp"
#include "control/rrm/rrm_types.hpp"

namespace sim::control::rrm {

enum class RelookAction : std::uint8_t { NONE = 0, KEEP = 1, ADVANCE = 2, CREATE = 3 };

struct RelookDecision {
  RelookAction action = RelookAction::NONE;
  Time t_rl = kNoTime;       // s_q + Delta_rl(i)
  Time release_us = kNoTime; // new r_req = r of the advanced job, or r_req of the new job
  Time deadline_us = kNoTime;
};

// Delta_rl(i) of the variant (i >= 1): FAST T_min; NOMINAL has none (returns kNoTime).
[[nodiscard]] Time relook_interval(RelookVariant v, Time t_min_us);

// EQ-08-029 for a TRACK look that ended without a detection: s_q = start of that look, i = consecutive misses after
// it (i >= 1; no variant's interval depends on it), unstarted = the unstarted TRACK job of the track (nullptr if
// none).
[[nodiscard]] RelookDecision relook_decide(RelookVariant v, std::int32_t i, Time s_q, const JobRecord* unstarted,
                                           Time t_min_us, Time t);

}  // namespace sim::control::rrm
