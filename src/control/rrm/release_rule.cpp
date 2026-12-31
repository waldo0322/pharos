// SPDX-License-Identifier: MIT
// src/control/rrm/release_rule.cpp (sim_control). CH08 Algorithm 8.2, the release part of Algorithm 8.7, EQ-08-002
// and EQ-08-030. Every Time addition goes through time_add_or_abort (CH03 3.7.1 rule 13).
#include "control/rrm/release_rule.hpp"

#include <algorithm>

#include "core/errors.hpp"

namespace sim::control::rrm {

using core::time_add_or_abort;

ReleaseResult periodic_release(Time period_us, const JobRecord* basis, Time t,
                               std::optional<Time> s_prev, Time t_min_us) {
  if (basis == nullptr) {  // EQ-08-014: first PERIODIC job of the task
    Time r = t;
    if (s_prev) r = std::max(t, time_add_or_abort(*s_prev, period_us, t));
    const Time d = time_add_or_abort(r, period_us, t);
    return {r, d};
  }
  if (basis->state == JobState::DISCARDED) {  // latest_start_us expiry: no s_q or f_q
    const Time r = basis->deadline_us;
    const Time d = time_add_or_abort(r, period_us, t);
    return {r, d};
  }
  // EQ-08-015: the basis is DONE.
  const Time r = std::max({basis->deadline_us, basis->end_us, time_add_or_abort(basis->start_us, t_min_us, t)});
  return {r, time_add_or_abort(r, period_us, t)};
}

ReleaseResult search_release(Time relative_deadline_us, const JobRecord* prev, Time first_release_us, Time t) {
  const Time r = prev == nullptr ? first_release_us : std::max(prev->deadline_us, prev->end_us);
  return {r, time_add_or_abort(r, relative_deadline_us, t)};
}

Time clamp_release(Time r_req, std::optional<Time> s_prev, Time t_min_us, Time t) {
  if (!s_prev) return r_req;
  return std::max(r_req, time_add_or_abort(*s_prev, t_min_us, t));
}

ReleaseResult host_release(std::optional<Time> last_host_start_us, Time t_c, Time t_min_us, Time acq_deadline_us) {
  const Time r = last_host_start_us ? time_add_or_abort(*last_host_start_us, t_min_us, t_c) : t_c;
  return {r, time_add_or_abort(r, acq_deadline_us, t_c)};
}

}  // namespace sim::control::rrm
