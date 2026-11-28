// SPDX-License-Identifier: MIT
// src/control/rrm/search_manager.cpp (sim_control). MDL-RRM-SEARCH-v1:SCHEDULED (CH08 8.8.1): frame boundaries and
// Algorithm 8.7 SEARCH_NEXT, one task per cell with the frame as relative deadline (EQ-08-024). Search occupies beam
// time only: a search look makes no dwell command and calls neither the sensor nor the tracker (Algorithm 8.5, 8.6).
// rho_s (EQ-08-025) is rho_search() of timeline.cpp. RESERVED blocks are in dispatcher.cpp (Algorithms 8.10, 8.11).
#include "control/rrm/release_rule.hpp"
#include "control/rrm/timeline.hpp"
#include "core/errors.hpp"

namespace sim::control::rrm {

using core::EventKind;
using core::make_item;

void ResourceManager::on_frame_boundary(std::uint64_t m, Time now) {   // 8.8.1 "frame boundary"
  const SearchConfig& s = cfg_.search;
  // The queue event's events.csv row comes before every record of its processing (CH03 3.2.1, CH12 12.3.2).
  rec({.token = "FRAME_BOUNDARY", .t_us = now, .i1 = static_cast<std::int64_t>(m)});
  if (m == 0) {   // the first job of every cell task, in cell order
    for (std::int64_t c = 0; c < s.dwells_per_frame; ++c) search_next_task(static_cast<std::uint64_t>(c), nullptr, now);
  }
  const Time next = core::time_add_or_abort(s.phase_us, core::time_mul_or_abort(static_cast<Time>(m + 1), s.frame_us, now),
                                            now);
  if (next < cfg_.t_end_us) queue_.enqueue(make_item(EventKind::FRAME_BOUNDARY, next, 0, 0, m + 1));
  // L2 -> L3 on_frame(m) follows in the plugin host (CH02 2.3.2a FRAME_BOUNDARY row).
}

void ResourceManager::search_next(JobId id, Time now) {   // Algorithm 8.6 (c)
  const JobRecord* j = jobs_.find(id);
  if (j == nullptr || j->kind != JobKind::SEARCH) {
    core::abort_run_from(core::Source::SEARCH_MGR, core::ErrorClass::RES, now, "INTERNAL",
                         "search_next for job {} that is not a search job", id);
  }
  search_next_task(j->task_id, j, now);
}

void ResourceManager::search_next_task(std::uint64_t c, const JobRecord* prev, Time now) {   // Algorithm 8.7
  const SearchConfig& s = cfg_.search;
  const Time t_s = s.frame_us / s.dwells_per_frame;
  const Time first = core::time_add_or_abort(s.phase_us, core::time_mul_or_abort(static_cast<Time>(c), t_s, now), now);
  const ReleaseResult rr = search_release(cfg_.overload, s.frame_us, prev, first, now);   // D_s = T_f
  NewJob nj;
  nj.kind = JobKind::SEARCH;
  nj.track = 0;
  nj.task_id = c;
  nj.mode = ReleaseMode::EXPLICIT;
  nj.r_req = rr.r_req;
  nj.d = rr.d;
  nj.x = rr.x;
  nj.k = 1;
  nj.weight = s.weight;
  nj.cell = static_cast<std::int32_t>(c);
  create_job(nj, now);   // Algorithm 8.1, no clamp
}

}  // namespace sim::control::rrm
