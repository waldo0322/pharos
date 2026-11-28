// SPDX-License-Identifier: MIT
// src/control/rrm/release_rule.cpp (sim_control). CH08 Algorithm 8.2, the release part of Algorithm 8.7, EQ-08-002
// and EQ-08-030. Every Time addition goes through time_add_or_abort (CH03 3.7.1 rule 13).
#include "control/rrm/release_rule.hpp"

#include <algorithm>

#include "core/errors.hpp"

namespace sim::control::rrm {

using core::time_add_or_abort;

ReleaseResult periodic_release(OverloadVariant v, Time period_us, const JobRecord* basis, Time t,
                               std::optional<Time> s_prev, Time t_min_us) {
  const bool skip = v == OverloadVariant::SKIP;
  if (basis == nullptr) {  // EQ-08-014: first PERIODIC job of the task
    Time r = t;
    if (s_prev) r = std::max(t, time_add_or_abort(*s_prev, period_us, t));
    const Time d = time_add_or_abort(r, period_us, t);
    return {r, d, skip ? d : kNoTime};
  }
  if (basis->state == JobState::DISCARDED) {  // SKIP or latest_start expiry: no s_q, f_q (ADR-0083)
    const Time r = basis->deadline_us;
    const Time d = time_add_or_abort(r, period_us, t);
    return {r, d, skip ? d : kNoTime};
  }
  // basis is DONE (RUNNING was rejected by the caller)
  switch (v) {
    case OverloadVariant::DEFER_MINREV: {  // EQ-08-015
      const Time r = std::max({basis->deadline_us, basis->end_us, time_add_or_abort(basis->start_us, t_min_us, t)});
      return {r, time_add_or_abort(r, period_us, t), kNoTime};
    }
    case OverloadVariant::SKIP: {  // EQ-08-016
      const Time r = basis->deadline_us;
      const Time d = time_add_or_abort(r, period_us, t);
      return {r, d, d};
    }
    case OverloadVariant::CATCHUP: {  // EQ-08-017
      const Time r = basis->deadline_us;
      return {r, time_add_or_abort(r, period_us, t), kNoTime};
    }
  }
  core::abort_run_from(core::Source::DISPATCHER, core::ErrorClass::RES, t, "INTERNAL", "unknown overload variant {}",
                       static_cast<int>(v));
}

ReleaseResult search_release(OverloadVariant v, Time relative_deadline_us, const JobRecord* prev,
                             Time first_release_us, Time t) {
  Time r = first_release_us;
  if (prev != nullptr) {
    // DEFER-MINREV: max(d_q, f_q) for a DONE job (no T_min term, PRM-801); d_q otherwise and for SKIP, CATCHUP.
    if (v == OverloadVariant::DEFER_MINREV && prev->state == JobState::DONE) {
      r = std::max(prev->deadline_us, prev->end_us);
    } else {
      r = prev->deadline_us;
    }
  }
  const Time d = time_add_or_abort(r, relative_deadline_us, t);
  return {r, d, v == OverloadVariant::SKIP ? d : kNoTime};
}

Time clamp_release(Time r_req, std::optional<Time> s_prev, Time t_min_us, Time t) {
  if (!s_prev) return r_req;
  return std::max(r_req, time_add_or_abort(*s_prev, t_min_us, t));
}

ReleaseResult host_release(std::optional<Time> last_host_start_us, Time t_c, Time t_min_us, Time acq_deadline_us) {
  const Time r = last_host_start_us ? time_add_or_abort(*last_host_start_us, t_min_us, t_c) : t_c;
  return {r, time_add_or_abort(r, acq_deadline_us, t_c), kNoTime};
}

}  // namespace sim::control::rrm
