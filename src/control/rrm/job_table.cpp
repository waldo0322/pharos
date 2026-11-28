// SPDX-License-Identifier: MIT
// src/control/rrm/job_table.cpp (sim_control). Job storage and indexes of MDL-RRM-JOB-v1.
#include "control/rrm/job_table.hpp"

#include "core/errors.hpp"

namespace sim::control::rrm {

JobRecord& JobTable::add(const JobRecord& j) {
  if (j.id != next_id()) {
    core::abort_run_from(core::Source::DISPATCHER, core::ErrorClass::RES, j.request_us, "INTERNAL", "job id {} is not the next creation number {}",
                    j.id, next_id());
  }
  if (j.state != JobState::PENDING) {
    core::abort_run_from(core::Source::DISPATCHER, core::ErrorClass::RES, j.request_us, "INTERNAL", "new job {} is not PENDING", j.id);
  }
  const TaskKey task = task_of(j);
  if (unstarted_by_task_.count(task) != 0) {  // J2 is checked by the callers; reaching this is a defect
    core::abort_run_from(core::Source::DISPATCHER, core::ErrorClass::RES, j.request_us, "INTERNAL", "task of job {} already has an unstarted job",
                    j.id);
  }
  jobs_.push_back(j);
  unstarted_by_task_[task] = j.id;
  unstarted_.insert(j.id);
  if (j.kind == JobKind::TRACK) track_jobs_[j.track].push_back(j.id);
  return jobs_.back();
}

JobRecord* JobTable::find(JobId id) noexcept {
  if (id == 0 || id > jobs_.size()) return nullptr;
  return &jobs_[static_cast<std::size_t>(id - 1)];
}

const JobRecord* JobTable::find(JobId id) const noexcept {
  if (id == 0 || id > jobs_.size()) return nullptr;
  return &jobs_[static_cast<std::size_t>(id - 1)];
}

void JobTable::set_state(JobRecord& j, JobState s, Time t) {
  const bool was_unstarted = is_unstarted(j.state);
  j.state = s;
  j.t_state_us = t;
  const TaskKey task = task_of(j);
  if (was_unstarted && !is_unstarted(s)) {
    unstarted_by_task_.erase(task);
    unstarted_.erase(j.id);
    ready_.erase(j.id);
  }
  if (s == JobState::RUNNING || s == JobState::DISCARDED) {
    auto it = basis_by_task_.find(task);
    if (it == basis_by_task_.end() || it->second < j.id) basis_by_task_[task] = j.id;
  }
  if (s != JobState::RELEASED) ready_.erase(j.id);
}

JobRecord* JobTable::unstarted_of(const TaskKey& task) noexcept {
  const auto it = unstarted_by_task_.find(task);
  return it == unstarted_by_task_.end() ? nullptr : find(it->second);
}

const JobRecord* JobTable::unstarted_of(const TaskKey& task) const noexcept {
  const auto it = unstarted_by_task_.find(task);
  return it == unstarted_by_task_.end() ? nullptr : find(it->second);
}

const JobRecord* JobTable::basis_of(const TaskKey& task) const noexcept {
  const auto it = basis_by_task_.find(task);
  return it == basis_by_task_.end() ? nullptr : find(it->second);
}

std::span<const JobId> JobTable::track_jobs(TrackId track) const noexcept {
  const auto it = track_jobs_.find(track);
  if (it == track_jobs_.end()) return {};
  return it->second;
}

}  // namespace sim::control::rrm
