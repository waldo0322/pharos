// SPDX-License-Identifier: MIT
// Screen text of the COMPARE screen (CH13 13.2.13), headless so that tests read exactly what the screen shows: the
// refusal reasons of the open checks, the verdict banners in their order (warnings above the summary comparison),
// the key-class words, the 2 x 2 count line and the time-axis status. All words come from the string table
// (src/gui/strings/en_compare.toml); IDs, keys, tokens, hashes and numbers are inserted as they are.
#pragma once

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "gui/model/strings.hpp"
#include "gui/panels/compare/compare_logic.hpp"
#include "gui/panels/compare/compare_report.hpp"
#include "gui/panels/compare/compare_session.hpp"

namespace sim::gui::compare {

struct OverviewMetric {
  std::string_view token;
  std::string_view direction;
};

inline constexpr std::array overview_metrics{
    OverviewMetric{"DEADLINE_MISS_FRAC", K("compare.overview.lower")},
    OverviewMetric{"U_NOM_MEAN_FRAC", K("compare.overview.descriptive")},
    OverviewMetric{"FAIL_FRAC", K("compare.overview.lower")},
    OverviewMetric{"FAIL_F1_FRAC", K("compare.overview.lower")},
    OverviewMetric{"RMSE_GRID_POS_M", K("compare.overview.lower")},
    OverviewMetric{"INTERVAL_MEAN_US", K("compare.overview.descriptive")},
    OverviewMetric{"JITTER_RMS_US", K("compare.overview.lower")}};

inline std::string_view metric_direction(const SummaryLine& row, const MetricCheck& check) {
  if (!check.reason.empty()) return check.status;
  const std::string_view id = row.metric;
  constexpr std::string_view higher[]{"W_SUCCESS_SUM", "TSR_DL_FRAC", "TC_FRAC", "TC_ANY_FRAC", "SURVIVAL"};
  constexpr std::string_view lower[]{"N_MAN_UNDETECTED", "POINT_LOSS_MEAN_DB", "CLAMP_FRAC", "N_CLAMP",
      "N_JOBS_DISCARDED", "MISASSOC_FRAC", "N_SWAP", "N_FALSE_TRACKS", "N_REDUNDANT_TRACKS",
      "GOSPA_MEAN_M", "GOSPA_LOC_M", "GOSPA_MISS_M", "GOSPA_FALSE_M"};
  constexpr std::string_view descriptive[]{"N_LOOKS", "N_STOPS", "TRACK_LOOK_DWELLS_MEAN",
      "CROWDED_LOOK_FRAC", "INTERVAL_MEAN_US", "INTERVAL_MEAN_ALLTRK_US", "T_BAR"};
  if (std::ranges::find(higher, id) != std::end(higher)) return "Higher is better";
  if (std::ranges::find(lower, id) != std::end(lower) || id.starts_with("FAIL_") || id.starts_with("RMSE_") ||
      id.starts_with("AIM_ERR_") || id.starts_with("DEADLINE_MISS_") || id.starts_with("LATENESS_") ||
      id.starts_with("JITTER_") || id.find("_DELAY_") != id.npos) return "Lower is better";
  if (std::ranges::find(descriptive, id) != std::end(descriptive) || id.starts_with("U_NOM_") ||
      id.starts_with("OCC_")) return "Descriptive";
  return "—";
}

std::string metric_meaning(const Strings& str, const SummaryLine& row);
std::string metric_unit(const Strings& str, const SummaryLine& row);
std::string metric_tooltip(const Strings& str, const SummaryLine& row);
std::string input_value_text(const std::optional<std::string>& raw, Side side);
// The text of a setting with the unit that the name of the setting ends with. A text that is not a number stays as it is.
std::string with_setting_unit(std::string_view path, std::string shown);
std::string_view outcome_label(const Strings& str, std::string_view token);

const char* side_label(const Strings& s, Side side);

// A folder that failed CH12 12.11.4 (the replay unit's message of its reason).
std::string folder_error_text(const Strings& s, const replay::OpenError& e);
std::string refusal_text(const Strings& s, const Refusal& r);
std::string refusals_text(const Strings& s, std::span<const Refusal> r);  // one line per refusal

enum class BannerKind : std::uint8_t { WARNING, MARK };

struct Banner {
  BannerKind kind = BannerKind::MARK;
  std::string_view id;              // DIFFERENT_BUILD, NON_POLICY, CRN, NOT_CRN, BIT_EXACT, POLICY_ONLY, DECOVH,
                                    // STATIC_TABLE (tests and the script dump)
  std::string text;
  std::vector<std::string> lines;   // DIFFERENT_BUILD: "<field>: <A> | <B>"; NON_POLICY: the keys
};

// The banners of 13.2.13 in screen order: the two warnings first (above the summary comparison), then the marks.
std::vector<Banner> banners(const Strings& s, const CompareReport& r);

std::string class_text(const Strings& s, KeyClass c);
// The cell of a value that one run does not have ("One side only").
std::string absent_text(const Strings& s);
std::string key_count_text(const Strings& s, const Verdict& v, std::size_t n_keys);
std::string pair_counts_text(const Strings& s, const PairCounts& c);
// Why the per-target table is blocked (REQ-GUI-031), with the first 16 characters of both truth hashes.
std::string pairs_blocked_text(const Strings& s, const Verdict& v);
// Time-axis status line; empty when READY.
std::string time_axis_text(const Strings& s, const CompareReport& r, AxisPhase phase, Side error_side,
                           const std::string& error);

}  // namespace sim::gui::compare
