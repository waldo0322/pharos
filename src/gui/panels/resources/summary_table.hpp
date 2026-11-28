// SPDX-License-Identifier: MIT
// summary.csv on the RESOURCES screen (CH13 13.2.9): in FINISHED the screen shows the values of the run's summary.csv
// (CH12 12.6.4) in place of the running values, and in a run with no missed record and no capped store the last
// running calculation (rt_metrics with t_cut = T_end over the stores) equals summary.csv bit for bit (REQ-GUI-015).
// This file reads the file's bytes into rows (the CSV text kept, so an exact copy is the cell itself) and compares
// the last calculation with them. Reading the file is the caller's (the shell or the replay holds the run folder).
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "eval/rt_metrics.hpp"

namespace sim::gui::resources {

struct SummaryRow {
  std::string status;
  std::string hash16;
  std::optional<std::int64_t> e;   // empty for a count row
  std::string metric;
  std::string group;
  std::string form;
  std::string a, b, y, value;      // CSV text; "" = empty cell
  std::int64_t n = 0;
};

struct SummaryTable {
  std::vector<SummaryRow> rows;   // file order
  const SummaryRow* metric_row(std::uint32_t e) const noexcept;
  const SummaryRow* count_row(std::string_view metric, std::string_view group) const noexcept;
};

struct SummaryParse {
  std::optional<SummaryTable> table;
  std::string error;   // why the bytes are not a summary.csv (empty on success)
};
// The 12-column long format of CH12 12.6.4 with its header row; LF line ends (CR before LF is accepted). Columns are
// found by their header names, so the order of the file does not matter.
SummaryParse parse_summary_csv(std::string_view bytes);

// The quantile p of a QUANT row of rt_metrics (CH11 11.10.10 / CH12 12.6.4): 28 - 30 the evaluation.rt.quantiles
// entries 0 - 2 (no entry: the row is not defined), 31 and 77 the maximum (p = 1), 69 0.5, 70 0.95.
// SPEC-GAP: the evaluator keeps this table privately (src/eval/summary.cpp); the GUI needs it for the value column.
std::optional<double> quant_p(std::uint32_t e, std::span<const double> quantiles) noexcept;

// v_r of CH12 EQ-12-015 of one rt_metrics row: a/b (RATIO), sqrt(a/b) (RMS), y (MEAN), Q_p of the multiset (QUANT,
// eval::quantile_nearest_rank); nullopt when the row is not defined.
std::optional<double> metric_value(const eval::RtMetric& m, std::span<const double> quantiles);

enum class FinalMatch : std::uint8_t {
  EQUAL,      // a, b, y and value are the same binary64 bits (counts: the same integer)
  DIFFERENT,
  EXCLUDED,   // metrics 79, 83, 84, 86 without the L3 rows JOB_REQUEST and TRACK_UPDATE (13.2.9)
  NO_ROW      // summary.csv has no such row
};

struct FinalCheckRow {
  std::uint32_t e = 0;           // 0 for a count row
  std::string_view metric;
  std::string_view group;
  FinalMatch match = FinalMatch::EQUAL;
};

struct FinalCheck {
  std::vector<FinalCheckRow> rows;   // the rt_metrics outputs: metric rows in ascending e, then the 18 counts
  std::size_t equal = 0, different = 0, excluded = 0, no_row = 0;
};

// REQ-GUI-015: the last calculation against summary.csv. l3_rows: the EVENT store held the L3 rows.
FinalCheck compare_with_summary(const eval::RtValues& rt, std::span<const double> quantiles, const SummaryTable& s,
                                bool l3_rows);

// True for the metrics whose inputs come from L3 event rows (CH11 11.8: 79, 83, 84, 86 and the EXPLICIT share).
constexpr bool needs_l3_rows(std::uint32_t e) noexcept { return e == 79 || e == 83 || e == 84 || e == 86; }

// The group of the i-th entry of RtValues::counts (eval_core decision: position gives the group, CH12 12.6.4 order:
// N_LOOKS, N_JOBS_DISCARDED, N_JOBS_CANCELLED, N_JOBS_UNSERVED by KIND_TRACK, KIND_INIT, KIND_CONFIRM, KIND_SEARCH;
// N_CLAMP ALL; N_STOPS DECISION).
std::string_view count_group(std::size_t i) noexcept;

}  // namespace sim::gui::resources
