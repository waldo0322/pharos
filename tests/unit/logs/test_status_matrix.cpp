// SPDX-License-Identifier: MIT
// tests/unit/logs/test_status_matrix.cpp. Whole run folders across the log levels and the run statuses, checked
// against the CH12 tables: the file sets of 12.1.2 / 12.1a.1, the events.csv level filter of 12.3.2 with the warning
// classes of CH02 2.4b.2, REQ-LOG-011, truth.csv on every grid time, WARN_COUNT, and for every run status the summary.csv
// forms of 12.6.4, the ERROR and RUN_END rows of 12.3.2 and the header-only run-end files. The event and warning
// tables of core/records/log_codes.hpp are compared with the chapters by tools/schema/log_schema_tool.py check-spec.
#include <catch2/catch_test_macros.hpp>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/records/log_codes.hpp"
#include "core/records/row_builder.hpp"
#include "logs_test_util.hpp"
#include "../../support/output_guide_check.hpp"

namespace fs = std::filesystem;
namespace rec = sim::core::records;
namespace fid = sim::core::file_id;
using logs_test::cells_of;
using logs_test::lines_of;
using logs_test::make_run;
using logs_test::read_file;
using sim::log::LogLevel;
using sim::log::RunStatus;

namespace {

std::set<std::string> names_in(const fs::path& dir) {
  std::set<std::string> s;
  for (const auto& e : fs::directory_iterator(dir)) s.insert(e.path().filename().string());
  return s;
}

// CH12 12.1.2 file table (minimum levels), independent of the code's schema table.
std::set<std::string> expected_files(int level, bool gospa) {
  std::vector<std::string> stems = {"summary", "quant", "targets"};
  if (level >= 1) stems.insert(stems.end(), {"tracks", "events", "eval_events"});
  if (level >= 2) stems.insert(stems.end(), {"looks", "truth", "grid_err"});
  if (level >= 3) stems.insert(stems.end(), {"dwells", "detections", "updates"});
  if (gospa && level >= 2) stems.push_back("gospa");
  std::set<std::string> out = {"DONE", "README.txt", "manifest.json"};
  for (const std::string& s : stems) out.insert(s + ".csv");
  return out;
}

std::string csv_content(const fs::path& dir, const std::string& stem) { return read_file(dir / (stem + ".csv")); }

std::string status_name(RunStatus s) {
  return std::string(rec::token(static_cast<rec::RunStatus>(static_cast<std::uint16_t>(s))));
}

}  // namespace

TEST_CASE("level matrix: file sets, events and warnings per level, truth grid, WARN_COUNT (CH12 12.1a, 12.3.2)",
          "[logs][matrix][TST-LOG-004]") {
  // The sequence written into every run: each producer event once, a warning of class i mod 14 after it.
  struct Item {
    bool warning;
    std::string name;
    sim::Time t;
    int level;
  };
  std::vector<Item> seq;
  std::vector<int> warn_n(rec::kWarnClassCount, 0);
  sim::Time t = 0;
  for (std::size_t i = 0; i < rec::kEventCount; ++i) {
    const auto e = static_cast<rec::Event>(i);
    if (e == rec::Event::WARNING || e == rec::Event::RUN_ERROR || e == rec::Event::RUN_END) continue;
    seq.push_back({false, std::string(rec::token(e)), t, rec::event_info(e).min_level});
    t += 10;
    const std::size_t w = i % rec::kWarnClassCount;
    seq.push_back({true, std::string(rec::kWarnClasses[w].name), t, rec::kWarnClasses[w].min_level});
    ++warn_n[w];
    t += 10;
  }
  REQUIRE(seq.size() == 2 * 44);   // the 47 events of 12.3.2 without WARNING, ERROR and RUN_END
  std::map<std::pair<int, int>, std::string> events_by;   // (level, switches) -> events.csv content
  for (int lv = 0; lv < 4; ++lv) {
    for (int sw = 0; sw < 2; ++sw) {
      INFO("L" << lv << ", switches " << sw);
      const auto level = static_cast<LogLevel>(lv);
      auto r = make_run("mx_level_L" + std::to_string(lv) + (sw ? "_x" : ""), level,
                        [&](sim::log::LogSinkSetup& s) { s.files.gospa_enable = sw != 0; });
      auto& s = *r->sink;
      s.begin_run(logs_test::view_for(level));
      for (const Item& it : seq) {
        if (it.warning) {
          s.warn(it.name, it.t, rec::WarnArgs(sim::core::Source::TRACKER).i1(it.t).view());
        } else {
          s.row(fid::kEvents, rec::EventRow(*rec::find_event(it.name), it.t).view());
        }
      }
      std::vector<sim::core::Cell> tr = logs_test::valid_row(*rec::log_schema(fid::kTruth));
      for (std::int64_t m = 0; m < 13; ++m) {
        tr[1] = sim::core::Cell{m * 50'000};
        s.row(fid::kTruth, logs_test::view_of(fid::kTruth, tr));
      }
      s.emit_run_metrics(logs_test::evaluator_rows());
      REQUIRE(s.finalize(RunStatus::OK, nullptr, {}).renamed);
      CHECK(names_in(r->dir) == expected_files(lv, sw != 0));
      guide_test::check_folder(r->dir);
      if (lv >= 1) {
        const std::string content = csv_content(r->dir, "events");
        events_by[{lv, sw}] = content;
        const auto lines = lines_of(content);
        std::vector<const Item*> want;
        for (const Item& it : seq) {
          if (it.level <= lv) want.push_back(&it);
        }
        REQUIRE(lines.size() == 1 + want.size() + 1);
        for (std::size_t k = 0; k < want.size(); ++k) {
          const auto c = cells_of(lines[k + 1]);
          INFO(lines[k + 1]);
          REQUIRE(c.size() == 17);
          CHECK(c[1] == std::to_string(want[k]->t));
          if (want[k]->warning) {
            CHECK(c[2] == "WARNING");
            CHECK(c[10] == want[k]->name);
            CHECK(c[3].empty());
            CHECK(c[4] == "TRACKER");
          } else {
            const rec::EventInfo& info = rec::event_info(*rec::find_event(want[k]->name));
            CHECK(c[2] == want[k]->name);
            CHECK(c[3] == (info.qclass < 0 ? std::string() : std::to_string(info.qclass)));
            CHECK(c[4] == sim::core::source_token(info.source));
            CHECK(c[10].empty());
          }
        }
        CHECK(lines.back() == "7,4000000,RUN_END,,ENGINE,,,,,OK,,,,,,,");
      }
      if (lv >= 2) {
        const auto truth = lines_of(csv_content(r->dir, "truth"));
        REQUIRE(truth.size() == 1 + 13);   // every grid time m = 0 ... 12 (12.1a.3)
        for (std::size_t k = 1; k < truth.size(); ++k) CHECK(cells_of(truth[k])[1] == std::to_string((k - 1) * 50'000));
      }
      // WARN_COUNT counts every warning at every level (CH12 12.6.4).
      const auto summary = lines_of(csv_content(r->dir, "summary"));
      std::size_t found = 0;
      for (const std::string& line : summary) {
        const auto c = cells_of(line);
        if (c.size() != 12 || c[4] != "WARN_COUNT") continue;
        const auto w = rec::find_warn_class(c[5]);
        REQUIRE(w.has_value());
        CHECK(c[10] == std::to_string(warn_n[*w]));
        CHECK(c[11] == std::to_string(warn_n[*w]));
        ++found;
      }
      CHECK(found == rec::kWarnClassCount);
    }
  }
  // REQ-LOG-011: the L1 and L2 files are the L3 file filtered by (event, code); the gospa.csv switch does not change
  // them.
  const auto l3 = lines_of(events_by[{3, 0}]);
  for (int lv : {1, 2}) {
    INFO("L" << lv);
    std::string filtered = l3[0] + "\n";
    for (std::size_t k = 1; k < l3.size(); ++k) {
      const auto c = cells_of(l3[k]);
      const auto min = c[2] == "WARNING" ? sim::log::warn_min_level(c[10]) : sim::log::event_min_level(c[2]);
      REQUIRE(min.has_value());
      if (static_cast<int>(*min) <= lv) filtered += l3[k] + "\n";
    }
    CHECK(events_by[{lv, 0}] == filtered);
    CHECK(events_by[{lv, 1}] == events_by[{lv, 0}]);
  }
}

TEST_CASE("status matrix: summary.csv forms, ERROR and RUN_END rows, DONE and file set for every run status",
          "[logs][matrix]") {
  struct StopDef {
    RunStatus status;
    std::string code, rule, source;
  };
  const StopDef stops[] = {{RunStatus::OK, "", "", ""},
                           {RunStatus::REJECTED, "", "", ""},
                           {RunStatus::ABORT_PLUGIN, "E-PLG", "PLUGIN_META", "PLUGIN"},
                           {RunStatus::ABORT_NUMERIC, "E-NUM", "NONFINITE", "SENSOR"},
                           {RunStatus::ABORT_RESOURCE, "E-RES", "QUEUE_LIMIT", "ENGINE"},
                           {RunStatus::ABORT_IO, "E-IO", "CSV_TOKEN", "ENGINE"},
                           {RunStatus::ABORT_USER, "", "STOP_USER", "ENGINE"}};
  // OK values of logs_test::evaluator_rows per form: a, b, y, value, n.
  const std::map<std::string, std::vector<std::string>> ok_values = {
      {"RATIO", {"1", "2", "", "0.5", "2"}}, {"RMS", {"8", "2", "", "2", "2"}}, {"MEAN", {"", "", "0.5", "0.5", "1"}},
      {"QUANT", {"", "", "", "-998000", "2"}}, {"COUNT", {"", "", "", "1", "1"}}};
  int folders = 0;
  for (const StopDef& sd : stops) {
    {
      for (int begun = 0; begun < 2; ++begun) {
        if (sd.status == RunStatus::OK && !begun) continue;
        if (sd.status == RunStatus::REJECTED && begun) continue;
        const std::string name = "mx_status_" + status_name(sd.status) + (begun ? "" : "_nobegin");
        INFO(name);
        ++folders;
        auto r = make_run(name, LogLevel::L2);
        auto& s = *r->sink;
        const std::byte rec1[] = {std::byte{1}, std::byte{0}, std::byte{7}};
        s.hash_record(sim::core::StreamId::TRUTH, rec1);
        if (begun) {
          s.begin_run(logs_test::view_for(LogLevel::L2));
          s.row(fid::kEvents, rec::EventRow(rec::Event::RUN_START, 0).tag("SCN-BLAIR-T1").view());
          s.warn("W-PDEST", 100, rec::WarnArgs(sim::core::Source::TRACK_MGMT).track(1).view());
        }
        const sim::Time t_stop = begun ? 1'234'000 : -1;
        sim::core::StopRecord stop{};
        const sim::core::StopRecord* sp = &stop;
        std::string rule = sd.rule;
        switch (sd.status) {
          case RunStatus::OK:
            s.emit_run_metrics(logs_test::evaluator_rows());
            sp = nullptr;
            break;
          case RunStatus::REJECTED: sp = nullptr; break;
          case RunStatus::ABORT_PLUGIN:
            stop = sim::core::stop_of(sim::core::RunError{sim::core::ErrorClass::PLG, t_stop, "PLUGIN_META",
                                                          sim::core::format_message("x"), sim::core::Source::PLUGIN});
            break;
          case RunStatus::ABORT_NUMERIC:
            stop = sim::core::stop_of(sim::core::RunError{sim::core::ErrorClass::NUM, t_stop, "NONFINITE",
                                                          sim::core::format_message("x"), sim::core::Source::SENSOR});
            break;
          case RunStatus::ABORT_RESOURCE:
            rule = begun ? "QUEUE_LIMIT" : "MXCSR_START";
            stop = sim::core::stop_of(sim::core::RunError{sim::core::ErrorClass::RES, t_stop,
                                                          begun ? "QUEUE_LIMIT" : "MXCSR_START",
                                                          sim::core::format_message("x")});
            break;
          case RunStatus::ABORT_IO:
            stop = sim::core::stop_of(sim::core::RunError{sim::core::ErrorClass::IO, t_stop, "CSV_TOKEN",
                                                          sim::core::format_message("x")});
            break;
          default: stop = sim::core::stop_of_user(t_stop, 3); break;
        }
        const sim::log::FinalResult fin = s.finalize(sd.status, sp, {});
        CHECK(fin.status == sd.status);
        REQUIRE(fin.renamed);
        const auto done = lines_of(read_file(r->dir / "DONE"));
        REQUIRE(done.size() == 3);
        CHECK(done[0] == "status=" + status_name(sd.status));
        CHECK(done[2] == "manifest_sha256=" + logs_test::sha_hex(read_file(r->dir / "manifest.json")));
        const auto summary = lines_of(read_file(r->dir / "summary.csv"));
        REQUIRE_FALSE(summary.empty());
        CHECK(summary[0] == "run,status,result_hash16,e,metric,group,form,a,b,y,value,n");
        if (sd.status == RunStatus::REJECTED) {
          CHECK(names_in(r->dir) == std::set<std::string>{"DONE", "README.txt", "manifest.json", "summary.csv"});
          guide_test::check_folder(r->dir);
          CHECK(summary.size() == 1);
          CHECK(done[1] == "result_hash=");
          continue;
        }
        CHECK(names_in(r->dir) == expected_files(2, false));
        const std::string hex = r->manifest.result_hex;
        CHECK(done[1] == "result_hash=" + hex);
        const std::vector<rec::SummaryRowDef> set = sim::log::summary_row_set();
        REQUIRE(summary.size() == 1 + set.size());
        for (std::size_t i = 0; i < set.size(); ++i) {
          const auto c = cells_of(summary[i + 1]);
          INFO(summary[i + 1]);
          REQUIRE(c.size() == 12);
          CHECK(c[0] == "7");
          CHECK(c[1] == status_name(sd.status));
          CHECK(c[2] == hex.substr(0, 16));
          CHECK(c[3] == (set[i].e == 0 ? std::string() : std::to_string(set[i].e)));
          CHECK(c[4] == set[i].metric);
          CHECK(c[5] == set[i].group);
          CHECK(c[6] == rec::token(set[i].form));
          const std::vector<std::string> got(c.begin() + 7, c.end());
          if (sd.status != RunStatus::OK) {
            CHECK(got == std::vector<std::string>{"", "", "", "", "0"});
          } else if (set[i].metric == rec::kWarnCountMetric) {
            const std::string n = set[i].group == "W-PDEST" ? "1" : "0";
            CHECK(got == std::vector<std::string>{"", "", "", n, n});
          } else {
            CHECK(got == ok_values.at(std::string(rec::token(set[i].form))));
          }
        }
        const auto events = lines_of(read_file(r->dir / "events.csv"));
        const std::vector<std::string> body(events.begin() + 1, events.end());
        REQUIRE_FALSE(body.empty());
        const auto end = cells_of(body.back());
        if (sd.status == RunStatus::OK) {
          CHECK(body.back() == "7,4000000,RUN_END,,ENGINE,,,,,OK,,,,,,,");
          for (const std::string& line : body) CHECK(cells_of(line)[2] != "ERROR");
          continue;
        }
        const std::string t_text = std::to_string(t_stop < 0 ? 0 : t_stop);   // -1 is written as 0
        CHECK(body.back() == "7," + t_text + ",RUN_END,,ENGINE,,,,," + status_name(sd.status) + ",,,,,,,");
        if (sd.code.empty()) {
          for (const std::string& line : body) CHECK(cells_of(line)[2] != "ERROR");
        } else {
          REQUIRE(body.size() >= 2);
          CHECK(body[body.size() - 2] == "7," + t_text + ",ERROR,," + sd.source + ",,,,," + rule + "," + sd.code +
                                             ",,,,,,");
        }
        CHECK(body.size() == (sd.code.empty() ? 1u : 2u) + (begun ? 2u : 0u));
        for (const char* stem : {"targets", "quant", "tracks", "grid_err"}) {
          if (!fs::exists(r->dir / (std::string(stem) + ".csv"))) continue;
          INFO(stem);
          CHECK(lines_of(read_file(r->dir / (std::string(stem) + ".csv"))).size() == 1);
        }
      }
    }
  }
  CHECK(folders == 12);
}
