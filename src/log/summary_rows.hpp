// SPDX-License-Identifier: MIT
// src/log/summary_rows.hpp (sim_log). The fixed row set of summary.csv (CH12 12.6.4) and its eval/1 METRIC records
// (CH12 12.8.3; CH02 2.4.4 emit_run_metrics):
//   - the evaluator returns the metric and count rows without WARN_COUNT (IEvaluator::finish, RunEvalSummary::rows);
//     the record bus checks them against the fixed set, appends the 14 WARN_COUNT rows from its counters, emits one
//     METRIC record per row in summary.csv order and keeps the rows for FINALIZE (Algorithm 12.1);
//   - an ABORT_* run writes the same row set with a, b, y, value empty and n = 0; a REJECTED run the header only.
// The cells a, b, y follow the 12.6.4 form table whatever the row holds: a and b for RATIO and RMS, y for MEAN, none
// for QUANT and COUNT. The METRIC encoder (core/records/eval_records.cpp) applies the same table, so a summary.csv row
// and its METRIC record agree by construction (REQ-LOG-015).
// SPEC-GAP: EvalMetricRec (the METRIC record) has no `value` field, and the QUANT value Q_p of EQ-12-015 cannot be
// computed from a, b, y. Convention of this tree: in a QUANT row handed to emit_run_metrics, `y` carries v_r = Q_p;
// the bus writes it in the value column, leaves the y column empty, and the encoder writes the METRIC record with y
// absent (0.0), as TV-LOG-003 has it. The other forms take v_r from EQ-12-015 (RATIO a/b, RMS sqrt(a/b), MEAN y,
// COUNT n).
#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "core/records/eval_records.hpp"
#include "core/records/log_codes.hpp"
#include "core/records/row_builder.hpp"

namespace sim::log {

// The fixed rows in summary.csv order (CH12 12.6.4): the 84 CH11 metric rows, the 27 count rows and the 14
// WARN_COUNT rows (group = warning class).
std::vector<core::records::SummaryRowDef> summary_row_set();

// Index of the first evaluator row that differs from the fixed set (e, metric, group, form; WARN_COUNT excluded), or
// the row count when rows is too short or too long; nullopt when they match.
std::optional<std::size_t> first_row_set_mismatch(std::span<const core::records::EvalMetricRec> rows);

// v_r of EQ-12-015 (one binary64 division or square root); nullopt when the row is not defined.
std::optional<double> summary_value(const core::records::EvalMetricRec& row) noexcept;

// The cells of one summary.csv row (column 1, run, is the bus's): status, result_hash16, e (empty for a count row),
// metric, group and form of `row`; with_values: the cells of the form table (a and b for RATIO and RMS, y for MEAN),
// value (EQ-12-015) and n of `row`; without: the ABORT form (a, b, y, value empty, n = 0).
void fill_summary_row(core::records::RowCells<core::records::cols::Summary>& c, std::string_view status_token,
                      std::string_view hash16, const core::records::EvalMetricRec& row, bool with_values);

}  // namespace sim::log
