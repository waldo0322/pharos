// SPDX-License-Identifier: MIT
#pragma once

#include "gui/display/ring_columns.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui {

inline bool has_observation_history(const ViewModel& vm, std::int64_t id, bool aircraft) {
  if (!vm.stores || id < 0 || (aircraft && !vm.truth_shown)) return false;
  constexpr int track = display::column_index(Ring::LOOK, "track_id");
  constexpr int target = display::column_index(Ring::LOOK, "truth_target_id");
  static_assert(track >= 0 && target >= 0);
  const auto& looks = (*vm.stores)[Ring::LOOK];
  for (std::size_t i = 0; i < looks.size(); ++i)
    if (cell_as_int(looks.row(i)[aircraft ? target : track]) == id) return true;
  return false;
}

}  // namespace sim::gui
