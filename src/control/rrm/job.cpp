// SPDX-License-Identifier: MIT
// src/control/rrm/job.cpp (sim_control). MDL-RRM-JOB-v1 record helpers (CH08 8.2.1, EQ-08-001).
#include "control/rrm/job.hpp"

#include "core/errors.hpp"
#include "core/time.hpp"

namespace sim::control::rrm {

Time exec_time(int k, Time dwell_us, Time beam_switch_us) {
  // k <= 5 and t_d, t_sw are validated configuration values, so the product and sum stay far below 2^62.
  return core::time_add_or_abort(core::time_mul_or_abort(k, dwell_us, kNoTime), beam_switch_us, kNoTime);
}

plugin::JobView to_view(const JobRecord& j, bool mask_host_track) {
  plugin::JobView v{};
  v.id = j.id;
  v.kind = j.kind;
  const bool host = j.kind == JobKind::INIT || j.kind == JobKind::CONFIRM;
  v.track = (mask_host_track && host) ? TrackId{0} : j.track;
  v.state = j.state;
  v.mode = j.mode;
  v.request_us = j.request_us;
  v.release_req_us = j.release_req_us;
  v.release_us = j.release_us;
  v.deadline_us = j.deadline_us;
  v.expiry_us = j.expiry_us;
  v.latest_start_us = j.latest_start_us;
  v.period_us = j.period_us;
  v.fixed_start_us = j.fixed_start_us;
  v.start_us = j.start_us;
  v.end_us = j.end_us;
  v.k = j.k;
  v.waveform = j.waveform;
  v.exec_us = j.exec_us;
  v.clamped = j.clamped;
  v.weight = j.weight;
  v.search_cell = j.search_cell;
  v.version = j.version;
  return v;
}

}  // namespace sim::control::rrm
