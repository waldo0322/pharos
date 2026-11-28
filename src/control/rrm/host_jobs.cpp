// SPDX-License-Identifier: MIT
// src/control/rrm/host_jobs.cpp (sim_control). MDL-RRM-HOSTJOB-v1 (CH08 8.12): the INIT / CONFIRM looks of an INIT
// track (EQ-08-030), and the cancellation of a track's unstarted jobs at termination (Algorithm 8.18, TRACK_END).
#include <algorithm>
#include <vector>

#include "control/rrm/release_rule.hpp"
#include "control/rrm/timeline.hpp"
#include "core/errors.hpp"

namespace sim::control::rrm {

void ResourceManager::on_track_init(TrackId track, Time now) {   // TRACK_INIT: t_c = this processing time
  (void)request_host_look(track, JobKind::INIT, now);
}

JobId ResourceManager::request_host_look(TrackId track, JobKind kind, Time now) {
  if (kind != JobKind::INIT && kind != JobKind::CONFIRM) {
    core::abort_run_from(core::Source::HOST_JOB, core::ErrorClass::RES, now, "INTERNAL", "host look of kind {} for track {}",
                         static_cast<int>(kind), track);
  }
  std::optional<Time> s_n;
  if (const auto it = last_host_start_.find(track); it != last_host_start_.end()) s_n = it->second;
  const ReleaseResult rr = host_release(s_n, now, cfg_.min_revisit_us, cfg_.acq_deadline_us);   // EQ-08-030
  NewJob nj;
  nj.kind = kind;
  nj.track = track;
  nj.task_id = track;
  nj.mode = ReleaseMode::EXPLICIT;   // host jobs: EXPLICIT, clamped, no expiry
  nj.r_req = rr.r_req;
  nj.d = rr.d;
  nj.k = cfg_.init_dwells;           // k_init for INIT and CONFIRM looks
  nj.weight = class_weight(track);   // class weight of the INIT track (ADR-0087)
  return create_job(nj, now).id;
}

void ResourceManager::cancel_jobs_of_track(TrackId track, Time now) {
  std::vector<JobId> ids;
  for (JobKind k : {JobKind::TRACK, JobKind::INIT, JobKind::CONFIRM}) {
    if (const JobRecord* j = jobs_.unstarted_of(TaskKey{k, track})) ids.push_back(j->id);
  }
  std::sort(ids.begin(), ids.end());   // JobId ascending (CH02 2.3.2 step 4)
  for (JobId id : ids) cancel(*jobs_.find(id), EndCause::TRACK_END, now);
}

}  // namespace sim::control::rrm
