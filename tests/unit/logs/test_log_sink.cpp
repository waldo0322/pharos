// SPDX-License-Identifier: MIT
// tests/unit/logs/test_log_sink.cpp. The record bus (CH12 Algorithm 12.0): protocol, level and file filters, the
// warning path and WARN_COUNT, the GUI tap, emit_run_metrics, independence of the hashes from the log settings.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/records/row_builder.hpp"
#include "logs_test_util.hpp"

namespace rec = sim::core::records;
namespace cols = rec::cols;
namespace fid = sim::core::file_id;
using logs_test::make_run;
using logs_test::read_file;
using logs_test::rule_of;
using sim::core::Source;
using sim::log::LogLevel;
using sim::log::RunStatus;

namespace {

void some_events(sim::log::LogSink& s) {
  s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag("SCN-BLAIR-T1").view());
  s.row(fid::kEvents, rec::EventRow(rec::Event::TRACK_INIT, 1'000'000).track(1).reason("CUE").i1(0).view());
  s.row(fid::kEvents, rec::EventRow(rec::Event::LOOK_END, 2'002'000).track(1).job(2).i1(2'000'000).i2(-998000).view());
  s.row(fid::kEvents, rec::EventRow(rec::Event::JOB_DISCARD, 2'500'000).track(1).job(3).reason("EXPIRY").view());
  s.warn("W-SAMEBIN", 2'600'000,
         rec::WarnArgs(Source::SENSOR).job(4).i1(2'600'000).i2(9).tag("MDL-RAD-MULTITGT-v1").view());
  s.warn("W-PDEST", 2'700'000, rec::WarnArgs(Source::TRACK_MGMT).track(1).tag("MDL-TRK-PDEST-v1").view());
  s.warn("W-PDEST", 2'800'000, rec::WarnArgs(Source::TRACK_MGMT).track(1).tag("MDL-TRK-PDEST-v1").view());
}

const sim::core::StopRecord kUserStop = sim::core::stop_of_user(3'000'000, 0);

std::string event_of(const std::string& line) {   // third cell of an events.csv line
  const std::size_t a = line.find(',', line.find(',') + 1) + 1;
  return line.substr(a, line.find(',', a) - a);
}
std::string code_of(const std::string& line) {     // eleventh cell
  std::size_t p = 0;
  for (int i = 0; i < 10; ++i) p = line.find(',', p) + 1;
  return line.substr(p, line.find(',', p) - p);
}

}  // namespace

TEST_CASE("sink: rows only between begin_run and finalize; hash records at any level", "[logs][sink]") {
  auto r = make_run("sink_protocol", LogLevel::L1);
  auto& s = *r->sink;
  const std::byte rec1[] = {std::byte{1}, std::byte{0}};
  s.hash_record(sim::core::StreamId::TRUTH, rec1);   // allowed before begin_run
  CHECK(rule_of([&] { s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag("X").view()); })
            .starts_with("INTERNAL:events.csv record before begin_run"));
  s.begin_run(logs_test::view_for(LogLevel::L1));
  CHECK(rule_of([&] { s.begin_run(logs_test::view_for(LogLevel::L1)); }).starts_with("INTERNAL:begin_run"));
  CHECK(s.hasher().stream(sim::core::StreamId::TRUTH).records() == 1);
  s.finalize(RunStatus::ABORT_USER, &kUserStop, {});
  CHECK(rule_of([&] { s.hash_record(sim::core::StreamId::TRUTH, rec1); }).starts_with("INTERNAL:truth hash record"));
  CHECK(rule_of([&] { s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag("X").view()); })
            .starts_with("INTERNAL:events.csv record after finalize"));
}

TEST_CASE("sink: row() refuses misplaced or bus-owned rows", "[logs][sink]") {
  auto r = make_run("sink_row_checks", LogLevel::L3);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L3));
  rec::RowCells<cols::Quant> q;
  q.set(cols::quant::e, 28);
  q.set(cols::quant::value, 1.0);
  q.set(cols::quant::count, 1);
  CHECK(rule_of([&] { s.row(fid::kTargets, q.view()); }).starts_with("INTERNAL:targets.csv row view names another"));
  const sim::core::RowView v = q.view();
  CHECK(rule_of([&] { s.row(fid::kQuant, sim::core::RowView{v.file, v.cells.first(3)}); })
            .starts_with("INTERNAL:quant.csv cell count"));
  std::vector<sim::core::Cell> with_run(v.cells.begin(), v.cells.end());
  with_run[0] = sim::core::Cell{std::int64_t{7}};
  CHECK(rule_of([&] { s.row(fid::kQuant, sim::core::RowView{v.file, with_run}); })
            .starts_with("INTERNAL:quant.csv column run set by a producer"));
  rec::RowCells<cols::Events> w;
  w.set(cols::events::t_us, 0);
  w.set(cols::events::event, "WARNING");
  w.set(cols::events::source, Source::SENSOR);
  w.fill_missing();
  CHECK(rule_of([&] { s.row(fid::kEvents, w.view()); }).starts_with("INTERNAL:events.csv WARNING, ERROR and RUN_END"));
  // A bad token stops the run at every level, also in a file the level does not write (CH12 12.2.1).
  CHECK(rule_of([&] {
          s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag("not a token").view());
        }) == "CSV_TOKEN:events.csv tag");
  s.finalize(RunStatus::ABORT_USER, &kUserStop, {});
}

TEST_CASE("sink: events.csv at L1 equals the L3 rows filtered by (event, code) (REQ-LOG-011)",
          "[logs][sink]") {
  std::string files[2];
  const LogLevel levels[2] = {LogLevel::L1, LogLevel::L3};
  for (int i = 0; i < 2; ++i) {
    auto r = make_run(i == 0 ? "sink_events_l1" : "sink_events_l3", levels[i]);
    r->sink->begin_run(logs_test::view_for(levels[i]));
    some_events(*r->sink);
    r->sink->emit_run_metrics(logs_test::evaluator_rows());
    REQUIRE(r->sink->finalize(RunStatus::OK, nullptr, {}).renamed);
    files[i] = read_file(r->dir / "events.csv");
  }
  const auto l1 = logs_test::lines_of(files[0]);
  const auto l3 = logs_test::lines_of(files[1]);
  REQUIRE(l3.size() == 1 + 7 + 1);   // header, the seven rows, RUN_END
  std::vector<std::string> filtered;
  for (const std::string& line : l3) {
    if (line.starts_with("run,")) {
      filtered.push_back(line);
      continue;
    }
    const std::string e = event_of(line);
    const auto min = e == "WARNING" ? sim::log::warn_min_level(code_of(line)) : sim::log::event_min_level(e);
    REQUIRE(min.has_value());
    if (*min <= LogLevel::L1) filtered.push_back(line);
  }
  CHECK(l1 == filtered);
  REQUIRE(l1.size() == 1 + 4 + 1);
  CHECK(l1[3] == "7,2700000,WARNING,,TRACK_MGMT,,1,,,,W-PDEST,,,,,,MDL-TRK-PDEST-v1");
  CHECK(l3[5] == "7,2600000,WARNING,,SENSOR,,,4,,,W-SAMEBIN,2600000,9,,,,MDL-RAD-MULTITGT-v1");
  CHECK(l1.back() == "7,4000000,RUN_END,,ENGINE,,,,,OK,,,,,,,");
}

TEST_CASE("sink: warn() needs a run-time class and a source; WARN_COUNT counts every level", "[logs][sink]") {
  auto r = make_run("sink_warn", LogLevel::L0);
  auto& s = *r->sink;
  logs_test::RecordingTap tap;
  s.begin_run(logs_test::view_for(LogLevel::L0));
  s.attach(&tap);
  some_events(s);
  CHECK(rule_of([&] { s.warn("W-CFGINACTIVE", 0, rec::WarnArgs(Source::ENGINE).view()); })
            .starts_with("INTERNAL:events.csv warn() of a class not recorded"));
  std::vector<sim::core::Cell> no_source(17);
  CHECK(rule_of([&] { s.warn("W-PDEST", 0, sim::core::RowView{"events.csv", no_source}); })
            .starts_with("INTERNAL:events.csv warn() without a source"));
  CHECK(s.warn_count(1) == 1);   // W-SAMEBIN
  CHECK(s.warn_count(5) == 2);   // W-PDEST
  CHECK(s.warn_count(0) == 0);
  // The tap saw every row and warning before the filters (no events.csv at L0), the warnings completed by the bus.
  CHECK(tap.rows.size() == 4);
  REQUIRE(tap.warns.size() == 3);
  CHECK(tap.warns[0].w_class == "W-SAMEBIN");
  CHECK(std::get<std::string>(tap.warns[0].cells[2]) == "WARNING");
  CHECK(std::get<std::string>(tap.warns[0].cells[10]) == "W-SAMEBIN");
  CHECK(std::get<std::int64_t>(tap.warns[0].cells[1]) == 2'600'000);
  CHECK(tap.hash_records == 0);
  CHECK(tap.parts == 0);
  s.emit_run_metrics(logs_test::evaluator_rows());
  REQUIRE(s.finalize(RunStatus::OK, nullptr, {}).renamed);
  CHECK_FALSE(std::filesystem::exists(r->dir / "events.csv"));
  const auto summary = logs_test::lines_of(read_file(r->dir / "summary.csv"));
  REQUIRE(summary.size() == 126);
  CHECK(summary[1 + 111] == "7,OK," + r->manifest.result_hex.substr(0, 16) + ",,WARN_COUNT,W-NUMBOUND,COUNT,,,,0,0");
  CHECK(summary[1 + 112] == "7,OK," + r->manifest.result_hex.substr(0, 16) + ",,WARN_COUNT,W-SAMEBIN,COUNT,,,,1,1");
  CHECK(summary[1 + 116] =="7,OK," + r->manifest.result_hex.substr(0, 16) + ",,WARN_COUNT,W-PDEST,COUNT,,,,2,2");
}

TEST_CASE("sink: the tap is attached once, before the first row", "[logs][sink]") {
  auto r = make_run("sink_tap", LogLevel::L1);
  auto& s = *r->sink;
  logs_test::RecordingTap a, b;
  s.begin_run(logs_test::view_for(LogLevel::L1));
  s.attach(&a);
  CHECK(rule_of([&] { s.attach(&b); }).starts_with("INTERNAL:tap a second attach"));
  auto r2 = make_run("sink_tap_late", LogLevel::L1);
  r2->sink->begin_run(logs_test::view_for(LogLevel::L1));
  some_events(*r2->sink);
  CHECK(rule_of([&] { r2->sink->attach(&b); }).starts_with("INTERNAL:tap attach after the first row"));
  s.finalize(RunStatus::ABORT_USER, &kUserStop, {});
  r2->sink->finalize(RunStatus::ABORT_USER, &kUserStop, {});
  CHECK(a.rows.size() == 125 + 1);   // the bus's own rows of finalize reach the tap too: summary rows, RUN_END
  CHECK(b.rows.empty());
}

TEST_CASE("sink: truth.csv takes every grid time (CH12 12.1a.3)", "[logs][sink]") {
  auto r = make_run("sink_truth_every", LogLevel::L2);
  auto& s = *r->sink;
  logs_test::RecordingTap tap;
  s.begin_run(logs_test::view_for(LogLevel::L2));
  s.attach(&tap);
  for (std::int64_t m = 0; m < 9; ++m) {
    rec::RowCells<cols::Truth> t;
    t.set(cols::truth::t_us, m * 50'000);
    t.set(cols::truth::target_id, 0);
    for (auto c : {cols::truth::p_e_m, cols::truth::p_n_m, cols::truth::p_u_m, cols::truth::v_e_mps,
                   cols::truth::v_n_mps, cols::truth::v_u_mps, cols::truth::a_e_mps2, cols::truth::a_n_mps2,
                   cols::truth::a_u_mps2, cols::truth::rcs_mean_m2}) {
      t.set(c, 1.0);
    }
    for (auto c : {cols::truth::range_m, cols::truth::b_rad, cols::truth::e_rad}) t.set(c, 1.0);   // nullable (12.6.3)
    t.set(cols::truth::in_cov, true);
    s.row(fid::kTruth, t.view());
  }
  s.emit_run_metrics(logs_test::evaluator_rows());
  REQUIRE(s.finalize(RunStatus::OK, nullptr, {}).renamed);
  const auto lines = logs_test::lines_of(read_file(r->dir / "truth.csv"));
  REQUIRE(lines.size() == 1 + 9);   // m = 0 ... 8
  for (std::int64_t m = 0; m < 9; ++m) CHECK(lines[1 + m].starts_with("7," + std::to_string(m * 50'000) + ",0,"));
  std::size_t truth_rows = 0;
  for (const auto& t : tap.rows) truth_rows += t.file == fid::kTruth;
  CHECK(truth_rows == 9);   // the tap gets every grid row (CH13 13.1.4)
}

TEST_CASE("sink: emit_run_metrics checks the row set, the open rows and the sums", "[logs][sink]") {
  {
    auto r = make_run("sink_metrics_set", LogLevel::L1);
    r->sink->begin_run(logs_test::view_for(LogLevel::L1));
    auto rows = logs_test::evaluator_rows();
    rows.pop_back();
    CHECK(rule_of([&] { r->sink->emit_run_metrics(rows); }) ==
          "INTERNAL:summary.csv row 110 differs from the fixed row set");
    rows = logs_test::evaluator_rows();
    rows[0].b.reset();
    CHECK(rule_of([&] { r->sink->emit_run_metrics(rows); }) == "INTERNAL:summary.csv row 0 lacks its sums or value");
    rows = logs_test::evaluator_rows();
    rows[27].y.reset();   // LATENESS_Q0_US: defined but without Q_p
    CHECK(rule_of([&] { r->sink->emit_run_metrics(rows); }) == "INTERNAL:summary.csv row 27 lacks its sums or value");
    rows = logs_test::evaluator_rows();
    rows[35].y.reset();   // OCC_TRACK_FRAC (MEAN): defined but without y (REQ-LOG-015: METRIC.defined = value set)
    CHECK(rule_of([&] { r->sink->emit_run_metrics(rows); }) == "INTERNAL:summary.csv row 35 lacks its sums or value");
    CHECK(r->sink->hasher().stream(sim::core::StreamId::EVAL).records() == 0);
    r->sink->emit_run_metrics(logs_test::evaluator_rows());
    CHECK(r->sink->hasher().stream(sim::core::StreamId::EVAL).records() == 125);   // one METRIC record per row
    CHECK(rule_of([&] { r->sink->emit_run_metrics(logs_test::evaluator_rows()); })
              .starts_with("INTERNAL:summary.csv emit_run_metrics called twice"));
    r->sink->finalize(RunStatus::OK, nullptr, {});
  }
  {
    auto r = make_run("sink_metrics_open", LogLevel::L1);
    r->sink->begin_run(logs_test::view_for(LogLevel::L1));
    rec::RowCells<cols::Tracks> t;
    t.set(cols::tracks::bind_target_id, 0);
    r->sink->row_part(fid::kTracks, rec::tracks_key(1), t.part(cols::tracks::bind_target_id));
    CHECK(r->sink->open_rows() == 1);
    CHECK(rule_of([&] { r->sink->emit_run_metrics(logs_test::evaluator_rows()); })
              .starts_with("INTERNAL:summary.csv multi-producer rows still open"));
    r->sink->finalize(RunStatus::ABORT_USER, &kUserStop, {});
    CHECK(r->sink->open_rows() == 0);   // dropped: a stopped run keeps no partial rows
  }
}

TEST_CASE("sink: the stream hashes do not depend on the log level (REQ-LOG-005)", "[logs][sink][TST-LOG-005]") {
  std::string hashes[3];
  const LogLevel levels[3] = {LogLevel::L0, LogLevel::L1, LogLevel::L3};
  for (int i = 0; i < 3; ++i) {
    auto r = make_run("sink_hash_" + std::to_string(i), levels[i]);
    r->sink->begin_run(logs_test::view_for(levels[i]));
    for (const std::string& line : logs_test::lines_of(logs_test::read_data("tv_log_003_records.txt"))) {
      if (line.empty() || line[0] == '#' || line.find(" METRIC ") != std::string::npos) continue;
      const std::string stream = line.substr(0, line.find(' '));
      const auto bytes = logs_test::unhex(line.substr(line.rfind(' ') + 1));
      const sim::core::StreamId id = stream == "truth"    ? sim::core::StreamId::TRUTH
                                     : stream == "timeline" ? sim::core::StreamId::TIMELINE
                                     : stream == "meas"     ? sim::core::StreamId::MEAS
                                     : stream == "track"    ? sim::core::StreamId::TRACK
                                                            : sim::core::StreamId::EVAL;
      r->sink->hash_record(id, bytes);
    }
    some_events(*r->sink);
    r->sink->emit_run_metrics(logs_test::evaluator_rows());
    const sim::log::FinalResult fin = r->sink->finalize(RunStatus::OK, nullptr, {});
    REQUIRE(fin.renamed);
    hashes[i] = r->manifest.result_hex;
    const auto done = logs_test::lines_of(read_file(r->dir / "DONE"));
    CHECK(done[1] == "result_hash=" + hashes[i]);
  }
  CHECK(hashes[0] == hashes[1]);
  CHECK(hashes[0] == hashes[2]);
}

TEST_CASE("sink: an empty string is refused in a column that is not nullable (CH12 12.2.1)", "[logs][sink]") {
  auto r = make_run("sink_empty_string", LogLevel::L1);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L1));
  const rec::FileSchema& ts = *rec::log_schema(fid::kTargets);
  std::vector<sim::core::Cell> t = logs_test::valid_row(ts);
  t[rec::find_column(ts, "class_id") - 1u] = sim::core::Cell{std::string_view("")};
  CHECK(rule_of([&] { s.row(fid::kTargets, logs_test::view_of(fid::kTargets, t)); }) ==
        "INTERNAL:targets.csv class_id: empty cell");
  // A nullable string column takes "" and writes an empty cell.
  s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag("").view());
  REQUIRE(s.finalize(RunStatus::ABORT_USER, &kUserStop, {}).renamed);
  CHECK(read_file(r->dir / "targets.csv") == std::string(ts.header) + "\n");
  const auto events = logs_test::lines_of(read_file(r->dir / "events.csv"));
  REQUIRE(events.size() == 3);
  CHECK(events[1] == "7,0,RUN_START,,ENGINE,,,,,,,,,,,,");
}

TEST_CASE("sink: emit_run_metrics refuses a summary value FINALIZE could not write, before any METRIC record",
          "[logs][sink]") {
  // A defined RATIO row with b = 0 (value +Inf) is E-NUM NONFINITE at the bus, in
  // the run-end stage, and the run then takes the ABORT_NUMERIC path of run_one.
  auto r = make_run("sink_metrics_nonfinite", LogLevel::L1);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L1));
  s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag("SCN-BLAIR-T1").view());
  auto rows = logs_test::evaluator_rows();
  rows[9].a = -8.0;   // RMSE_POS_M: sqrt of a negative quotient
  CHECK(rule_of([&] { s.emit_run_metrics(rows); }) == "NONFINITE:summary.csv value");
  rows = logs_test::evaluator_rows();
  rows[0] = rec::EvalMetricRec{1, "FAIL_FRAC", "ALL", rec::Form::RATIO, true, 1.0, 0.0, std::nullopt, 1};
  CHECK(rule_of([&] { s.emit_run_metrics(rows); }) == "NONFINITE:summary.csv value");
  CHECK(s.hasher().stream(sim::core::StreamId::EVAL).records() == 0);
  // run_one: the RunAbort of the run-end stage at T_end (CH02 2.4b.3), then FINALIZE with that status.
  const sim::core::StopRecord stop = sim::core::stop_of(sim::core::RunError{
      sim::core::ErrorClass::NUM, 4'000'000, "NONFINITE", sim::core::format_message("summary.csv value")});
  const sim::log::FinalResult fin = s.finalize(RunStatus::ABORT_NUMERIC, &stop, {});
  CHECK(fin.status == RunStatus::ABORT_NUMERIC);
  REQUIRE(fin.renamed);
  const auto summary = logs_test::lines_of(read_file(r->dir / "summary.csv"));
  REQUIRE(summary.size() == 126);
  const std::string h16 = r->manifest.result_hex.substr(0, 16);
  CHECK(summary[1] == "7,ABORT_NUMERIC," + h16 + ",1,FAIL_FRAC,ALL,RATIO,,,,,0");
  for (std::size_t i = 1; i < summary.size(); ++i) {
    INFO(summary[i]);
    CHECK(summary[i].ends_with(",,,,,0"));
  }
  const auto events = logs_test::lines_of(read_file(r->dir / "events.csv"));
  REQUIRE(events.size() == 4);
  CHECK(events[2] == "7,4000000,ERROR,,ENGINE,,,,,NONFINITE,E-NUM,,,,,,");
  CHECK(events[3] == "7,4000000,RUN_END,,ENGINE,,,,,ABORT_NUMERIC,,,,,,,");
  CHECK(logs_test::lines_of(read_file(r->dir / "DONE"))[0] == "status=ABORT_NUMERIC");
  CHECK(r->manifest.stop_code == "E-NUM");
}

TEST_CASE("sink: summary.csv rows through the bus follow the form table (REQ-LOG-015)", "[logs][sink]") {
  // Cells a row carries outside its form are not written.
  auto r = make_run("sink_summary_forms", LogLevel::L0);
  auto& s = *r->sink;
  s.begin_run(logs_test::view_for(LogLevel::L0));
  auto rows = logs_test::evaluator_rows();
  REQUIRE(rows[7].form == rec::Form::MEAN);    // W_SUCCESS_SUM with working sums in a and b
  rows[7].a = 3.0;
  rows[7].b = 4.0;
  rows[0].y = 9.0;                             // FAIL_FRAC (RATIO) with a y
  REQUIRE(rows[84].form == rec::Form::COUNT);  // N_TARGETS with an a
  rows[84].a = 5.0;
  s.emit_run_metrics(rows);
  REQUIRE(s.finalize(RunStatus::OK, nullptr, {}).renamed);
  const auto summary = logs_test::lines_of(read_file(r->dir / "summary.csv"));
  REQUIRE(summary.size() == 126);
  const std::string h16 = r->manifest.result_hex.substr(0, 16);
  CHECK(summary[8] == "7,OK," + h16 + ",8,W_SUCCESS_SUM,ALL,MEAN,,,0.5,0.5,1");
  CHECK(summary[1] == "7,OK," + h16 + ",1,FAIL_FRAC,ALL,RATIO,1,2,,0.5,2");
  CHECK(summary[85] == "7,OK," + h16 + ",,N_TARGETS,ALL,COUNT,,,,1,1");   // rows[84]
  // The METRIC records are those of the rows without the extra cells: the same result hash.
  auto r2 = make_run("sink_summary_forms_plain", LogLevel::L0);
  r2->sink->begin_run(logs_test::view_for(LogLevel::L0));
  r2->sink->emit_run_metrics(logs_test::evaluator_rows());
  REQUIRE(r2->sink->finalize(RunStatus::OK, nullptr, {}).renamed);
  CHECK(r2->manifest.result_hex == r->manifest.result_hex);
}
