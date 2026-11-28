// SPDX-License-Identifier: MIT
// src/log/summary_rows.cpp (sim_log). CH12 12.6.4 summary row set and EQ-12-015.
#include "log/summary_rows.hpp"

#include <algorithm>
#include <cmath>

namespace sim::log {

namespace rec = core::records;

std::vector<rec::SummaryRowDef> summary_row_set() {
  std::vector<rec::SummaryRowDef> rows;
  rows.reserve(rec::kSummaryRowCount);
  rows.insert(rows.end(), rec::kCh11MetricRows.begin(), rec::kCh11MetricRows.end());
  rows.insert(rows.end(), rec::kCountRows.begin(), rec::kCountRows.end());
  for (const rec::WarnClassInfo& w : rec::kWarnClasses) {
    rows.push_back(rec::SummaryRowDef{0, rec::kWarnCountMetric, w.name, rec::Form::COUNT});
  }
  return rows;
}

std::optional<std::size_t> first_row_set_mismatch(std::span<const rec::EvalMetricRec> rows) {
  const std::vector<rec::SummaryRowDef> want = summary_row_set();
  const std::size_t n = want.size() - rec::kWarnClassCount;
  for (std::size_t i = 0; i < rows.size() && i < n; ++i) {
    const rec::EvalMetricRec& r = rows[i];
    if (r.e != want[i].e || r.metric != want[i].metric || r.group != want[i].group || r.form != want[i].form) return i;
  }
  if (rows.size() != n) return std::min(rows.size(), n);
  return std::nullopt;
}

std::optional<double> summary_value(const rec::EvalMetricRec& row) noexcept {
  if (!row.defined) return std::nullopt;
  switch (row.form) {
    case rec::Form::RATIO:
      if (!row.a || !row.b) return std::nullopt;
      return *row.a / *row.b;
    case rec::Form::RMS:
      if (!row.a || !row.b) return std::nullopt;
      return std::sqrt(*row.a / *row.b);
    case rec::Form::MEAN:
    case rec::Form::QUANT:
      return row.y;
    case rec::Form::COUNT:
      return static_cast<double>(row.n);
    default:
      return std::nullopt;
  }
}

void fill_summary_row(rec::RowCells<rec::cols::Summary>& c, std::string_view status_token, std::string_view hash16,
                      const rec::EvalMetricRec& row, bool with_values) {
  namespace sm = rec::cols::summary;
  c.clear();
  c.set(sm::status, status_token);
  c.set(sm::result_hash16, hash16);
  c.set_if(sm::e, row.e != 0, row.e);
  c.set(sm::metric, row.metric);
  c.set(sm::group, row.group);
  c.set(sm::form, row.form);
  if (with_values) {
    // The 12.6.4 form table, as the METRIC encoder applies it (core/records/eval_records.cpp).
    const bool sums = row.form == rec::Form::RATIO || row.form == rec::Form::RMS;
    const bool mean = row.form == rec::Form::MEAN;
    c.set_if(sm::a, sums && row.a.has_value(), row.a.value_or(0.0));
    c.set_if(sm::b, sums && row.b.has_value(), row.b.value_or(0.0));
    c.set_if(sm::y, mean && row.y.has_value(), row.y.value_or(0.0));
    c.set(sm::value, summary_value(row));
    c.set(sm::n, row.n);
  } else {
    c.set_missing(sm::a);
    c.set_missing(sm::b);
    c.set_missing(sm::y);
    c.set_missing(sm::value);
    c.set(sm::n, 0);
  }
}

}  // namespace sim::log
