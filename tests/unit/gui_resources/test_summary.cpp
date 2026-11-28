// SPDX-License-Identifier: MIT
// summary.csv rows (CH12 12.6.4) and the REQ-GUI-015 comparison of the last calculation with them.
#include <catch2/catch_test_macros.hpp>

#include "core/records/log_codes.hpp"
#include "gui/panels/resources/rt_feed.hpp"
#include "gui/panels/resources/summary_table.hpp"
#include "unit/gui_resources/scene.hpp"

namespace {

using namespace sim::gui::resources;
namespace eval = sim::eval;
namespace rec = sim::core::records;

eval::RtValues finished_values(res_test::DemoRun& run) {
  run.advance(run.opt.t_end_us);
  RtRecordLog log;
  log.ingest(run.scene.stores);
  return compute(make_request(log, run.scene.rs, {}, run.opt.t_end_us, true, 1)).all;
}

}  // namespace

TEST_CASE("summary.csv: columns by header name, CR LF accepted, malformed files refused", "[summary]") {
  const std::string text =
      "metric,run,status,result_hash16,e,group,form,a,b,y,value,n\r\n"
      "DEADLINE_MISS_FRAC,1,OK,0123456789abcdef,27,ALL,RATIO,3,40,,0.075,40\r\n"
      "N_LOOKS,1,OK,0123456789abcdef,,KIND_TRACK,COUNT,,,,12,12\r\n";
  const SummaryParse p = parse_summary_csv(text);
  REQUIRE(p.table);
  REQUIRE(p.table->rows.size() == 2);
  const SummaryRow* r = p.table->metric_row(27);
  REQUIRE(r != nullptr);
  CHECK(r->metric == "DEADLINE_MISS_FRAC");
  CHECK(r->a == "3");
  CHECK(r->y.empty());
  CHECK(r->value == "0.075");
  CHECK(r->n == 40);
  const SummaryRow* c = p.table->count_row("N_LOOKS", "KIND_TRACK");
  REQUIRE(c != nullptr);
  CHECK_FALSE(c->e);
  CHECK(c->value == "12");
  CHECK(p.table->count_row("N_LOOKS", "KIND_INIT") == nullptr);
  CHECK(p.table->metric_row(28) == nullptr);

  CHECK_FALSE(parse_summary_csv("").table);
  CHECK_FALSE(parse_summary_csv("run,status\n1,OK\n").table);
  const SummaryParse bad = parse_summary_csv(
      "run,status,result_hash16,e,metric,group,form,a,b,y,value,n\n1,OK,x,27,M,ALL,RATIO,1,2,,0.5\n");
  CHECK_FALSE(bad.table);
  CHECK_FALSE(bad.error.empty());
  CHECK_FALSE(parse_summary_csv("run,status,result_hash16,e,metric,group,form,a,b,y,value,n\n"
                                "1,OK,x,x7,M,ALL,RATIO,1,2,,0.5,2\n")
                  .table);
}

TEST_CASE("EQ-12-015 value and the QUANT p table", "[summary]") {
  const std::vector<double> q{0.5, 0.95};
  CHECK(quant_p(28, q) == 0.5);
  CHECK(quant_p(29, q) == 0.95);
  CHECK_FALSE(quant_p(30, q));   // no third quantile: the row is not defined
  CHECK(quant_p(31, q) == 1.0);
  CHECK(quant_p(77, q) == 1.0);
  CHECK(quant_p(69, q) == 0.5);
  CHECK(quant_p(70, q) == 0.95);
  eval::RtMetric ratio{27, rec::Form::RATIO, 3.0, 40.0, 0.0, true, {}};
  CHECK(metric_value(ratio, q) == 3.0 / 40.0);
  ratio.b = 0.0;
  ratio.defined = false;
  CHECK_FALSE(metric_value(ratio, q));
  const eval::RtMetric rms{78, rec::Form::RMS, 8.0, 2.0, 0.0, true, {}};
  CHECK(metric_value(rms, q) == 2.0);
  const eval::RtMetric mean{42, rec::Form::MEAN, 0.0, 0.0, 0.625, true, {}};
  CHECK(metric_value(mean, q) == 0.625);
  const eval::RtMetric quant{28, rec::Form::QUANT, 0, 0, 0, true, {1.0, 2.0, 3.0, 4.0}};
  CHECK(metric_value(quant, q) == 2.0);   // nearest rank ceil(0.5 * 4) = 2
  const eval::RtMetric qmax{31, rec::Form::QUANT, 0, 0, 0, true, {1.0, 2.0, 3.0, 4.0}};
  CHECK(metric_value(qmax, q) == 4.0);
}

TEST_CASE("count_group follows the CH12 12.6.4 count-row order of rt_metrics' counts", "[summary]") {
  std::vector<const rec::SummaryRowDef*> rows;
  for (const rec::SummaryRowDef& d : rec::kCountRows) {
    if (d.metric == "N_LOOKS" || d.metric == "N_JOBS_DISCARDED" || d.metric == "N_JOBS_CANCELLED" ||
        d.metric == "N_JOBS_UNSERVED" || d.metric == "N_CLAMP" || d.metric == "N_STOPS") {
      rows.push_back(&d);
    }
  }
  REQUIRE(rows.size() == 18);
  res_test::DemoRun run(res_test::DemoRun::Options{});
  const eval::RtValues v = finished_values(run);
  REQUIRE(v.counts.size() == 18);
  for (std::size_t i = 0; i < 18; ++i) {
    CHECK(v.counts[i].name == rows[i]->metric);
    CHECK(count_group(i) == rows[i]->group);
  }
}

TEST_CASE("REQ-GUI-015: the run-end calculation equals summary.csv bit for bit; a changed cell is found",
          "[summary][REQ-GUI-015]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  const eval::RtValues v = finished_values(run);
  const std::string csv = res_test::summary_csv(v, run.quantiles);
  const SummaryParse p = parse_summary_csv(csv);
  REQUIRE(p.table);
  const FinalCheck all = compare_with_summary(v, run.quantiles, *p.table, true);
  CHECK(all.rows.size() == v.metrics.size() + v.counts.size());
  CHECK(all.equal == all.rows.size());
  CHECK(all.different == 0);
  CHECK(all.excluded == 0);
  // Without the L3 rows the four metrics are left out of the comparison (13.2.9).
  const FinalCheck no_l3 = compare_with_summary(v, run.quantiles, *p.table, false);
  CHECK(no_l3.excluded == 4);
  for (const FinalCheckRow& r : no_l3.rows) {
    if (r.match == FinalMatch::EXCLUDED) CHECK(needs_l3_rows(r.e));
  }
  // One value off by one ulp is found.
  SummaryTable changed = *p.table;
  for (SummaryRow& r : changed.rows) {
    if (r.e && *r.e == 42) r.value = r.y = "0.1";
  }
  const FinalCheck diff = compare_with_summary(v, run.quantiles, changed, true);
  CHECK(diff.different == 1);
  for (const FinalCheckRow& r : diff.rows) {
    if (r.match == FinalMatch::DIFFERENT) CHECK(r.e == 42);
  }
  SummaryTable missing = *p.table;
  std::erase_if(missing.rows, [](const SummaryRow& r) { return !r.e && r.metric == "N_CLAMP"; });
  CHECK(compare_with_summary(v, run.quantiles, missing, true).no_row == 1);
}
