// SPDX-License-Identifier: MIT
// src/control/rrm/look_rows.cpp (sim_control). The dispatcher's columns of looks.csv (CH12 12.5.1, 12.5.2): every job
// that gets a JOB record (MDL-RRM-JOB-v1 terminal state, or left at T_end, CH08 8.5.2) opens a row; the requests and
// decision reports of its terminal processing fill next_* and n_decisions; fill_look_row hands the columns to
// the record side.
#include <algorithm>

#include "control/rrm/timeline.hpp"
#include "core/errors.hpp"

namespace sim::control::rrm {

// A terminal processing lies inside one microsecond: the JOB record, the processing's end and, for a DONE look, its
// HOOK_LOOK_COMPLETE at the same microsecond (CH12 12.5.1). A row still open from an earlier microsecond can no
// longer be written and is dropped, so that a run without looks.csv rows keeps no history.
void ResourceManager::job_out(const JobRecord& j, Time t, EndCause cause) {
  events_.job_record(j, t, cause);
  std::erase_if(open_rows_, [t](const OpenLookRow& r) { return r.t_term_us < t; });
  open_rows_.push_back(OpenLookRow{j.id, cause, t, 0, 0});
}

void ResourceManager::note_request(const JobRecord& j, Time now) {
  // A SEARCH job has no track: its next_* cells stay empty, and a new SEARCH job is nobody's next job (CH08 8.5.2).
  if (j.track == 0) return;
  for (OpenLookRow& r : open_rows_) {
    if (r.next == 0 && r.t_term_us == now && jobs_.find(r.job)->track == j.track) r.next = j.id;
  }
}

void ResourceManager::note_decision(Time now) {
  for (OpenLookRow& r : open_rows_) {
    if (r.t_term_us == now) ++r.n_decisions;
  }
}

void ResourceManager::fill_look_row(JobId id, Time now) {
  const auto it =
      std::find_if(open_rows_.begin(), open_rows_.end(), [id](const OpenLookRow& r) { return r.job == id; });
  if (it == open_rows_.end()) {
    core::abort_run_from(core::Source::DISPATCHER, core::ErrorClass::RES, now, "INTERNAL",
                         "looks.csv columns of job {}, which has no open row", id);
  }
  const OpenLookRow r = *it;
  open_rows_.erase(it);
  const JobRecord& j = *jobs_.find(id);
  const bool done = j.state == JobState::DONE;
  const bool own = j.kind != JobKind::SEARCH;

  LookColumns c;
  c.job_id = j.id;
  c.kind = j.kind;
  c.track_id = j.track;
  // look_no and interval_us count the track's executed looks: empty for a SEARCH job (CH08 8.5.2, CH12 12.5.2).
  if (done && own) c.look_no = j.look_no;
  c.state = j.state;
  c.end_cause = r.cause;
  c.t_req_us = j.request_us;
  c.release_req_us = j.release_req_us;
  c.release_us = j.release_us;
  c.deadline_us = j.deadline_us;
  c.t_term_us = r.t_term_us;
  if (done) {   // a started job is DONE when its row is written: a RUNNING job never gets a JOB record
    c.start_us = j.start_us;
    c.end_us = j.end_us;
    c.lateness_us = j.end_us - j.deadline_us;
    c.start_delay_us = j.start_us - j.release_us;
    if (own && j.prev_start_us != kNoTime) c.interval_us = j.start_us - j.prev_start_us;
    // wf0 .. wf4 of the k dwells, also for a search look without a dwell command (CH08 8.5.2)
    for (int i = 0; i < j.k; ++i) c.waveform[static_cast<std::size_t>(i)] = j.waveform;
    if (own) {   // aim and threshold of the first dwell command; a search look has none
      c.aim = LookColumns::Aim0{j.first_dwell_us, j.aim0.r_hat_m, j.aim0.b_hat_rad, j.aim0.e_hat_rad, j.threshold_lin};
    }
  }
  c.rel_deadline_us = j.deadline_us - j.release_us;
  c.k = j.k;
  c.dwell_us = j.dwell_us;
  c.clamped = j.clamped;
  if (r.next != 0) {
    const JobRecord& n = *jobs_.find(r.next);
    c.next = NextJobColumns{n.release_us, n.deadline_us, n.k, n.waveform};
  }
  c.n_decisions = r.n_decisions;
  c.combine = cfg_.look_combine;
  // Track management sends columns 38 - 97 for the looks it gives a LookOutcome: every DONE look of a track (CH07
  // 7.13.2). A track cannot end while its look runs (CH08 8.2.4), so every such look has one.
  c.outcome_columns = done && own;
  events_.look_columns(c);
}

}  // namespace sim::control::rrm
