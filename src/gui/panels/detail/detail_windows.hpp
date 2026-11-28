// SPDX-License-Identifier: MIT
// Which detail windows TARGET-DETAIL shows (CH13 13.2.11): one per selected track in the operator view; in the analyst
// view one per TargetId with the tracks that correspond to that target, and one per selected track that has no
// target. Headless, so the rule is tested without a window.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/snapshot.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/detail/history_index.hpp"

namespace sim::gui::detail {

struct WindowKey {
  bool target = false;          // true: the window of TargetId id (analyst view only)
  std::int64_t id = 0;          // TrackId or TargetId
  std::vector<TrackId> tracks;  // tracks drawn, TrackId ascending (a track window: just id)

  // Dear ImGui ID of the window's child region inside the screen window: "TARGET-DETAIL/<TrackId>" or
  // "TARGET-DETAIL/T<TargetId>" (gui_shell advice: one child per selected track).
  std::string child_id() const;
  bool operator==(const WindowKey&) const = default;
};

// The target a track corresponds to in the analyst view: its current binding in the evaluation table (snapshot
// eval_tracks, target_id != 0), else the bound target of its latest looks.csv row; 0 = none.
std::int64_t bound_target(TrackId track, std::span<const EvalTrackRow> eval, const HistoryIndex& index) noexcept;

// The tracks that correspond to target T: bound to T in eval_tracks now, or named T in a looks.csv row; ascending.
std::vector<TrackId> tracks_of_target(std::int64_t target, std::span<const EvalTrackRow> eval, const HistoryIndex& index);

// Windows in order of first appearance in the selection. Operator view (truth hidden): one per selected track;
// TargetIds are never used. Analyst view: the selected TargetIds first, then for each selected track the window of
// its target (the track is added to it) or, without a target, a track window. Duplicates are merged.
std::vector<WindowKey> detail_windows(const Selection& selection, bool truth_shown, std::span<const EvalTrackRow> eval,
                                      const HistoryIndex& index);

}  // namespace sim::gui::detail
