// SPDX-License-Identifier: MIT
// The RESOURCES screen model (13.2.9): submission rules of the metrics worker, the run-end calculation after the
// FINALIZING snapshot, summary.csv values in FINISHED with the REQ-GUI-015 comparison, the operator-view closed list of
// 13.3.2, the L3 note, new runs.
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "gui/panels/resources/resources_model.hpp"
#include "gui/panels/resources/summary_table.hpp"
#include "unit/gui_resources/scene.hpp"

namespace {

using namespace sim::gui;
using namespace sim::gui::resources;
using sim::Time;

const TextCell* cell_of(const ResourcesView& v, std::string_view table, std::string_view token, std::size_t col = 2) {
  const TextTable* t = v.table(table);
  if (t == nullptr) return nullptr;
  for (const auto& row : t->rows) {
    if (row.size() > col && row.size() > 1 && row[1].text == token) return &row[col];
  }
  return nullptr;
}

bool any_row(const TextTable* t, std::size_t col, std::string_view text) {
  if (t == nullptr) return false;
  for (const auto& row : t->rows) {
    if (row.size() > col && row[col].copy == text) return true;
  }
  return false;
}

// Runs the demo to its end through the model, frame by frame (wall clock = display time + an offset).
void play(res_test::DemoRun& run, ResourcesModel& m, const Strings& str, Time step) {
  for (Time t = step; t < run.opt.t_end_us; t += step) {
    run.advance(t);
    ViewModel vm = run.scene.view(t);
    m.update(vm, str, nullptr);
  }
}

}  // namespace

TEST_CASE("13.2.9 live run: calculations at most text_refresh_hz, values with t_cut and the display mark",
          "[model]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  ResourcesModel m(MetricsWorker::Mode::INLINE);
  const Strings en{};
  m.update(run.scene.view(0), en, nullptr);
  CHECK(m.submissions() == 0);   // t_cut = 0: nothing to calculate
  play(run, m, en, 50'000);
  // 10 s of wall clock at 4 Hz: at most 41 hand-overs (one per 250 ms period)
  CHECK(m.submissions() >= 30);
  CHECK(m.submissions() <= 41);
  REQUIRE(m.last());
  CHECK_FALSE(m.last()->final);
  CHECK(m.last()->t_cut < run.opt.t_end_us);
  const ResourcesView& v = m.view();
  CHECK(v.source.starts_with("Calculated through "));
  CHECK(v.source.ends_with(" s"));
  const TextCell* occ = cell_of(v, "occupancy", "OCC_TRACK_FRAC");
  REQUIRE(occ != nullptr);
  CHECK(occ->display);
  CHECK(occ->copy.find("\tEQ-11-031") != std::string::npos);   // display copy: value, TAB, EQ ID (13.4.4)
  const TextCell* dl = cell_of(v, "deadlines", "DEADLINE_MISS_FRAC");
  REQUIRE(dl != nullptr);
  CHECK_FALSE(dl->text.empty());
  const auto* deadlines = v.table("deadlines");
  REQUIRE(deadlines);
  for (std::size_t i = 0; i < run.quantiles.size() && i < 3; ++i) {
    const auto key = "LATENESS_Q" + std::to_string(i) + "_US";
    const auto found = std::find_if(deadlines->rows.begin(), deadlines->rows.end(), [&](const auto& row) { return row[1].copy == key; });
    REQUIRE(found != deadlines->rows.end());
    CHECK(found->front().text.find("P" + std::to_string(static_cast<int>(100 * run.quantiles[i]))) != std::string::npos);
  }
  const auto* warnings = v.table("warnings");
  REQUIRE(warnings);
  CHECK(warnings->heads.front() == "Warning");
  const auto* jobs = v.table("jobs");
  REQUIRE(jobs);
  REQUIRE(jobs->rows.size() == 3);
  CHECK_FALSE(any_row(jobs, 0, "N_JOBS_UNSERVED"));
  const auto* counters = v.table("engine");
  REQUIRE(counters);
  REQUIRE(counters->heads == std::vector<std::string>{"Quantity", "Engine value", "GUI estimate"});
  const auto waiting = std::find_if(counters->rows.begin(), counters->rows.end(), [](const auto& row) {
    return row.front().copy == "N_JOBS_UNSERVED";
  });
  REQUIRE(waiting != counters->rows.end());
  CHECK((*waiting)[1].text == "Pending");
  const auto clamp = std::find_if(counters->rows.begin(), counters->rows.end(), [](const auto& row) {
    return row.front().copy == "CLAMP_FRAC";
  });
  REQUIRE(clamp != counters->rows.end());
  CHECK((*clamp)[1].copy.empty());
  CHECK((*clamp)[2].display);
  CHECK(m.plugin_unom().size() > 100);   // one sample per snapshot
  CHECK(m.l3_rows());
  CHECK(v.notes.empty());
  const TextTable* rev = v.table("revisit");
  REQUIRE(rev != nullptr);
  REQUIRE(rev->rows.size() == 3);   // all classes, aircraft, fighter
  CHECK(rev->rows[1][0].text == "Aircraft");
  CHECK(rev->heads.size() == 4 + 3 + 2);   // class, tracks, intervals, mean, three quantiles, max, gap
}

TEST_CASE("The counters of a policy have the names that the policy gave them", "[model]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  // Two names that are also a code of a setting and a counter of PHAROS.
  run.scene.counters.plugin_counters = {PluginCounterRow{0, run.scene.intern("LOOK"), 3.0},
                                        PluginCounterRow{0, run.scene.intern("N_LOOKS"), 4.0}};
  ResourcesModel model(MetricsWorker::Mode::INLINE);
  model.update(run.scene.view(1'000'000, GuiState::PAUSED), Strings{}, nullptr);
  const auto* counters = model.view().table("plugins");
  REQUIRE(counters);
  REQUIRE(counters->rows.size() == 2);
  CHECK(counters->rows[0][1].text == "LOOK");
  CHECK(counters->rows[0][2].text == "3");
  CHECK(counters->rows[1][1].text == "N_LOOKS");
  CHECK(counters->rows[1][2].text == "4");
}

TEST_CASE("Every terminal queue uses the same waiting jobs as the timeline", "[model][queue]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  run.scene.unstarted = {JobRow{.kind = JobKindCode::SEARCH}, JobRow{.kind = JobKindCode::TRACK}};
  ResourcesModel model(MetricsWorker::Mode::INLINE);
  const Strings en{};
  for (const auto state : {GuiState::PAUSED, GuiState::FINISHED, GuiState::ABORTED}) {
    model.update(run.scene.view(1'000'000, state), en, nullptr);
    const auto* counters = model.view().table("engine");
    REQUIRE(counters);
    const auto found = std::find_if(counters->rows.begin(), counters->rows.end(), [](const auto& row) {
      return row.front().copy == "N_JOBS_UNSERVED";
    });
    REQUIRE(found != counters->rows.end());
    const auto* kinds = model.view().table("jobs");
    REQUIRE(kinds);
    if (state == GuiState::PAUSED) {
      CHECK((*found)[1].text == "Pending");
      CHECK(kinds->rows.size() == 3);
    } else {
      CHECK((*found)[1].text == "2");
      REQUIRE(kinds->rows.size() == 4);
      CHECK(kinds->rows.back()[1].text == "1");
      CHECK(kinds->rows.back()[4].text == "1");
    }
  }
}

TEST_CASE("The values of a run that ended after its last snapshot name their time", "[model][queue]") {
  // An error of the policy ended the run. The page holds the snapshot of 1.471 s, not one of the end.
  res_test::DemoRun run(res_test::DemoRun::Options{});
  run.scene.unstarted = {JobRow{.kind = JobKindCode::SEARCH}, JobRow{.kind = JobKindCode::TRACK}};
  run.scene.head.t_us = 1'471'100;
  const Strings en{};
  struct Shown {
    std::string engine, count, jobs;
    std::vector<std::string> notes;
  };
  const auto shown = [&](GuiState state, Boundary boundary) {
    run.scene.head.boundary = boundary;
    ResourcesModel model(MetricsWorker::Mode::INLINE);
    model.update(run.scene.view(1'471'100, state), en, nullptr);
    const auto name = [&](std::string_view table, std::size_t column) {
      const TextTable* t = model.view().table(table);
      REQUIRE(t);
      const auto row = std::find_if(t->rows.begin(), t->rows.end(),
                                    [](const auto& r) { return r.front().copy == "N_JOBS_UNSERVED"; });
      REQUIRE(row != t->rows.end());
      return (*row)[column].text;
    };
    return Shown{name("engine", 0), name("engine", 1), name("jobs", 0), model.view().notes};
  };
  const std::string note = "The values here are those at 1.471 s, the last update before the run ended.";
  const Shown failed = shown(GuiState::ABORTED, Boundary::INSTANT);
  CHECK(failed.engine == "Jobs waiting at 1.471 s");
  CHECK(failed.jobs == "Jobs waiting at 1.471 s");
  CHECK(failed.count == "2");
  CHECK(std::find(failed.notes.begin(), failed.notes.end(), note) != failed.notes.end());
  for (const GuiState state : {GuiState::ABORTED, GuiState::FINISHED}) {
    const Shown ended = shown(state, Boundary::END);
    CHECK(ended.engine == "Jobs waiting at end");
    CHECK(ended.jobs == "Jobs waiting at end");
    CHECK(ended.count == "2");
    CHECK(std::find(ended.notes.begin(), ended.notes.end(), note) == ended.notes.end());
  }
}

TEST_CASE("The end of a run adds the look on the beam to shares calculated for the same time", "[model]") {
  // At the maximum speed the page shows the time of the last snapshot. An error of the policy ends the run after it,
  // and the look on the beam has taken 2.1 ms of its 4.1 ms.
  res_test::Scene scene(10'000'000, 1'000'000, 1'000, 100);
  scene.head.t_us = 1'000'000;
  scene.beam.has_running = true;
  JobRow& job = scene.beam.running.job;
  job.id = 2;
  job.kind = JobKindCode::TRACK;
  job.track = 1;
  job.state = JobStateCode::RUNNING;
  job.release_us = job.start_us = 997'900;
  job.deadline_us = 1'500'000;
  job.end_us = 1'002'000;
  job.k = 2;
  job.exec_us = 4'100;
  const Strings en{};
  ResourcesModel model(MetricsWorker::Mode::INLINE);
  std::int64_t wall = 0;
  const auto shares = [&](GuiState state) {   // of tracking and of idle time
    ViewModel vm = scene.view(1'000'000, state);
    vm.wall_us = wall += 1'000'000;
    model.update(vm, en, nullptr);
    model.update(vm, en, nullptr);
    REQUIRE(model.last());
    std::pair<double, double> x{-1.0, -1.0};
    for (const sim::eval::RtMetric& m : model.last()->all.metrics) {
      if (m.e == 36) x.first = m.y;
      if (m.e == 41) x.second = m.y;
    }
    return x;
  };
  CHECK(shares(GuiState::RUNNING) == std::pair(0.0, 1.0));
  CHECK(shares(GuiState::ABORTED) == std::pair(0.0021, 0.9979));
  CHECK(shares(GuiState::ABORTED) == std::pair(0.0021, 0.9979));
  CHECK(model.submissions() == 2);
}

TEST_CASE("A stopped recording below L3 explains the missing jobs and the idle time", "[model][queue]") {
  res_test::DemoRun::Options o;
  o.t_end_us = 1'000'000;
  o.l3_events = false;
  res_test::DemoRun run(o);
  run.scene.source = ViewSource::REPLAY;
  run.scene.unstarted.clear();
  const Strings en{};
  const std::string note = en.fmt("panel.resources.note.waiting", {{"level", "L2"}});
  CHECK(note == "Jobs that still waited or ran when the run stopped are not recorded at Recording level L2. "
                "The values here leave them out, so the time of the last look counts as idle.");
  struct Shown {
    std::string engine, search, track;
    bool note = false;
  };
  const auto shown = [&](bool recorded) {
    ResourcesModel model(MetricsWorker::Mode::INLINE);
    ViewModel vm = run.scene.view(1'000'000, GuiState::REPLAY);
    vm.waiting_recorded = recorded;
    model.update(vm, en, nullptr);
    const auto* counters = model.view().table("engine");
    REQUIRE(counters);
    const auto found = std::find_if(counters->rows.begin(), counters->rows.end(),
                                    [](const auto& row) { return row.front().copy == "N_JOBS_UNSERVED"; });
    REQUIRE(found != counters->rows.end());
    const auto* kinds = model.view().table("jobs");
    REQUIRE(kinds);
    REQUIRE(kinds->rows.size() == 4);
    CHECK(kinds->rows.back()[1].copy == (recorded ? "0" : ""));
    const auto& notes = model.view().notes;
    return Shown{(*found)[1].text, kinds->rows.back()[1].text, kinds->rows.back()[4].text,
                 std::find(notes.begin(), notes.end(), note) != notes.end()};
  };
  const Shown finished = shown(true);
  CHECK(finished.engine == "0");
  CHECK(finished.search == "0");
  CHECK(finished.track == "0");
  CHECK_FALSE(finished.note);
  const Shown stopped = shown(false);
  CHECK(stopped.engine == "Not recorded");
  CHECK(stopped.search == "Not recorded");
  CHECK(stopped.track == "Not recorded");
  CHECK(stopped.note);
}

TEST_CASE("The page says until when the requested utilization of a stopped recording is known", "[model]") {
  res_test::Scene scene(10'000'000, 100'000, 1'000, 100);
  scene.rs.log_level = "L3";
  scene.source = ViewSource::REPLAY;
  scene.event_row(0, "TRACK_CONFIRM", "", 1);
  scene.event_row(300'000, "JOB_REQUEST", "PERIODIC", 1, 1, 400'000, 1'400'000);
  JobRow job;
  job.id = 1;
  job.kind = JobKindCode::TRACK;
  job.track = 1;
  job.request_us = 300'000;
  job.release_req_us = job.release_us = 400'000;
  job.deadline_us = 1'400'000;
  job.k = 0;
  job.dwell_us = 1'500;
  scene.unstarted = {job};
  const Strings en{};
  const std::string note = en.fmt("panel.resources.note.dwell_count", {{"t", "0.300 s"}});
  const auto notes = [&] {
    ResourcesModel model(MetricsWorker::Mode::INLINE);
    model.update(scene.view(500'000, GuiState::REPLAY), en, nullptr);
    model.update(scene.view(500'000, GuiState::REPLAY), en, nullptr);  // takes the finished calculation
    REQUIRE(model.last());
    return model.view().notes;
  };
  const auto unknown = notes();
  CHECK(std::find(unknown.begin(), unknown.end(), note) != unknown.end());
  scene.unstarted[0].k = 2;
  scene.unstarted[0].exec_us = 3'100;
  const auto known = notes();
  CHECK(std::find(known.begin(), known.end(), note) == known.end());

  // Below L3 the job is not recorded at all. It was requested after the confirmation of its track at 0.2 s or later.
  scene.new_run();
  scene.rs.log_level = "L2";
  scene.event_row(200'000, "TRACK_CONFIRM", "", 1);
  ViewModel vm = scene.view(500'000, GuiState::REPLAY);
  const auto shown = [&](bool recorded) {
    vm.waiting_recorded = recorded;
    ResourcesModel model(MetricsWorker::Mode::INLINE);
    model.update(vm, en, nullptr);
    model.update(vm, en, nullptr);
    REQUIRE(model.last());
    const TextCell* mean = cell_of(model.view(), "unom", "U_NOM_MEAN_FRAC");
    REQUIRE(mean);
    return std::pair{mean->text, model.view().notes};
  };
  const std::string missing = "The requested utilization is known until 0.200 s, because a tracking job requested later "
                              "can be missing from the record.";
  const auto stopped = shown(false);
  CHECK(stopped.first.empty());
  CHECK(std::find(stopped.second.begin(), stopped.second.end(), missing) != stopped.second.end());
  const auto finished = shown(true);
  CHECK_FALSE(finished.first.empty());
  CHECK(std::find(finished.second.begin(), finished.second.end(), missing) == finished.second.end());
}

TEST_CASE("A decision stop time shorter than a millisecond keeps its microseconds", "[model]") {
  const auto shown = [](Time stop_us) {
    res_test::Scene scene(10'000'000, 1'000'000, 1'000, 100);
    scene.event_row(100'000, "STOP_START", "DECISION", 0, 0, 100'000 + stop_us);
    scene.event_row(100'000 + stop_us, "STOP_END", "DECISION");
    ResourcesModel model(MetricsWorker::Mode::INLINE);
    model.update(scene.view(1'000'000), Strings{}, nullptr);
    model.update(scene.view(1'000'000), Strings{}, nullptr);  // takes the finished calculation
    const auto* counters = model.view().table("engine");
    REQUIRE(counters);
    const auto row = std::find_if(counters->rows.begin(), counters->rows.end(),
                                  [](const auto& r) { return r.front().copy == "STOP_TIME_DECISION_US"; });
    REQUIRE(row != counters->rows.end());
    return (*row)[2].text;
  };
  CHECK(shown(400) == "0.0004 s");
  CHECK(shown(4'800) == "0.005 s");
}

TEST_CASE("13.2.9 run end: one more calculation after FINALIZING with t_cut = T_end; FINISHED shows summary.csv",
          "[model][REQ-GUI-015]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  ResourcesModel m(MetricsWorker::Mode::INLINE);
  const Strings en{};
  play(run, m, en, 100'000);
  const Time T = run.opt.t_end_us;
  run.advance(T);   // END snapshot (FINALIZING)
  ViewModel vm = run.scene.view(T, GuiState::FINALIZING);
  vm.wall_us = T + 1'000'000;
  m.update(vm, en, nullptr);
  vm.wall_us = T + 1'100'000;
  m.update(vm, en, nullptr);
  REQUIRE(m.last());
  CHECK(m.last()->final);
  CHECK(m.last()->t_cut == T);
  const std::uint64_t n = m.submissions();
  vm.wall_us = T + 3'000'000;
  m.update(vm, en, nullptr);
  CHECK(m.submissions() == n);   // the run-end calculation runs once

  // FINISHED with the run's summary.csv: its values replace the running ones; the last calculation equals it.
  const sim::eval::RtValues direct = sim::eval::rt_metrics(run.eval_jobs, run.eval_stops, run.eval_blocks,
                                                           run.eval_clamps, run.eval_tracks, run.params(), T);
  const SummaryParse p = parse_summary_csv(res_test::summary_csv(direct, run.quantiles));
  REQUIRE(p.table);
  vm.state = GuiState::FINISHED;
  vm.wall_us = T + 4'000'000;
  m.update(vm, en, &*p.table);
  REQUIRE(m.final_check());
  CHECK(m.final_check()->different == 0);
  CHECK(m.final_check()->no_row == 0);
  CHECK(m.final_check()->equal == m.final_check()->rows.size());
  const ResourcesView& v = m.view();
  CHECK(v.source == "Recorded final metrics");
  const TextCell* occ = cell_of(v, "occupancy", "OCC_TRACK_FRAC");
  REQUIRE(occ != nullptr);
  CHECK_FALSE(occ->display);
  CHECK(occ->copy == p.table->metric_row(36)->value);   // exact copy = the CSV cell
  // Metric 87, the SEARCH deadline-miss ratio, is an rt_metrics output (CH11 11.8): a deadlines row of its own.
  REQUIRE(p.table->metric_row(87) != nullptr);
  const TextCell* search_dl = cell_of(v, "deadlines", "DEADLINE_MISS_SEARCH_FRAC");
  REQUIRE(search_dl != nullptr);
  CHECK(search_dl->copy == p.table->metric_row(87)->value);
  const TextTable* s = v.table("summary");
  REQUIRE(s != nullptr);
  REQUIRE_FALSE(s->notes.empty());
  CHECK(s->notes[0].starts_with(std::to_string(m.final_check()->equal) + "/"));
  // operator view: the 13.3.2 closed list is hidden
  CHECK_FALSE(any_row(s, 0, "FAIL_FRAC"));
  CHECK_FALSE(any_row(s, 0, "N_TARGETS"));
  CHECK_FALSE(any_row(s, 1, "W-SAMEBIN"));
  CHECK(any_row(s, 0, "DEADLINE_MISS_FRAC"));
  CHECK(any_row(s, 0, "DEADLINE_MISS_SEARCH_FRAC"));
  CHECK_FALSE(any_row(v.table("engine"), 0, "N_TARGETS"));
  CHECK_FALSE(any_row(v.table("warnings"), 0, "W-SAMEBIN"));
  CHECK(any_row(v.table("warnings"), 0, "W-PDEST"));
  CHECK_FALSE(v.truth_drawn);
  // analyst view: they appear and the screen gets the TRUTH badge
  vm.truth_shown = true;
  m.update(vm, en, &*p.table);
  const ResourcesView& a = m.view();
  CHECK(any_row(a.table("summary"), 0, "FAIL_FRAC"));
  CHECK(any_row(a.table("summary"), 0, "N_TARGETS"));
  CHECK(any_row(a.table("engine"), 0, "N_TARGETS"));
  CHECK(any_row(a.table("warnings"), 0, "W-SAMEBIN"));
  CHECK(a.truth_drawn);
  // FINISHED without a summary source: the run-end calculation with a note
  vm.truth_shown = false;
  m.update(vm, en, nullptr);
  CHECK(m.view().source.starts_with("Final statistics through 10.000 s"));
  REQUIRE_FALSE(m.view().notes.empty());
  CHECK(m.view().notes.back() == en.tr("panel.resources.note.no_summary"));
}

TEST_CASE("13.2.9 replay: the class of a track comes from tracks.csv class_id even when no snapshot showed it",
          "[model]") {
  // The classes of the demo's tracks, read once from the live track table along the run.
  std::vector<TrackFinal> finals;
  {
    res_test::DemoRun probe(res_test::DemoRun::Options{});
    for (Time t = 50'000; t <= probe.opt.t_end_us; t += 50'000) {
      probe.advance(t);
      for (const TrackRow& k : probe.scene.tracks) {
        if (std::none_of(finals.begin(), finals.end(), [&k](const TrackFinal& f) { return f.id == k.id; })) {
          finals.push_back(TrackFinal{k.id, 0, 0, kNoTargetId, std::string(k.cls.name)});
        }
      }
    }
  }
  std::sort(finals.begin(), finals.end(), [](const TrackFinal& a, const TrackFinal& b) { return a.id < b.id; });
  REQUIRE(finals.size() == 3);
  // A replay seeked straight to the run end: the live track table is empty there, the folder's track records are not.
  const auto run_end = [&finals](bool with_finals) {
    res_test::DemoRun run(res_test::DemoRun::Options{});
    run.advance(run.opt.t_end_us);
    run.scene.source = ViewSource::REPLAY;
    ResourcesModel m(MetricsWorker::Mode::INLINE);
    ViewModel vm = run.scene.view(run.opt.t_end_us, GuiState::REPLAY);
    vm.tracks = {};
    if (with_finals) vm.track_finals = finals;
    const Strings en{};
    vm.wall_us = 1'000'000;
    m.update(vm, en, nullptr);   // hands the run-end calculation to the (inline) worker
    vm.wall_us = 2'000'000;
    m.update(vm, en, nullptr);   // takes its result
    REQUIRE(m.last());
    return *m.last();
  };
  const RtResult with = run_end(true);
  CHECK(with.n_unclassified == 0);
  REQUIRE(with.classes.size() == 2);   // aircraft, fighter
  CHECK(with.classes[0].cls == "aircraft");
  CHECK(with.classes[1].cls == "fighter");
  const RtResult without = run_end(false);
  CHECK(without.classes.empty());
  CHECK(without.n_unclassified > 0);
}

TEST_CASE("13.2.9 Stop: the run-end calculation uses t_cut = t_last", "[model]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  ResourcesModel m(MetricsWorker::Mode::INLINE);
  const Strings en{};
  for (Time t = 100'000; t <= 4'200'000; t += 100'000) {
    run.advance(t);
    m.update(run.scene.view(t), en, nullptr);
  }
  run.stop_at(4'250'000);
  ViewModel vm = run.scene.view(4'250'000, GuiState::FINALIZING);
  vm.wall_us = 9'000'000;
  m.update(vm, en, nullptr);
  vm.wall_us = 9'500'000;
  m.update(vm, en, nullptr);
  REQUIRE(m.last());
  CHECK(m.last()->final);
  CHECK(m.last()->t_cut == 4'250'000);
}

TEST_CASE("13.2.9 without L3 rows: 79, 83, 84, 86 and the EXPLICIT count are not shown, with a note", "[model]") {
  res_test::DemoRun::Options o;
  o.l3_events = false;
  res_test::DemoRun run(o);
  ResourcesModel m(MetricsWorker::Mode::INLINE);
  const Strings en{};
  play(run, m, en, 200'000);
  REQUIRE(m.last());
  CHECK_FALSE(m.l3_rows());
  const ResourcesView& v = m.view();
  REQUIRE_FALSE(v.notes.empty());
  CHECK(v.notes.front() == en.tr("panel.resources.note.live"));
  for (const char* token : {"DEADLINE_MISS_REQ_FRAC", "DEADLINE_POSTPONED_FRAC", "DEADLINE_NONIMPLICIT_FRAC"}) {
    const TextCell* c = cell_of(v, "deadlines", token);
    REQUIRE(c != nullptr);
    CHECK(c->text == "Unavailable");
    CHECK(c->copy.empty());
  }
  const TextCell* cancel = cell_of(v, "deadlines", "CANCEL_BEFORE_DEADLINE_FRAC");   // 85 needs no L3 row
  REQUIRE(cancel != nullptr);
  CHECK_FALSE(cancel->text.empty());
  const TextCell* ex = cell_of(v, "unom", "N_TRACK_JOBS_EXPLICIT");
  REQUIRE(ex != nullptr);
  CHECK(ex->text == "Unavailable");
  const TextTable* rev = v.table("revisit");
  REQUIRE(rev != nullptr);
  CHECK(rev->rows[0].back().text == "Unavailable");   // 79 (largest update gap) needs TRACK_UPDATE
  CHECK_FALSE(rev->rows[0][3].text.empty());  // 76 does not
  for (const GuiState ended : {GuiState::ABORTED, GuiState::FINISHED}) {  // an end without a summary
    ViewModel vm = run.scene.view(1000000);
    vm.state = ended;
    m.update(vm, en, nullptr);
    REQUIRE_FALSE(m.view().notes.empty());
    CHECK(m.view().notes.front() == en.tr("panel.resources.note.live_ended"));
  }

  run.scene.source = ViewSource::REPLAY;
  run.scene.rs.log_level = "L2";
  ResourcesModel replay(MetricsWorker::Mode::INLINE);
  replay.update(run.scene.view(1000000), en, nullptr);
  REQUIRE_FALSE(replay.view().notes.empty());
  CHECK(replay.view().notes.front() == en.tr("panel.resources.note.no_l3"));
}

TEST_CASE("A new run in the same session starts the screen again; no run shows nothing", "[model]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  ResourcesModel m(MetricsWorker::Mode::INLINE);
  const Strings en{};
  play(run, m, en, 250'000);
  REQUIRE(m.last());
  REQUIRE_FALSE(m.occ().closed().empty());
  run.scene.new_run();
  ViewModel vm = run.scene.view(0);
  vm.wall_us = 20'000'000;
  m.update(vm, en, nullptr);
  CHECK_FALSE(m.last());
  CHECK(m.occ().closed().empty());
  CHECK(m.plugin_unom().empty());
  ViewModel none;
  m.update(none, en, nullptr);
  CHECK(m.view().tables.empty());
  CHECK(m.view().source == en.tr("panel.resources.no_run"));
}

TEST_CASE("A longer run in the same session leaves nothing of the last one on the page", "[model]") {
  const auto texts = [](const ResourcesModel& m) {
    std::vector<std::string> out;
    for (const auto& table : m.view().tables)
      for (const auto& row : table.rows)
        for (const auto& cell : row) out.push_back(table.id + ": " + cell.text);
    return out;
  };
  const Strings en{};
  res_test::DemoRun last(res_test::DemoRun::Options{});
  ResourcesModel m(MetricsWorker::Mode::INLINE);
  last.advance(500'000);
  m.update(last.scene.view(500'000), en, nullptr);
  const auto earlier = texts(m);
  // Another dwell length gives other jobs. The page is hidden until the run has passed the last one.
  res_test::DemoRun next(res_test::DemoRun::Options{.t_d_us = 5'000});
  next.advance(4'000'000);
  last.scene.stores = next.scene.stores;
  ViewModel vm = last.scene.view(4'000'000);
  vm.wall_us = 20'000'000;
  m.update(vm, en, nullptr);
  ResourcesModel fresh(MetricsWorker::Mode::INLINE);
  fresh.update(vm, en, nullptr);
  CHECK(texts(m) != earlier);
  CHECK(texts(m) == texts(fresh));
}

TEST_CASE("Resource table titles and the statistics source resolve to English", "[model][strings]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  ResourcesModel model(MetricsWorker::Mode::INLINE);
  const Strings en{};
  for (Time t = 250'000; t <= 5'000'000; t += 250'000) {
    run.advance(t);
    model.update(run.scene.view(t), en, nullptr);
  }
  const ResourcesView& e = model.view();
  REQUIRE_FALSE(e.tables.empty());
  for (const auto& table : e.tables) {
    INFO(table.id);
    CHECK_FALSE(table.title.starts_with("panel."));
  }
  const std::string prefix = "Calculated through ";
  REQUIRE(e.source.starts_with(prefix));
}

TEST_CASE("The threaded worker delivers results to the model", "[model][worker]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  ResourcesModel m;   // THREAD
  const Strings en{};
  run.advance(3'000'000);
  ViewModel vm = run.scene.view(3'000'000);
  m.update(vm, en, nullptr);
  REQUIRE(m.submissions() == 1);
  m.worker().wait();
  vm.wall_us += 300'000;
  m.update(vm, en, nullptr);
  REQUIRE(m.last());
  CHECK(m.last()->t_cut == 3'000'000);
}

TEST_CASE("Seeking back to zero releases resource measurements from the end of the recording", "[model]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  run.advance(run.opt.t_end_us);
  run.scene.source = ViewSource::REPLAY;
  auto vm = run.scene.view(run.opt.t_end_us, GuiState::REPLAY);
  ResourcesModel model(MetricsWorker::Mode::INLINE);
  const Strings strings;
  model.update(vm, strings, nullptr);
  ++vm.wall_us;
  model.update(vm, strings, nullptr);
  REQUIRE(model.last());
  vm.t_disp_us = 0;
  ++vm.wall_us;
  model.update(vm, strings, nullptr);
  CHECK_FALSE(model.last());
  CHECK(model.view().source == strings.tr("panel.resources.source.none"));
}
