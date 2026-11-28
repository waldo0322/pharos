// SPDX-License-Identifier: MIT
// src/control/rrm/relook.cpp (sim_control). MDL-RRM-RELOOK-v1, EQ-08-029.
#include "control/rrm/relook.hpp"

#include "core/errors.hpp"

namespace sim::control::rrm {

Time relook_interval(RelookVariant v, Time t_min_us) {
  switch (v) {
    case RelookVariant::NOMINAL: return kNoTime;
    case RelookVariant::FAST: return t_min_us;
  }
  return kNoTime;
}

RelookDecision relook_decide(RelookVariant v, std::int32_t i, Time s_q, const JobRecord* unstarted, Time t_min_us,
                             Time t) {
  RelookDecision out;
  if (i < 1) {   // 8.11 domain: a miss look counts itself in consecutive_misses_after
    core::abort_run_from(core::Source::HOST_JOB, core::ErrorClass::RES, t, "INTERNAL",
                         "relook after a miss look with {} consecutive misses", i);
  }
  const Time delta = relook_interval(v, t_min_us);
  if (delta == kNoTime) return out;  // NOMINAL: no relook
  out.t_rl = core::time_add_or_abort(s_q, delta, t);
  if (unstarted == nullptr) {  // new job (t_rl, t_rl + Delta)
    out.action = RelookAction::CREATE;
    out.release_us = out.t_rl;
    out.deadline_us = core::time_add_or_abort(out.t_rl, delta, t);
    return out;
  }
  if (unstarted->release_us > out.t_rl) {  // advance, keeping the relative deadline d_J - r_J
    out.action = RelookAction::ADVANCE;
    out.release_us = out.t_rl;
    // d_J - r_J can be negative after a clamp (8.2.3 allows r_J > d_J): a signed offset, not a time, so the sum is
    // taken in int64 and range checked.
    const std::int64_t rel = unstarted->deadline_us - unstarted->release_us;
    const std::int64_t d = static_cast<std::int64_t>(out.t_rl) + rel;
    if (!core::time_in_range(d)) {
      core::abort_run_from(core::Source::HOST_JOB, core::ErrorClass::RES, t, "TIME_OVERFLOW", "relook deadline {} + {}",
                           out.t_rl, rel);
    }
    out.deadline_us = d;
    return out;
  }
  out.action = RelookAction::KEEP;
  out.release_us = unstarted->release_us;
  out.deadline_us = unstarted->deadline_us;
  return out;
}

}  // namespace sim::control::rrm
