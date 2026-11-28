// SPDX-License-Identifier: MIT
// tests/unit/logs/test_summary.cpp. The fixed summary.csv row set (CH12 12.6.4), EQ-12-015 and the eval METRIC
// records the bus makes from the rows (CH02 2.4.4 emit_run_metrics).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <variant>
#include <vector>

#include "core/records/eval_records.hpp"
#include "core/records/row_builder.hpp"
#include "core/serial/csv.hpp"
#include "log/summary_rows.hpp"
#include "logs_test_util.hpp"

namespace rec = sim::core::records;
using rec::EvalMetricRec;
using rec::Form;

TEST_CASE("summary row set: 84 metric rows, 27 count rows, 14 WARN_COUNT rows (CH12 12.6.4)", "[logs][summary]") {
  const auto set = sim::log::summary_row_set();
  REQUIRE(set.size() == 125);
  CHECK(set.size() == rec::kSummaryRowCount);
  CHECK(set.front().e == 1);
  CHECK(set.front().metric == "FAIL_FRAC");
  for (std::size_t i = 1; i < 84; ++i) CHECK(set[i - 1].e < set[i].e);   // e ascending
  for (std::size_t i = 0; i < 84; ++i) {
    CHECK(set[i].group == "ALL");
    CHECK(set[i].form != Form::KM);
    CHECK(set[i].e != 61);
    CHECK(set[i].e != 62);
    CHECK(set[i].e != 68);   // a number not used (12.6.4)
    CHECK(set[i].e != 74);
    CHECK(set[i].e != 75);
  }
  CHECK(set[80].e == 86);
  CHECK(set[81].metric == "DEADLINE_MISS_SEARCH_FRAC");
  CHECK(set[82].metric == "CROWDED_LOOK_FRAC");
  CHECK(set[83].e == 89);
  CHECK(set[83].metric == "TRACK_LOOK_DWELLS_MEAN");
  CHECK(set[83].form == Form::RATIO);
  CHECK(set[84].metric == "N_TARGETS");
  CHECK(set[84].e == 0);
  CHECK(set[85].group == "CLASS_AIRCRAFT");
  CHECK(set[108].metric == "N_STOPS");
  CHECK(set[108].group == "DECISION");   // the only N_STOPS group (12.6.4)
  CHECK(set[110].metric == "N_MAN_UNDETECTED");
  for (std::size_t i = 84; i < 125; ++i) CHECK(set[i].form == Form::COUNT);
  CHECK(set[111].metric == "WARN_COUNT");
  CHECK(set[111].group == "W-NUMBOUND");
  CHECK(set[124].group == "W-NEESPD");
}

TEST_CASE("summary row set: the evaluator rows are checked in order (REQ-LOG-015)", "[logs][summary]") {
  std::vector<EvalMetricRec> rows;
  for (const auto& d : sim::log::summary_row_set()) {
    if (d.metric == rec::kWarnCountMetric) break;
    rows.push_back(EvalMetricRec{d.e, d.metric, d.group, d.form, false, std::nullopt, std::nullopt, std::nullopt, 0});
  }
  REQUIRE(rows.size() == 111);
  CHECK_FALSE(sim::log::first_row_set_mismatch(rows).has_value());
  auto swapped = rows;
  std::swap(swapped[3], swapped[4]);
  CHECK(sim::log::first_row_set_mismatch(swapped) == 3);
  auto renamed = rows;
  renamed[89].group = "KIND_OTHER";
  CHECK(sim::log::first_row_set_mismatch(renamed) == 89);
  CHECK(sim::log::first_row_set_mismatch(std::span(rows).first(110)) == 110);
  // The 81 metric rows of an evaluator without metrics 87 - 89 do not match the CH12 12.6.4 set.
  std::vector<EvalMetricRec> without_d5 = rows;
  without_d5.erase(without_d5.begin() + 81, without_d5.begin() + 84);
  CHECK(sim::log::first_row_set_mismatch(without_d5) == 81);
}

TEST_CASE("EQ-12-015 run point values", "[logs][summary]") {
  CHECK(sim::log::summary_value({1, "X", "ALL", Form::RATIO, true, 0.0, 1.0, std::nullopt, 1}) == 0.0);
  CHECK(sim::log::summary_value({10, "X", "ALL", Form::RMS, true, 1.125, 2.0, std::nullopt, 2}) == 0.75);
  CHECK(sim::log::summary_value({10, "X", "ALL", Form::RMS, true, 2.0, 3.0, std::nullopt, 3}) ==
        std::sqrt(2.0 / 3.0));
  CHECK_FALSE(sim::log::summary_value({1, "X", "ALL", Form::RATIO, false, 0.0, 0.0, std::nullopt, 0}).has_value());
  CHECK(sim::log::summary_value({8, "X", "ALL", Form::MEAN, true, std::nullopt, std::nullopt, 2.5, 1}) == 2.5);
  CHECK(sim::log::summary_value({28, "X", "ALL", Form::QUANT, true, std::nullopt, std::nullopt, -998000.0, 2}) ==
        -998000.0);
  CHECK(sim::log::summary_value({0, "N", "ALL", Form::COUNT, true, std::nullopt, std::nullopt, std::nullopt, 3}) ==
        3.0);
}

TEST_CASE("METRIC records of summary rows equal the TV-LOG-003 bytes (QUANT value travels in y)", "[logs][summary]") {
  // Rows as the evaluator hands them over: the QUANT row carries Q_p = -998000 in y (log/summary_rows.hpp); the
  // encoder leaves the cells the form table empties at 0.0, as the bus hashes them.
  const EvalMetricRec rows[] = {
      {1, "FAIL_FRAC", "ALL", Form::RATIO, true, 0.0, 1.0, std::nullopt, 1},
      {10, "RMSE_POS_M", "ALL", Form::RMS, true, 1.125, 2.0, std::nullopt, 2},
      {28, "LATENESS_Q0_US", "ALL", Form::QUANT, true, std::nullopt, std::nullopt, -998000.0, 2},
      {0, "N_TARGETS", "ALL", Form::COUNT, true, std::nullopt, std::nullopt, std::nullopt, 1}};
  std::vector<std::string> hex;   // the four eval METRIC records of the CH12 12.8.5 table, in table order
  for (const std::string& line : logs_test::lines_of(logs_test::read_data("tv_log_003_records.txt"))) {
    if (line.starts_with("eval METRIC ")) hex.push_back(line.substr(12));
  }
  REQUIRE(hex.size() == 4);
  rec::RecordBuffer buf;
  for (std::size_t i = 0; i < 4; ++i) {
    INFO("row " << i);
    CHECK(logs_test::hex(rec::encode(rows[i], buf)) == hex[i]);
  }
}

namespace {

std::string summary_line(const EvalMetricRec& row) {
  rec::RowCells<rec::cols::Summary> c;
  sim::log::fill_summary_row(c, "OK", "637e8ca4d2f9afaf", row, true);
  const sim::core::RowView v = c.view();
  std::vector<sim::core::Cell> cells(v.cells.begin(), v.cells.end());
  cells[0] = sim::core::Cell{std::int64_t{7}};
  sim::serial::CsvRow out;
  for (const sim::core::Cell& cell : cells) {
    bool ok = true;
    if (const auto* i = std::get_if<std::int64_t>(&cell)) {
      out.add_int(*i);
    } else if (const auto* d = std::get_if<double>(&cell)) {
      ok = out.add_float(*d);
    } else if (const auto* s = std::get_if<std::string_view>(&cell)) {
      ok = out.add_token(*s);
    } else {
      out.add_absent();
    }
    if (!ok) return "unwritable cell";
  }
  std::string line(out.finish());
  if (!line.empty() && line.back() == '\n') line.pop_back();
  return line;
}

}  // namespace

TEST_CASE("summary.csv cells follow the 12.6.4 form table whatever the row holds (REQ-LOG-015)", "[logs][summary]") {
  // Rows that carry cells their form leaves empty: the CSV row drops them, as the
  // METRIC encoder writes 0.0 for them, so the two agree.
  CHECK(summary_line({8, "W_SUCCESS_SUM", "ALL", Form::MEAN, true, 3.0, 4.0, 0.5, 1}) ==
        "7,OK,637e8ca4d2f9afaf,8,W_SUCCESS_SUM,ALL,MEAN,,,0.5,0.5,1");
  CHECK(summary_line({1, "FAIL_FRAC", "ALL", Form::RATIO, true, 1.0, 2.0, 9.0, 2}) ==
        "7,OK,637e8ca4d2f9afaf,1,FAIL_FRAC,ALL,RATIO,1,2,,0.5,2");
  CHECK(summary_line({0, "N_TARGETS", "ALL", Form::COUNT, true, 5.0, std::nullopt, std::nullopt, 1}) ==
        "7,OK,637e8ca4d2f9afaf,,N_TARGETS,ALL,COUNT,,,,1,1");
  CHECK(summary_line({28, "LATENESS_Q0_US", "ALL", Form::QUANT, true, 1.0, 2.0, -998000.0, 2}) ==
        "7,OK,637e8ca4d2f9afaf,28,LATENESS_Q0_US,ALL,QUANT,,,,-998000,2");
  // RATIO and RMS keep their sums when the value is not defined (12.6.4: b = 0 empties value only).
  CHECK(summary_line({1, "FAIL_FRAC", "ALL", Form::RATIO, false, 0.0, 0.0, std::nullopt, 0}) ==
        "7,OK,637e8ca4d2f9afaf,1,FAIL_FRAC,ALL,RATIO,0,0,,,0");
  // The METRIC record of the MEAN row with sums: a and b encoded as 0.0, equal to the record of the row without them.
  rec::RecordBuffer b1, b2;
  const std::string with_sums =
      logs_test::hex(rec::encode(EvalMetricRec{8, "W_SUCCESS_SUM", "ALL", Form::MEAN, true, 3.0, 4.0, 0.5, 1}, b1));
  const std::string without = logs_test::hex(rec::encode(
      EvalMetricRec{8, "W_SUCCESS_SUM", "ALL", Form::MEAN, true, std::nullopt, std::nullopt, 0.5, 1}, b2));
  CHECK(with_sums == without);
}
