// SPDX-License-Identifier: MIT
// src/app/engine_read_view.cpp (sim_app). See engine_read_view.hpp.
#include "app/engine_read_view.hpp"

#include <algorithm>

namespace sim::app {

const TrackView* EngineReadViewImpl::track(TrackId id) const {
  const TrackView* v = tracks_.view(id);
  if (v == nullptr) return nullptr;
  if (pending_generation_ != live_.generation) {
    // CH07 7.13.1 `pending`: the unstarted TRACK job of a track (CH08 J2: at most one per track).
    pending_.clear();
    for (const plugin::JobView& j : rrm_.host_jobs()) {
      if (j.kind != plugin::JobKind::TRACK) continue;
      if (j.state != plugin::JobState::PENDING && j.state != plugin::JobState::RELEASED) continue;
      pending_.push_back(PendingOf{j.track, j.id, PendingInfo{j.release_us, j.deadline_us, j.k, false}});
    }
    std::sort(pending_.begin(), pending_.end(), [](const PendingOf& a, const PendingOf& b) {
      return a.track != b.track ? a.track < b.track : a.job < b.job;
    });
    pending_generation_ = live_.generation;
  }
  track_buf_ = *v;
  track_buf_.pending.reset();
  const auto it = std::lower_bound(pending_.begin(), pending_.end(), id,
                                   [](const PendingOf& p, TrackId t) { return p.track < t; });
  if (it != pending_.end() && it->track == id) track_buf_.pending = it->info;
  return &track_buf_;
}

}  // namespace sim::app
