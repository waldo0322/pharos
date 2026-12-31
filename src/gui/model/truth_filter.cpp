// SPDX-License-Identifier: MIT
#include "gui/model/truth_filter.hpp"

namespace sim::gui {

namespace {

constexpr std::uint32_t bit(int c) noexcept { return 1u << c; }

}  // namespace

EventRowView operator_view_event(std::string_view event, std::string_view source, std::string_view code) noexcept {
  EventRowView v;
  if (source == "TARGET_SIM") {
    if (event != "CUE") {  // TRUTH_SPAWN, TRUTH_END
      v.visible = false;
      return v;
    }
    // CUE: no target_id; of the arguments only the cue measurement columns i1, f1-f3 (the Cue message of CH03 3.2).
    v.blank = bit(kEvTarget) | bit(kEvTrack) | bit(kEvJob) | bit(kEvDet) | bit(kEvReason) | bit(kEvCode) |
              bit(kEvI2) | bit(kEvTag);
    return v;
  }
  if (source == "EVALUATOR") {
    v.visible = false;
    return v;
  }
  if (source == "SENSOR") {
    if (event == "WARNING" && code == "W-SAMEBIN") {
      v.visible = false;
      return v;
    }
    v.blank |= bit(kEvTarget);
  }
  if (event == "SCENARIO_END") v.blank |= bit(kEvI1);  // live targets
  return v;
}

bool operator_view_hides_count(std::string_view token) noexcept {
  return token == "N_TARGETS" || token == "N_EVALUATED" || token == "N_EXCLUDED" || token == "N_MAN_UNDETECTED";
}

bool operator_view_hides_warning_class(std::string_view w_class) noexcept {
  return w_class == "W-SAMEBIN" || w_class == "W-UNCUED" || w_class == "W-CUEOUTCOV" || w_class == "W-EVLBWCLAMP" ||
         w_class == "W-NEESPD";
}

bool truth_column(Ring r, int column) noexcept {
  if (column < 0 || column >= kRingColumns[ring_index(r)]) return false;
  switch (r) {
    case Ring::DWELL_TRUTH:
    case Ring::TRUTH: return true;
    case Ring::DET: return column >= 25;    // truth_provenance, truth_merged, truth_false_alarm, truth_n_contrib
    case Ring::LOOK: return column >= 97 && column <= 124;   // truth_target_id ... man3
    case Ring::DWELL:                       // dwells.csv 1 - 22: no truth column
    case Ring::EVENT:                       // events.csv: rows and cells by operator_view_event()
    case Ring::EVAL:                        // eval_events.csv: hidden as rows (13.2.10, source EVALUATOR)
    case Ring::OCC: return false;
  }
  return false;
}

bool operator_view_shows_metric(int e) noexcept {
  return (e >= 27 && e <= 31) || (e >= 36 && e <= 44) || e == 69 || e == 70 || (e >= 76 && e <= 79) ||
         (e >= 83 && e <= 87);
}

}  // namespace sim::gui
