// SPDX-License-Identifier: MIT
#include "gui/panels/detail/detail_windows.hpp"

#include <algorithm>

namespace sim::gui::detail {

namespace {

void insert_sorted(std::vector<TrackId>& v, TrackId id) {
  const auto at = std::lower_bound(v.begin(), v.end(), id);
  if (at == v.end() || *at != id) v.insert(at, id);
}

}  // namespace

std::string WindowKey::child_id() const {
  return target ? "TARGET-DETAIL/T" + std::to_string(id) : "TARGET-DETAIL/" + std::to_string(id);
}

std::int64_t bound_target(TrackId track, std::span<const EvalTrackRow> eval, const HistoryIndex& index) noexcept {
  const auto it = std::lower_bound(eval.begin(), eval.end(), track,
                                   [](const EvalTrackRow& r, TrackId id) { return r.id < id; });
  if (it != eval.end() && it->id == track && it->has_target()) return it->target_id;
  const TrackHistory* h = index.track(track);
  return h != nullptr ? h->bound_target : kNoTargetId;
}

std::vector<TrackId> tracks_of_target(std::int64_t target, std::span<const EvalTrackRow> eval,
                                      const HistoryIndex& index) {
  std::vector<TrackId> out(index.tracks_of_target(target).begin(), index.tracks_of_target(target).end());
  for (const EvalTrackRow& r : eval) {
    if (r.target_id == target) insert_sorted(out, r.id);
  }
  return out;
}

std::vector<WindowKey> detail_windows(const Selection& selection, bool truth_shown, std::span<const EvalTrackRow> eval,
                                      const HistoryIndex& index) {
  std::vector<WindowKey> out;
  const auto find = [&out](bool target, std::int64_t id) {
    return std::find_if(out.begin(), out.end(), [&](const WindowKey& k) { return k.target == target && k.id == id; });
  };
  if (!truth_shown) {
    for (TrackId k : selection.tracks) {
      if (k == 0 || find(false, k) != out.end()) continue;
      out.push_back(WindowKey{false, k, {k}});
    }
    return out;
  }
  const auto target_window = [&](std::int64_t t) -> WindowKey& {
    const auto it = find(true, t);
    if (it != out.end()) return *it;
    out.push_back(WindowKey{true, t, tracks_of_target(t, eval, index)});
    return out.back();
  };
  for (std::int64_t t : selection.targets) {
    if (t >= 0) target_window(t);
  }
  for (TrackId k : selection.tracks) {
    if (k == 0) continue;
    const std::int64_t t = bound_target(k, eval, index);
    if (t >= 0) {
      insert_sorted(target_window(t).tracks, k);
    } else if (find(false, k) == out.end()) {
      out.push_back(WindowKey{false, k, {k}});
    }
  }
  return out;
}

}  // namespace sim::gui::detail
