// SPDX-License-Identifier: MIT
// src/core/records/log_codes.hpp (sim_core, header-only). Code tables of the CSV logs that producers and the record
// bus share:
//   - the events.csv event table of CH12 12.3.2 (name, queue class, source, minimum log level);
//   - the warning classes recorded in events.csv (CH02 2.4b.2 rows with location `events`) in table order, which is
//     also the order of the summary.csv WARN_COUNT rows (CH12 12.6.4);
//   - the fixed summary.csv row set of CH12 12.6.4: the 84 CH11 metric rows and the 27 count rows.
// The CH12 12.8.2 record codes (task kinds, end reasons, forms, ...) and their tokens are in core/records/codes.hpp.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "core/errors.hpp"          // core::Source, source_token
#include "core/records/codes.hpp"   // records::Form

namespace sim::core::records {

// Log levels as numbers (CH12 12.1a.1); sim_log's LogLevel has the same values.
inline constexpr std::uint8_t kLevelL0 = 0;
inline constexpr std::uint8_t kLevelL1 = 1;
inline constexpr std::uint8_t kLevelL2 = 2;
inline constexpr std::uint8_t kLevelL3 = 3;

// --- events.csv events (CH12 12.3.2), in table order ----------------------------------------------------------------

enum class Event : std::uint8_t {
  RUN_START, CFG_WARNING, TRUTH_SPAWN, TRUTH_END, CUE, TRACK_INIT, TRACK_CONFIRM, TRACK_DELETE, COVERAGE_EXIT,
  TRACK_REJECT, TRACK_SHED, PLUGIN_ERROR, PLUGIN_COUNT, WARNING, RUN_ERROR, SCENARIO_END, RUN_END,
  CLAMP_MIN_REVISIT, DEADLINE_MISS, JOB_DISCARD, JOB_CANCEL, JOB_UNSERVED, STOP_START, STOP_END, DECISION_REPORT,
  BLOCK_START, BLOCK_END, PLAN_REJECT, RELOOK_ADVANCE, RELOOK_CREATE, JOB_REQUEST, JOB_UPDATE, PLAN_SUBMIT,
  PLAN_UNFIX, LOOK_START, LOOK_END, JOB_RELEASE, HOOK_LOOK_COMPLETE, HOOK_TRACK_DELETED, HOOK_TRACK_CONFIRMED,
  HOOK_JOB_DISCARDED, FRAME_BOUNDARY, PLUGIN_TIMER, TRACK_UPDATE, UNASSOCIATED_DETECTION, PDEST_UPDATE, TRACK_ADMISSION };
inline constexpr std::size_t kEventCount = 47;
// RUN_ERROR is the event ERROR (the identifier ERROR is a macro of the Windows headers).

struct EventInfo {
  std::string_view name;
  std::int8_t qclass;        // processing class of the queue event (CH03 3.2.2); -1 for a record event (empty cell)
  Source source;             // the table's source; WARNING and ERROR: the raising component (any_source)
  bool any_source;
  std::uint8_t min_level;    // WARNING: L1, but the high-frequency classes are L3 (warn_class_min_level)
};

inline constexpr std::array<EventInfo, kEventCount> kEvents = {{
    {"RUN_START", -1, Source::ENGINE, false, kLevelL1},
    {"CFG_WARNING", -1, Source::ENGINE, false, kLevelL1},
    {"TRUTH_SPAWN", 1, Source::TARGET_SIM, false, kLevelL1},
    {"TRUTH_END", 1, Source::TARGET_SIM, false, kLevelL1},
    {"CUE", 5, Source::TARGET_SIM, false, kLevelL1},
    {"TRACK_INIT", 5, Source::TRACK_MGMT, false, kLevelL1},
    {"TRACK_CONFIRM", 5, Source::TRACK_MGMT, false, kLevelL1},
    {"TRACK_DELETE", -1, Source::TRACK_MGMT, false, kLevelL1},
    {"COVERAGE_EXIT", -1, Source::TRACK_MGMT, false, kLevelL1},
    {"TRACK_REJECT", -1, Source::PLUGIN, false, kLevelL1},
    {"TRACK_SHED", -1, Source::PLUGIN, false, kLevelL1},
    {"PLUGIN_ERROR", -1, Source::PLUGIN, false, kLevelL1},
    {"PLUGIN_COUNT", -1, Source::PLUGIN, false, kLevelL1},
    {"WARNING", -1, Source::ENGINE, true, kLevelL1},
    {"ERROR", -1, Source::ENGINE, true, kLevelL1},
    {"SCENARIO_END", 9, Source::ENGINE, false, kLevelL1},
    {"RUN_END", -1, Source::ENGINE, false, kLevelL1},
    {"CLAMP_MIN_REVISIT", -1, Source::DISPATCHER, false, kLevelL2},
    {"DEADLINE_MISS", -1, Source::DISPATCHER, false, kLevelL2},
    {"JOB_DISCARD", -1, Source::DISPATCHER, false, kLevelL2},
    {"JOB_CANCEL", -1, Source::DISPATCHER, false, kLevelL2},
    {"JOB_UNSERVED", -1, Source::DISPATCHER, false, kLevelL2},
    {"STOP_START", -1, Source::DISPATCHER, false, kLevelL2},
    {"STOP_END", -1, Source::DISPATCHER, false, kLevelL2},
    {"DECISION_REPORT", -1, Source::PLUGIN, false, kLevelL2},
    {"BLOCK_START", -1, Source::SEARCH_MGR, false, kLevelL2},
    {"BLOCK_END", -1, Source::SEARCH_MGR, false, kLevelL2},
    {"PLAN_REJECT", -1, Source::PLUGIN, false, kLevelL2},
    {"RELOOK_ADVANCE", -1, Source::HOST_JOB, false, kLevelL2},
    {"RELOOK_CREATE", -1, Source::HOST_JOB, false, kLevelL2},
    {"JOB_REQUEST", -1, Source::DISPATCHER, false, kLevelL3},
    {"JOB_UPDATE", -1, Source::DISPATCHER, false, kLevelL3},
    {"PLAN_SUBMIT", -1, Source::PLUGIN, false, kLevelL3},
    {"PLAN_UNFIX", -1, Source::DISPATCHER, false, kLevelL3},
    {"LOOK_START", -1, Source::DISPATCHER, false, kLevelL3},
    {"LOOK_END", 2, Source::DISPATCHER, false, kLevelL3},
    {"JOB_RELEASE", 7, Source::DISPATCHER, false, kLevelL3},
    {"HOOK_LOOK_COMPLETE", 4, Source::PLUGIN, false, kLevelL3},
    {"HOOK_TRACK_DELETED", 4, Source::PLUGIN, false, kLevelL3},
    {"HOOK_TRACK_CONFIRMED", 4, Source::PLUGIN, false, kLevelL3},
    {"HOOK_JOB_DISCARDED", 4, Source::PLUGIN, false, kLevelL3},
    {"FRAME_BOUNDARY", 6, Source::SEARCH_MGR, false, kLevelL3},
    {"PLUGIN_TIMER", 6, Source::PLUGIN, false, kLevelL3},
    {"TRACK_UPDATE", -1, Source::TRACKER, false, kLevelL3},
    {"UNASSOCIATED_DETECTION", -1, Source::TRACKER, false, kLevelL3},
    {"PDEST_UPDATE", -1, Source::TRACK_MGMT, false, kLevelL3},
    {"TRACK_ADMISSION", -1, Source::PLUGIN, false, kLevelL1},
}};

constexpr const EventInfo& event_info(Event e) noexcept { return kEvents[static_cast<std::size_t>(e)]; }
constexpr std::string_view token(Event e) noexcept { return event_info(e).name; }

constexpr std::optional<Event> find_event(std::string_view name) noexcept {
  for (std::size_t i = 0; i < kEvents.size(); ++i) {
    if (kEvents[i].name == name) return static_cast<Event>(i);
  }
  return std::nullopt;
}

// --- warning classes recorded in events.csv (CH02 2.4b.2, location `events`), in table order -------------------

struct WarnClassInfo {
  std::string_view name;
  std::uint8_t min_level;   // events.csv minimum level; L3 for the high-frequency classes (CH12 12.3.2)
};

inline constexpr std::size_t kWarnClassCount = 14;
inline constexpr std::array<WarnClassInfo, kWarnClassCount> kWarnClasses = {{
    {"W-NUMBOUND", kLevelL3},
    {"W-SAMEBIN", kLevelL3},
    {"W-MONODOMAIN", kLevelL3},
    {"W-BACKPRED", kLevelL3},
    {"W-CUEDUP", kLevelL1},
    {"W-PDEST", kLevelL1},
    {"W-POINTFOV", kLevelL1},
    {"W-POINTRMIN", kLevelL1},
    {"W-PLG", kLevelL1},
    {"W-UNCUED", kLevelL1},
    {"W-CUEOUTCOV", kLevelL1},
    {"W-EVLBWCLAMP", kLevelL1},
    {"W-EVLRMIN", kLevelL1},
    {"W-NEESPD", kLevelL1},
}};

constexpr std::optional<std::size_t> find_warn_class(std::string_view name) noexcept {
  for (std::size_t i = 0; i < kWarnClasses.size(); ++i) {
    if (kWarnClasses[i].name == name) return i;
  }
  return std::nullopt;
}

// --- fixed summary.csv row set (CH12 12.6.4) -------------------------------------------------------------------------

struct SummaryRowDef {
  std::uint32_t e;           // CH11 metric index; 0 for a count row (METRIC record e = 0, empty CSV cell)
  std::string_view metric;   // metric token
  std::string_view group;    // group token
  Form form;
};

// The 84 CH11 metric rows with a run value: e = 1 - 89 without 61, 62, 68 (numbers not used, CH12 12.6.4) and the
// KM rows 74, 75.
inline constexpr std::size_t kCh11MetricRowCount = 84;
inline constexpr std::array<SummaryRowDef, kCh11MetricRowCount> kCh11MetricRows = {{
    {1, "FAIL_FRAC", "ALL", Form::RATIO},
    {2, "FAIL_F0_FRAC", "ALL", Form::RATIO},
    {3, "FAIL_F1_FRAC", "ALL", Form::RATIO},
    {4, "FAIL_F2A_FRAC", "ALL", Form::RATIO},
    {5, "FAIL_F2B_FRAC", "ALL", Form::RATIO},
    {6, "FAIL_F3_FRAC", "ALL", Form::RATIO},
    {7, "TSR_DL_FRAC", "ALL", Form::RATIO},
    {8, "W_SUCCESS_SUM", "ALL", Form::MEAN},
    {9, "TC_FRAC", "ALL", Form::RATIO},
    {10, "RMSE_POS_M", "ALL", Form::RMS},
    {11, "RMSE_VEL_MPS", "ALL", Form::RMS},
    {12, "RMSE_POS_MAN0_M", "ALL", Form::RMS},
    {13, "RMSE_POS_NOMAN0_M", "ALL", Form::RMS},
    {14, "RMSE_POS_MAN1_M", "ALL", Form::RMS},
    {15, "RMSE_POS_NOMAN1_M", "ALL", Form::RMS},
    {16, "RMSE_VEL_MAN0_MPS", "ALL", Form::RMS},
    {17, "RMSE_VEL_NOMAN0_MPS", "ALL", Form::RMS},
    {18, "RMSE_VEL_MAN1_MPS", "ALL", Form::RMS},
    {19, "RMSE_VEL_NOMAN1_MPS", "ALL", Form::RMS},
    {20, "AIM_ERR_RMS_R_M", "ALL", Form::RMS},
    {21, "AIM_ERR_RMS_CROSS_M", "ALL", Form::RMS},
    {22, "AIM_ERR_NORM_MEAN", "ALL", Form::RATIO},
    {23, "POINT_LOSS_MEAN_DB", "ALL", Form::RATIO},
    {24, "NEES3_MEAN", "ALL", Form::RATIO},
    {25, "NEES6_MEAN", "ALL", Form::RATIO},
    {26, "NIS_MEAN", "ALL", Form::RATIO},
    {27, "DEADLINE_MISS_FRAC", "ALL", Form::RATIO},
    {28, "LATENESS_Q0_US", "ALL", Form::QUANT},
    {29, "LATENESS_Q1_US", "ALL", Form::QUANT},
    {30, "LATENESS_Q2_US", "ALL", Form::QUANT},
    {31, "LATENESS_MAX_US", "ALL", Form::QUANT},
    {32, "INTERVAL_MEAN_US", "ALL", Form::RATIO},
    {33, "INTERVAL_MAX_US", "ALL", Form::QUANT},
    {34, "JITTER_RMS_US", "ALL", Form::RMS},
    {35, "UPDATE_GAP_MAX_MEAN_US", "ALL", Form::RATIO},
    {36, "OCC_TRACK_FRAC", "ALL", Form::MEAN},
    {37, "OCC_INIT_CONFIRM_FRAC", "ALL", Form::MEAN},
    {38, "OCC_SEARCH_FRAC", "ALL", Form::MEAN},
    {39, "OCC_RESERVED_FRAC", "ALL", Form::MEAN},
    {40, "OCC_OVERHEAD_FRAC", "ALL", Form::MEAN},
    {41, "OCC_IDLE_FRAC", "ALL", Form::MEAN},
    {42, "U_NOM_MEAN_FRAC", "ALL", Form::MEAN},
    {43, "U_NOM_END_FRAC", "ALL", Form::MEAN},
    {44, "CLAMP_FRAC", "ALL", Form::RATIO},
    {45, "ACQ_DELAY_MEAN_US", "ALL", Form::RATIO},
    {46, "E_BAR_JPS", "ALL", Form::RATIO},
    {47, "T_BAR", "ALL", Form::RATIO},
    {48, "C1_JPS", "ALL", Form::RATIO},
    {49, "C2_JPS", "ALL", Form::RATIO},
    {50, "SAMPLE_PERIOD_MEAN_S", "ALL", Form::RATIO},
    {51, "GOSPA_MEAN_M", "ALL", Form::MEAN},
    {52, "GOSPA_LOC_M", "ALL", Form::MEAN},
    {53, "GOSPA_MISS_M", "ALL", Form::MEAN},
    {54, "GOSPA_FALSE_M", "ALL", Form::MEAN},
    {55, "MISASSOC_FRAC", "ALL", Form::RATIO},
    {56, "N_SWAP", "ALL", Form::MEAN},
    {57, "DEL_DELAY_MEAN_US", "ALL", Form::RATIO},
    {58, "WASTED_BEAM_FRAC", "ALL", Form::RATIO},
    {59, "N_FALSE_TRACKS", "ALL", Form::MEAN},
    {60, "N_REDUNDANT_TRACKS", "ALL", Form::MEAN},
    {63, "COVEXIT_PRED_FRAC", "ALL", Form::RATIO},
    {64, "RMSE_GRID_POS_M", "ALL", Form::RMS},
    {65, "RMSE_GRID_VEL_MPS", "ALL", Form::RMS},
    {66, "RMSE_GRID_ACC_MPS2", "ALL", Form::RMS},
    {67, "MAN_DET_DELAY_MEAN_US", "ALL", Form::RATIO},
    {69, "LATENESS_RUNMAX_Q50_US", "ALL", Form::QUANT},
    {70, "LATENESS_RUNMAX_Q95_US", "ALL", Form::QUANT},
    {71, "INTERVAL_RUNMAX_Q50_US", "ALL", Form::QUANT},
    {72, "INTERVAL_RUNMAX_Q95_US", "ALL", Form::QUANT},
    {73, "COVEXIT_PRED_RESID_FRAC", "ALL", Form::RATIO},
    {76, "INTERVAL_MEAN_ALLTRK_US", "ALL", Form::RATIO},
    {77, "INTERVAL_MAX_ALLTRK_US", "ALL", Form::QUANT},
    {78, "JITTER_RMS_ALLTRK_US", "ALL", Form::RMS},
    {79, "UPDATE_GAP_MAX_MEAN_ALLTRK_US", "ALL", Form::RATIO},
    {80, "TC_ANY_FRAC", "ALL", Form::RATIO},
    {81, "LOWELEV_FRAC", "ALL", Form::RATIO},
    {82, "RMSE_ACC_MPS2", "ALL", Form::RMS},
    {83, "DEADLINE_MISS_REQ_FRAC", "ALL", Form::RATIO},
    {84, "DEADLINE_POSTPONED_FRAC", "ALL", Form::RATIO},
    {85, "CANCEL_BEFORE_DEADLINE_FRAC", "ALL", Form::RATIO},
    {86, "DEADLINE_NONIMPLICIT_FRAC", "ALL", Form::RATIO},
    {87, "DEADLINE_MISS_SEARCH_FRAC", "ALL", Form::RATIO},
    {88, "CROWDED_LOOK_FRAC", "ALL", Form::RATIO},
    {89, "TRACK_LOOK_DWELLS_MEAN", "ALL", Form::RATIO},
}};

// The count rows in table order, WARN_COUNT excluded (the record bus appends those, one per kWarnClasses entry).
inline constexpr std::size_t kCountRowCount = 27;
inline constexpr std::array<SummaryRowDef, kCountRowCount> kCountRows = {{
    {0, "N_TARGETS", "ALL", Form::COUNT},
    {0, "N_TARGETS", "CLASS_AIRCRAFT", Form::COUNT},
    {0, "N_EVALUATED", "ALL", Form::COUNT},
    {0, "N_EXCLUDED", "NO_COVERAGE", Form::COUNT},
    {0, "N_EXCLUDED", "NO_CUE", Form::COUNT},
    {0, "N_EXCLUDED", "SHORT", Form::COUNT},
    {0, "N_TRACKS", "ALL", Form::COUNT},
    {0, "N_LOOKS", "KIND_TRACK", Form::COUNT},
    {0, "N_LOOKS", "KIND_INIT", Form::COUNT},
    {0, "N_LOOKS", "KIND_CONFIRM", Form::COUNT},
    {0, "N_LOOKS", "KIND_SEARCH", Form::COUNT},
    {0, "N_JOBS_DISCARDED", "KIND_TRACK", Form::COUNT},
    {0, "N_JOBS_DISCARDED", "KIND_INIT", Form::COUNT},
    {0, "N_JOBS_DISCARDED", "KIND_CONFIRM", Form::COUNT},
    {0, "N_JOBS_DISCARDED", "KIND_SEARCH", Form::COUNT},
    {0, "N_JOBS_CANCELLED", "KIND_TRACK", Form::COUNT},
    {0, "N_JOBS_CANCELLED", "KIND_INIT", Form::COUNT},
    {0, "N_JOBS_CANCELLED", "KIND_CONFIRM", Form::COUNT},
    {0, "N_JOBS_CANCELLED", "KIND_SEARCH", Form::COUNT},
    {0, "N_JOBS_UNSERVED", "KIND_TRACK", Form::COUNT},
    {0, "N_JOBS_UNSERVED", "KIND_INIT", Form::COUNT},
    {0, "N_JOBS_UNSERVED", "KIND_CONFIRM", Form::COUNT},
    {0, "N_JOBS_UNSERVED", "KIND_SEARCH", Form::COUNT},
    {0, "N_CLAMP", "ALL", Form::COUNT},
    {0, "N_STOPS", "DECISION", Form::COUNT},
    {0, "N_DECISIONS", "ALL", Form::COUNT},
    {0, "N_MAN_UNDETECTED", "ALL", Form::COUNT},
}};

inline constexpr std::string_view kWarnCountMetric = "WARN_COUNT";

// Rows of the fixed set: 84 + 27 + 14 = 125.
inline constexpr std::size_t kSummaryRowCount = kCh11MetricRowCount + kCountRowCount + kWarnClassCount;

}  // namespace sim::core::records
