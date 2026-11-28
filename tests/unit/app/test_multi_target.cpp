// SPDX-License-Identifier: MIT
// Multi-target runs through run_one: the generator scenario SCN-LOAD-BASE (CH10 10.6.6, 100 aircraft, scheduled
// search without detections) as far as the finished units carry it, and the aircraft group fixture of TST-SYS-009
// (REQ-SYS-037).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "core/serial/toml_tree.hpp"
#include "unit/app/app_test_util.hpp"

using apptest::Case;
using apptest::RunOut;

namespace {

void print_run(const char* name, const RunOut& r) {
  std::map<std::string, std::size_t> events;
  for (const apptest::EventCopy& e : r.events) ++events[e.event == "WARNING" || e.event == "ERROR" ? e.event + " " + e.code + " " + e.reason : e.event];
  std::printf("%s: status %s, wall %.2f s, looks %zu, steps %lld, max live tracks %lld\n", name, r.status().c_str(),
              r.wall_s, r.looks.size(), static_cast<long long>(r.steps), static_cast<long long>(r.max_live_tracks));
  for (const auto& [event, n] : events) std::printf("  %-40s %zu\n", event.c_str(), n);
  for (const char* s : {"truth", "timeline", "meas", "track", "eval"})
    std::printf("  stream %-9s %lld records\n", s, static_cast<long long>(r.stream_records(s)));
  const sim::serial::Value* run = r.manifest.find("run");
  const sim::serial::Value* stop = run != nullptr ? run->find("stop") : nullptr;
  if (stop != nullptr && stop->is_object()) {
    const sim::serial::Value* rule = stop->find("rule");
    const sim::serial::Value* message = stop->find("message");
    const sim::serial::Value* t = stop->find("t_us");
    std::printf("  run.stop: rule %s, t_us %s, message %s\n", rule != nullptr && rule->is_string() ? rule->as_string().c_str() : "?",
                t != nullptr && t->is_string() ? t->as_string().c_str() : "?",
                message != nullptr && message->is_string() ? message->as_string().c_str() : "?");
  }
  for (const int e : {1, 10, 21, 42, 46, 47}) {
    const std::optional<double> v = apptest::summary_value(r.run_dir, e);
    if (v) std::printf("  metric %2d = %.6g\n", e, *v);
  }
}

}  // namespace

TEST_CASE("SCN-LOAD-BASE run 0: 100 generated aircraft with scheduled search", "[app][multi]") {
  // The embedded registry of the build (no test copy): the scenario generator and the two-way separation test are
  // bound in registry/scn.toml.
  const RunOut r = apptest::run(Case{.scenario = "scn_load_base", .tag = "load_base"});
  print_run("SCN-LOAD-BASE", r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  CHECK(r.count("TRUTH_SPAWN") == 100);
  CHECK(r.control_calls_in_truth_items == 0);
  CHECK(r.truth_rows_equal == r.truth_rows_checked);
  CHECK(r.view_tracks_missing == 0);
  CHECK(r.view_pending_checked > 10000);    // up to 97 live tracks at 3 600 grid times
  CHECK(r.view_pending_with_job > 0);
  CHECK(r.view_pending_wrong == 0);         // `pending` of every track view is its unstarted TRACK job
  CHECK(r.count("TRACK_INIT") == 100);   // one cue per target (MDL-TGT-CUE-v1)
  CHECK(r.count("ERROR") == 0);
  CHECK(r.rows[sim::core::file_id::kTargets] == 100);
  CHECK(r.rows[sim::core::file_id::kTracks] == 100);
}

TEST_CASE("SCN-LOAD-BASE at level L3, first 30 s: every multi-producer row closes", "[app][multi]") {
  namespace fid = sim::core::file_id;
  const RunOut r = apptest::run(Case{.scenario = "scn_load_base",
                                     .set_list = {"logging.level=\"L3\"", "run.end_us=30000000"},
                                     .tag = "load_base_l3"});
  print_run("SCN-LOAD-BASE L3 30 s", r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  // looks.csv: one row per job that got a JOB record (CH12 12.5.1): the executed looks and the jobs that ended
  // without a look.
  const std::size_t jobs = r.count("LOOK_END") + r.count("JOB_CANCEL") + r.count("JOB_DISCARD") + r.count("JOB_UNSERVED");
  CHECK(r.rows[fid::kLooks] == jobs);
  CHECK(r.rows[fid::kTracks] == r.count("TRACK_INIT"));
  CHECK(r.rows[fid::kDetections] > 0);
  CHECK(r.rows[fid::kUpdates] > 0);
  CHECK(r.rows[fid::kDwells] > 0);
  // The files hold the rows the tap saw.
  CHECK(apptest::read_csv(r.run_dir / "looks.csv").rows.size() == r.rows[fid::kLooks]);
  CHECK(apptest::read_csv(r.run_dir / "detections.csv").rows.size() == r.rows[fid::kDetections]);
  CHECK(apptest::read_csv(r.run_dir / "updates.csv").rows.size() == r.rows[fid::kUpdates]);
  CHECK(apptest::read_csv(r.run_dir / "dwells.csv").rows.size() == r.rows[fid::kDwells]);
  // tracks.csv n_cancelled and n_discarded of every track against the looks.csv rows of its jobs: the JOB records
  // reach track management through the run assembler, also those of the cancellations at the track's own end.
  const apptest::Csv looks = apptest::read_csv(r.run_dir / "looks.csv");
  const apptest::Csv tracks = apptest::read_csv(r.run_dir / "tracks.csv");
  std::map<std::string, std::pair<std::size_t, std::size_t>> ended;   // track -> (cancelled, discarded) jobs
  std::size_t cancelled = 0, discarded = 0;
  for (std::size_t i = 0; i < looks.rows.size(); ++i) {
    const std::string& track = looks.at(i, "track_id");
    if (track.empty()) continue;   // SEARCH jobs
    if (looks.at(i, "job_state") == "CANCELLED") {
      ++ended[track].first;
      ++cancelled;
    } else if (looks.at(i, "job_state") == "DISCARDED") {
      ++ended[track].second;
      ++discarded;
    }
  }
  REQUIRE(tracks.rows.size() == r.count("TRACK_INIT"));
  std::size_t mismatches = 0;
  for (std::size_t i = 0; i < tracks.rows.size(); ++i) {
    const std::pair<std::size_t, std::size_t> want = ended[tracks.at(i, "track_id")];
    if (tracks.at(i, "n_cancelled") != std::to_string(want.first)) ++mismatches;
    if (tracks.at(i, "n_discarded") != std::to_string(want.second)) ++mismatches;
  }
  CHECK(mismatches == 0);
  CHECK(cancelled > 0);   // the run has tracks that end with a job pending
  std::printf("  own jobs ended without a look: %zu cancelled, %zu discarded\n", cancelled, discarded);
  std::printf("  rows: looks %zu, dwells %zu, detections %zu, updates %zu, tracks %zu\n",
              static_cast<std::size_t>(r.rows[fid::kLooks]), static_cast<std::size_t>(r.rows[fid::kDwells]),
              static_cast<std::size_t>(r.rows[fid::kDetections]), static_cast<std::size_t>(r.rows[fid::kUpdates]),
              static_cast<std::size_t>(r.rows[fid::kTracks]));
}

#if defined(PHAROS_PLUGINS_POLICIES_L2)
namespace {

// TST-SYS-009 aircraft group fixture (REQ-SYS-031, REQ-SYS-037): two aircraft groups of 3 and 2 members, the second
// with a declared lifetime shorter than the run, EDF+WMDD, 30 s.
constexpr std::string_view kTwoGroups = R"(# two aircraft groups (TST-SYS-009 fixture)
[meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TWO-GROUPS"
title = "Two aircraft groups, EDF+WMDD"
purpose = "EXPERIMENT"

[run]
master_seed = 20270202
end_us = 30_000_000

[models]
MDL-TGT-AIRRAND-v1 = "MARKOV-CT"
MDL-RRM-SEARCH-v1 = "NONE"

[scenario]
min_elev_deg = 0.5
minsep.mode = "WARN"

[policy]
plugins = ["ALG-EDF-v1", "ALG-WMDD-v1"]

[track_class.aircraft]
dwells = 2

[alg.edf.aircraft]
band_edges_m = [0.0]
period_us = [1_000_000]
k = [2]

[[target_group]]
name = "near"
kind = "AIRCRAFT"
count = 3
track_class = "aircraft"
spawn_us = [0, 4_000_000]
slant_range_m = [30_000.0, 60_000.0]
bearing_max_deg = 40.0
course_spread_deg = 30.0
maneuver = "RANDOM"
cue_range_rule = "PD-LEVEL"
cue_pd = 0.9

[[target_group]]
name = "far"
kind = "AIRCRAFT"
count = 2
track_class = "aircraft"
spawn_us = [1_000_000, 6_000_000]
life_us = 12_000_000
slant_range_m = [40_000.0, 80_000.0]
bearing_max_deg = 40.0
course_spread_deg = 30.0
cue_range_rule = "PD-LEVEL"
cue_pd = 0.9
)";

}  // namespace

TEST_CASE("REQ-SYS-037 (TST-SYS-009): two aircraft groups with EDF+WMDD at L3 keep the records of every target",
          "[app][multi]") {
  namespace fs = std::filesystem;
  const fs::path dir = apptest::out_root() / "scenarios" / "two_groups";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  const fs::path file = dir / "scn_two_groups.toml";
  std::ofstream(file, std::ios::binary) << kTwoGroups;
  const RunOut r =
      apptest::run(Case{.set_list = {"logging.level=\"L3\""}, .tag = "two_groups", .scenario_file = file});
  print_run("SCN-TWO-GROUPS L3 30 s", r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  CHECK(r.count("SCENARIO_END") == 1);
  CHECK(r.count("PLUGIN_ERROR") == 0);
  constexpr std::int64_t kEnd = 30000000;
  constexpr std::int64_t kBlock = 65536;   // B_ID of CH10 EQ-10-006

  // (a) one targets.csv row per resolved aircraft; TargetId (g + 1) B_ID + m for member m of group g.
  const std::set<std::int64_t> want_ids = {kBlock + 0, kBlock + 1, kBlock + 2, 2 * kBlock + 0, 2 * kBlock + 1};
  const apptest::Csv targets = apptest::read_csv(r.run_dir / "targets.csv");
  std::set<std::int64_t> ids;
  for (std::size_t i = 0; i < targets.rows.size(); ++i)
    ids.insert(apptest::csv_int(targets.at(i, "target_id")).value_or(-1));
  CHECK(targets.rows.size() == want_ids.size());
  CHECK(ids == want_ids);
  // The resolved scenario lists the same targets.
  std::set<std::int64_t> resolved_ids;
  const std::string resolved = apptest::read_text(r.run_dir / "scenario.resolved.toml");
  const sim::serial::TomlParseResult parsed = sim::serial::parse_toml(resolved);
  REQUIRE(parsed.ok());
  const sim::serial::TomlValue* elements = parsed.root.find("target");
  REQUIRE(elements != nullptr);
  REQUIRE(elements->is_array());
  for (const sim::serial::TomlValue& e : elements->as_array()) {
    const sim::serial::TomlValue* id = e.find("id");
    REQUIRE(id != nullptr);
    resolved_ids.insert(id->as_int());
  }
  CHECK(resolved_ids == want_ids);

  // (b) truth.csv has a row at every 50 000 us grid time of each target's truth lifetime [t_spawn, t_stop) and no
  // other: t_stop = min(t_spawn + L_decl, T_end) (CH05 EQ-05-059), L_decl = 12 s for group "far", none for "near".
  const apptest::Csv truth = apptest::read_csv(r.run_dir / "truth.csv");
  std::map<std::int64_t, std::vector<std::int64_t>> times;
  for (std::size_t i = 0; i < truth.rows.size(); ++i) {
    const std::int64_t id = apptest::csv_int(truth.at(i, "target_id")).value_or(-1);
    times[id].push_back(apptest::csv_int(truth.at(i, "t_us")).value_or(-1));
  }
  std::size_t declared_ends = 0;
  for (std::size_t i = 0; i < targets.rows.size(); ++i) {
    const std::int64_t id = apptest::csv_int(targets.at(i, "target_id")).value_or(-1);
    CAPTURE(id);
    const std::int64_t spawn = apptest::csv_int(targets.at(i, "t_spawn_us")).value_or(-1);
    const std::int64_t stop = apptest::csv_int(targets.at(i, "t_end_us")).value_or(-1);
    const std::int64_t want_stop = id >= 2 * kBlock ? std::min(spawn + 12000000, kEnd) : kEnd;
    CHECK(stop == want_stop);
    if (stop < kEnd) {
      CHECK(targets.at(i, "end_reason") == "DECLARED_END");
      ++declared_ends;
    } else {
      CHECK(targets.at(i, "end_reason") == "SCENARIO_END");
    }
    std::vector<std::int64_t> grid;
    for (std::int64_t t = (spawn + 49999) / 50000 * 50000; t < stop; t += 50000) grid.push_back(t);
    CHECK(times[id] == grid);
  }
  CHECK(declared_ends == 2);
  CHECK(truth.rows.size() == r.rows[sim::core::file_id::kTruth]);

  // (c) every looks.csv row of a track look has a track_id of tracks.csv; (d) every primary_track_id of targets.csv
  // has looks.csv rows.
  const apptest::Csv looks = apptest::read_csv(r.run_dir / "looks.csv");
  const apptest::Csv tracks = apptest::read_csv(r.run_dir / "tracks.csv");
  std::set<std::string> track_ids, look_tracks;
  for (std::size_t i = 0; i < tracks.rows.size(); ++i) track_ids.insert(tracks.at(i, "track_id"));
  std::size_t track_rows = 0;
  for (std::size_t i = 0; i < looks.rows.size(); ++i) {
    const std::string& kind = looks.at(i, "task_kind");
    const std::string& track = looks.at(i, "track_id");
    if (kind == "TRACK") {
      ++track_rows;
      CHECK(!track.empty());
    }
    if (track.empty()) continue;
    CHECK(track_ids.count(track) == 1);
    look_tracks.insert(track);
  }
  CHECK(track_rows > 0);
  std::size_t primaries = 0;
  for (std::size_t i = 0; i < targets.rows.size(); ++i) {
    const std::string& primary = targets.at(i, "primary_track_id");
    if (primary.empty()) continue;
    ++primaries;
    CHECK(look_tracks.count(primary) == 1);
  }
  CHECK(primaries > 0);
}
#endif
