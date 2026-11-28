// SPDX-License-Identifier: MIT
// Operator view (truth display off) of CH13 13.3.2 and 13.2.10 as pure rules, so that EVENTS, RESOURCES, RESULTS and
// DUMP_VIEW apply one closed list (REQ-GUI-022). Hidden counts: the truth and evaluator counts N_TARGETS, N_EVALUATED,
// N_EXCLUDED and N_MAN_UNDETECTED (an evaluator count of undetected maneuvers); shown metrics: only the rt_metrics
// outputs of MDL-EVL-RT-v1 (CH11 11.8).
#pragma once

#include <cstdint>
#include <string_view>

#include "gui/model/ring.hpp"

namespace sim::gui {

// events.csv columns (CH12 12.3.3), 0-based, as in the EVENT ring element.
enum EventColumn : int {
  kEvRun = 0, kEvTime = 1, kEvEvent = 2, kEvQclass = 3, kEvSource = 4, kEvTarget = 5, kEvTrack = 6, kEvJob = 7,
  kEvDet = 8, kEvReason = 9, kEvCode = 10, kEvI1 = 11, kEvI2 = 12, kEvF1 = 13, kEvF2 = 14, kEvF3 = 15, kEvTag = 16
};

struct EventRowView {
  bool visible = true;
  std::uint32_t blank = 0;  // bit c set: column c is shown empty
  bool blanked(int column) const noexcept { return (blank >> column) & 1u; }
};

// 13.2.10 operator-view rule for one events.csv row (event name, source, code W-* / E-*). The analyst view shows all.
EventRowView operator_view_event(std::string_view event, std::string_view source, std::string_view code) noexcept;

// 13.3.2 closed list: summary.csv count rows and WARN_COUNT classes hidden in the operator view.
bool operator_view_hides_count(std::string_view token) noexcept;
bool operator_view_hides_warning_class(std::string_view w_class) noexcept;
// summary.csv metric row e (CH11 numbering) shown in the operator view: the rt_metrics outputs of CH11 11.8 (27 - 31,
// 36 - 44, 69, 70, 76 - 79, 83 - 87).
bool operator_view_shows_metric(int e) noexcept;

// 13.3.2 for record read-outs and copies of ring rows (PPI, B-SCOPE, C-SCOPE, TRACKS, GANTT, TARGET-DETAIL, DUMP_VIEW):
// whether column `column` (0-based, ring element order) is a truth element, shown only in the analyst view. Truth
// columns are every truth_* column (dwells.csv 23 - 45, detections.csv 26 - 29), the looks.csv evaluator block
// 98 - 125 (truth_target_id ... man3, CH12 12.5.2), every column of a DWELL_TRUTH element (a dwell's truth rows exist
// only for the truth) and of a TRUTH element (truth.csv).
bool truth_column(Ring r, int column) noexcept;
inline bool column_shown(Ring r, int column, bool truth_shown) noexcept {
  return truth_shown || !truth_column(r, column);
}

}  // namespace sim::gui
