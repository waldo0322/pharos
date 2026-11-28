// SPDX-License-Identifier: MIT
// src/control/rrm/release_rule.hpp (sim_control, internal). MDL-RRM-OVERLOAD-v1: Algorithm 8.2 (EQ-08-014 -
// EQ-08-017) for PERIODIC track requests, the search-task form of Algorithm 8.7 (EQ-08-024), the minimum-revisit clamp
// EQ-08-002 and the host-job rule EQ-08-030 (MDL-RRM-HOSTJOB-v1). Pure functions of their arguments.
#pragma once

#include <optional>

#include "control/rrm/job.hpp"
#include "control/rrm/rrm_types.hpp"

namespace sim::control::rrm {

struct ReleaseResult {
  Time r_req;   // requested release
  Time d;       // absolute deadline
  Time x;       // expiry, kNoTime if none
};

// Algorithm 8.2 RELEASE_RULE(variant, T, B, t, sp). basis: the job of the task with the largest JobId among RUNNING,
// DONE, DISCARDED (nullptr if none); the caller rejects a RUNNING basis with ERR_ALREADY_STARTED before calling.
// s_prev: start of the most recent started look of the track (INIT, CONFIRM, TRACK), if any.
[[nodiscard]] ReleaseResult periodic_release(OverloadVariant v, Time period_us, const JobRecord* basis, Time t,
                                             std::optional<Time> s_prev, Time t_min_us);

// Algorithm 8.7 release of the next job of the search cell task c: relative deadline D_s = T_f (EQ-08-024); prev =
// previous job of the task (DONE or DISCARDED) or nullptr; first_release = phi_s + c T_s.
[[nodiscard]] ReleaseResult search_release(OverloadVariant v, Time relative_deadline_us, const JobRecord* prev,
                                           Time first_release_us, Time t);

// EQ-08-002: r = max(r_req, s_prev + T_min); s_prev absent -> r_req. Never applied to SEARCH jobs (PRM-801).
[[nodiscard]] Time clamp_release(Time r_req, std::optional<Time> s_prev, Time t_min_us, Time t);

// EQ-08-030: r_req of the next host look of a track: t_c for the first one, s_n + T_min after a started host look
// s_n; d = r_req + D_acq.
[[nodiscard]] ReleaseResult host_release(std::optional<Time> last_host_start_us, Time t_c, Time t_min_us,
                                         Time acq_deadline_us);

}  // namespace sim::control::rrm
