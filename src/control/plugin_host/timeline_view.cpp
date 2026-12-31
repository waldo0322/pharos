// SPDX-License-Identifier: MIT
// src/control/plugin_host/timeline_view.cpp (sim_control). TimelineView of CH08 8.15.4 as plugins see it: INIT and
// CONFIRM jobs carry track 0 (8.6.4), last_deadline_us and U_nom count visible tracks only (EQ-08-039), deleted
// tracks are the visible tracks that ended, and the block time is nominal (not cut at T_end).
#include "control/plugin_host/host.hpp"
#include "control/rrm/accounting.hpp"

namespace sim::control::plugin_host {

Time HostTimelineView::now() const { return host_.now(); }

plugin::BeamState HostTimelineView::beam_state() const { return host_.rrm().beam(); }

Time HostTimelineView::busy_until_us() const { return host_.rrm().busy_until(host_.now()); }

std::optional<plugin::JobView> HostTimelineView::running() const {
  const rrm::JobRecord* j = host_.rrm().running_job();
  if (j == nullptr) return std::nullopt;
  return rrm::to_view(*j, true);
}

std::span<const plugin::JobView> HostTimelineView::unstarted_jobs() const {
  // A new buffer per call inside a plugin call (earlier spans of the hook stay valid); one reused buffer outside.
  if (!host_.in_plugin_call() && !unstarted_.empty()) unstarted_.resize(1);
  std::vector<plugin::JobView>& buf =
      (host_.in_plugin_call() || unstarted_.empty()) ? unstarted_.emplace_back() : unstarted_.front();
  buf.clear();
  for (JobId id : host_.rrm().jobs().unstarted_ids()) buf.push_back(rrm::to_view(*host_.rrm().record(id), true));
  return buf;
}

Time HostTimelineView::last_deadline_us(TrackId track) const {
  if (!host_.visible(track)) return plugin::kNoTime;
  const std::span<const JobId> ids = host_.rrm().jobs().track_jobs(track);
  if (ids.empty()) return plugin::kNoTime;
  return host_.rrm().record(ids.back())->deadline_us;   // largest JobId, any state
}

std::span<const plugin::DeletedTrack> HostTimelineView::deleted_tracks() const {
  // A copy per call, buffered like unstarted_jobs(): a drop in the same hook extends the host's list.
  if (!host_.in_plugin_call() && !deleted_.empty()) deleted_.resize(1);
  std::vector<plugin::DeletedTrack>& buf =
      (host_.in_plugin_call() || deleted_.empty()) ? deleted_.emplace_back() : deleted_.front();
  const std::span<const plugin::DeletedTrack> ended = host_.deleted_tracks();
  buf.assign(ended.begin(), ended.end());
  return buf;
}

plugin::OccupancyUs HostTimelineView::occupancy() const { return host_.rrm().occupancy(host_.now()); }

std::span<const plugin::StopRecord> HostTimelineView::stops() const { return host_.rrm().stops(); }

double HostTimelineView::nominal_utilization() const {   // EQ-08-039
  double u = host_.rrm().rho_search();
  for (TrackId id : host_.read_visible(plugin::Layer::L1)) {   // TrackId ascending, summed left to right
    const std::span<const JobId> ids = host_.rrm().jobs().track_jobs(id);
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) {   // largest JobId that is not CANCELLED
      const rrm::JobRecord& j = *host_.rrm().record(*it);
      if (j.state == plugin::JobState::CANCELLED) continue;
      u += rrm::utilization_share(j.exec_us, j.deadline_us, j.release_req_us);
      break;
    }
  }
  return u;
}

Time HostTimelineView::next_block_start_us() const { return host_.rrm().next_block_start(host_.now()); }

Time HostTimelineView::pending_overhead_us() const { return host_.rrm().pending_overhead_us(); }

}  // namespace sim::control::plugin_host
