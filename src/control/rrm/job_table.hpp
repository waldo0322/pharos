// SPDX-License-Identifier: MIT
// src/control/rrm/job_table.hpp (sim_control, internal). MDL-RRM-JOB-v1 job storage: JobId order, the unstarted job of
// each task (J2), the basis job of each task (8.5), the READY set of the dispatcher (8.3.6) and the last TRACK jobs of
// a track (TimelineView::last_deadline_us, EQ-08-039).
#pragma once

#include <cstddef>
#include <deque>
#include <map>
#include <set>
#include <span>
#include <vector>

#include "control/rrm/job.hpp"

namespace sim::control::rrm {

class JobTable {
 public:
  // Appends a job; its id must be size() + 1 (JobIds are creation numbers from 1, CH02 2.4a). References to stored
  // jobs stay valid for the whole run (std::deque), so a handler may hold one while it creates further jobs.
  JobRecord& add(const JobRecord& j);

  [[nodiscard]] std::size_t size() const noexcept { return jobs_.size(); }
  [[nodiscard]] JobId next_id() const noexcept { return jobs_.size() + 1; }
  [[nodiscard]] JobRecord* find(JobId id) noexcept;
  [[nodiscard]] const JobRecord* find(JobId id) const noexcept;

  // State changes keep the indexes right. Every state write of the resource manager goes through set_state.
  void set_state(JobRecord& j, JobState s, Time t);

  [[nodiscard]] JobRecord* unstarted_of(const TaskKey& task) noexcept;
  [[nodiscard]] const JobRecord* unstarted_of(const TaskKey& task) const noexcept;
  // Largest JobId of the task among RUNNING, DONE, DISCARDED (basis job of Algorithm 8.1 / 8.5), or nullptr.
  [[nodiscard]] const JobRecord* basis_of(const TaskKey& task) const noexcept;
  // Unstarted jobs (PENDING, RELEASED), ascending JobId.
  [[nodiscard]] const std::set<JobId>& unstarted_ids() const noexcept { return unstarted_; }
  // TRACK jobs of a track in creation order.
  [[nodiscard]] std::span<const JobId> track_jobs(TrackId track) const noexcept;

  // READY: RELEASED jobs, ascending JobId (CH03 REQ-EXE-009).
  void ready_add(JobId id) { ready_.insert(id); }
  void ready_remove(JobId id) { ready_.erase(id); }
  [[nodiscard]] const std::set<JobId>& ready() const noexcept { return ready_; }

 private:
  std::deque<JobRecord> jobs_;
  std::map<TaskKey, JobId> unstarted_by_task_;
  std::map<TaskKey, JobId> basis_by_task_;
  std::set<JobId> unstarted_;
  std::set<JobId> ready_;
  std::map<TrackId, std::vector<JobId>> track_jobs_;
};

}  // namespace sim::control::rrm
