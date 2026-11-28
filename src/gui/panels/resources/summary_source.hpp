// SPDX-License-Identifier: MIT
// The summary.csv of the run on screen for RESOURCES in FINISHED (CH13 13.2.9: in FINISHED the screen shows the values
// of summary.csv) and at the end of a replay: the file of the view model's run folder (ViewModel::run_folder, CH12
// 12.1.2), read whole and parsed once per folder. A rewritten folder (RERUN_SAME overwrites it) is read
// again: its DONE file is compared at most once per second of the frame wall clock.
#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <string>

#include "gui/model/view_model.hpp"
#include "gui/panels/resources/summary_table.hpp"

namespace sim::gui::resources {

class RunFolderSummary {
 public:
  // nullptr when the view model names no run folder or the folder has no readable summary.csv.
  const SummaryTable* get(const ViewModel& vm);

 private:
  std::string folder_;
  std::string done_;                 // DONE bytes when the table was read
  std::int64_t checked_w_ = std::numeric_limits<std::int64_t>::min();
  std::optional<SummaryTable> table_;
};

}  // namespace sim::gui::resources
