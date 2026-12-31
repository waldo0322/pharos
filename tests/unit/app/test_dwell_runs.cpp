// SPDX-License-Identifier: MIT
// Dwell lengths in whole runs (MDL-RAD-DWELL-v1, CH06 EQ-06-012 and EQ-06-092): targets beyond the receive window of
// the shortest dwell, through the host, the sensor, the evaluator and the log files. The expected lengths come from
// the window limits, computed here from the speed of light and the pulse length of waveform 8.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "unit/app/app_test_util.hpp"

using apptest::Case;
using apptest::Csv;
using apptest::EventCopy;
using apptest::RunOut;
using Catch::Matchers::WithinRel;
using sim::Time;
namespace fs = std::filesystem;

namespace {

constexpr const char* kL3 = "logging.level=\"L3\"";
constexpr const char* kBlair = "models.MDL-RAD-DWELL-v1=\"BLAIR\"";

// The far limit c (t_d - tau_e) / 2 of the receive window of a dwell of t_d us (EQ-06-012).
double window_m(Time t_d_us) { return 299792458.0 * (static_cast<double>(t_d_us) * 1e-6 - 93.6e-6) / 2.0; }

// The shortest dwell of 1 000, 1 500 and 2 000 us whose window reaches range_m + margin_m, else the longest.
Time length_us(double range_m, double margin_m) {
  for (const Time t : {Time{1000}, Time{1500}}) {
    if (range_m + margin_m <= window_m(t)) return t;
  }
  return 2000;
}

fs::path scenario_file(std::string_view tag, std::string_view text) {
  const fs::path dir = apptest::out_root() / "scenarios" / fs::path(tag);
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  const fs::path file = dir / "scenario.toml";
  std::ofstream os(file, std::ios::binary);
  os << text;
  return file;
}

std::string straight_target(std::string_view name, double rcs_m2, double x_m, double y_m, double course_deg,
                            double speed_mps) {
  return "\n[[target]]\nname = \"" + std::string(name) + "\"\nkind = \"AIRCRAFT-SEGMENTS\"\nspawn_us = 0\nrcs_mean_m2 = " +
         std::to_string(rcs_m2) + "\ncue_range_rule = \"DECLARED\"\ncue_range_m = 300_000.0\nsegments.x0_m = " +
         std::to_string(x_m) + "\nsegments.y0_m = " + std::to_string(y_m) +
         "\nsegments.alt_m = 9000.0\nsegments.speed_mps = " + std::to_string(speed_mps) +
         "\nsegments.course_deg = " + std::to_string(course_deg) + "\n";
}

// Three aircraft at about 95 km, 160 km and 243 km, each with looks of two dwells every 0.5 s after its first looks;
// a scheduled search and a beam switch of 100 us.
fs::path three_ranges(std::string_view tag) {
  return scenario_file(tag, R"([meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TEST-RANGES"
title = "Three aircraft whose looks need 1 ms, 1.5 ms and 2 ms"
purpose = "EXPERIMENT"

[run]
master_seed = 1101
end_us = 5_000_000

[radar]
beam_switch_us = 100

[search]
dwells_per_frame = 100
frame_us = 1_000_000

[track_class.aircraft]
dwells = 2

[alg.edf.aircraft]
band_edges_m = [0.0]
period_us = [500_000]
k = [2]
)" + straight_target("near", 10.0, -30000.0, 90000.0, 180.0, 300.0) +
                                straight_target("middle", 20.0, 0.0, 160000.0, 180.0, 300.0) +
                                straight_target("far", 50.0, 60000.0, 235000.0, 180.0, 300.0));
}

// One aircraft that flies outward through the far limit of a 1 ms dwell; no range margin, a look every 0.1 s.
fs::path window_crossing(std::string_view tag) {
  return scenario_file(tag, R"([meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TEST-CROSSING"
title = "One aircraft leaves the receive window of the shortest dwell"
purpose = "EXPERIMENT"

[run]
master_seed = 1101
end_us = 4_000_000

[models]
MDL-RRM-SEARCH-v1 = "NONE"

[radar]
dwell_margin_m = 0.0

[track_class.aircraft]
dwells = 1

[alg.edf.aircraft]
band_edges_m = [0.0]
period_us = [100_000]
k = [1]
)" + straight_target("t1", 10.0, 0.0, 135000.0, 0.0, 400.0));
}

void info_run(const RunOut& r) {
  UNSCOPED_INFO("status " << r.status() << ", stop: " << r.stop_text());
  for (const EventCopy& e : r.events)
    if (e.event == "ERROR") UNSCOPED_INFO(e.event << " " << e.code << " " << e.reason << " " << e.tag);
}

std::int64_t int_at(const Csv& c, std::size_t row, std::string_view column) {
  INFO(column << " in row " << row);
  const std::optional<std::int64_t> v = apptest::csv_int(c.at(row, column));
  REQUIRE(v.has_value());
  return *v;
}

// Only a change of the effective release calls for a new prediction on an update.
std::map<std::int64_t, Time> lengths_of(const RunOut& r, double margin_m) {
  std::map<std::int64_t, Time> length;
  std::map<std::int64_t, Time> release;
  for (const EventCopy& e : r.events) {
    if (e.event == "JOB_REQUEST" || e.event == "JOB_UPDATE") {
      REQUIRE(e.job);
      REQUIRE(e.i1);
      INFO("job " << *e.job << " " << e.tag);
      const bool request = e.event == "JOB_REQUEST";
      const bool predict = request ? e.tag != "SEARCH" : release.at(*e.job) != *e.i1;
      REQUIRE(e.f2.has_value() == predict);
      release[*e.job] = *e.i1;
      if (predict) length[*e.job] = length_us(*e.f2, margin_m);
      else if (request) length[*e.job] = 1000;
      CHECK(e.f1 == static_cast<double>(length.at(*e.job)));
    } else if (e.event == "LOOK_START") {
      INFO("job " << *e.job);
      CHECK(e.f1 == std::optional<double>(static_cast<double>(length.at(*e.job))));
    }
  }
  return length;
}

}  // namespace

TEST_CASE("The event check follows a release edit through a later deadline edit", "[app][dwell_runs]") {
  // A track closes at 500 m/s from 130 980 m. Moving the release from 0 to 0.25 s puts it
  // 125 m closer. The deadline edit has no new prediction and must keep the shorter dwell.
  RunOut r;
  r.events = {
      {.event = "JOB_REQUEST", .tag = "TRACK", .job = 1, .i1 = 0, .i2 = 1000000, .f1 = 1500, .f2 = 130980},
      {.t_us = 200000, .event = "JOB_UPDATE", .job = 1, .i1 = 250000, .i2 = 1000000, .f1 = 1000, .f2 = 130855},
      {.t_us = 200000, .event = "JOB_UPDATE", .job = 1, .i1 = 250000, .i2 = 900000, .f1 = 1000},
      {.t_us = 300000, .event = "LOOK_START", .job = 1, .f1 = 1000},
  };
  const auto length = lengths_of(r, 5000.0);
  CHECK(length.at(1) == 1000);
}

TEST_CASE("Looks at three ranges: lengths, times, cost and occupancy of a run", "[app][dwell_runs]") {
  const RunOut r = apptest::run(Case{.set_list = {kL3}, .tag = "dwell_ranges", .scenario_file = three_ranges("dwell_ranges")});
  info_run(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  const std::map<std::int64_t, Time> length = lengths_of(r, 5000.0);
  constexpr Time t_end = 5'000'000;
  constexpr Time t_sw = 100;

  // At the equator the curvature radius a is 6 356 752.314 m. For ground distance s, the initial
  // slant range squared is 9000^2 + 4 a (a + 9000) sin^2(s / (2 a)). The three ranges are
  // 95 360.2, 160 361.8 and 242 862.4 m. The first prediction uses the nearest 90 m cue bin.
  const std::map<std::int64_t, double> cue_m{{1, 95400.0}, {2, 160380.0}, {3, 242820.0}};
  std::set<std::int64_t> cued;
  for (const EventCopy& e : r.events) {
    if (e.event != "JOB_REQUEST" || e.tag != "INIT" || e.t_us != 0) continue;
    REQUIRE(e.track);
    const double range = cue_m.at(*e.track);
    REQUIRE(e.f2);
    CHECK(std::abs(*e.f2 - range) < 1e-6);
    CHECK(e.f1 == static_cast<double>(length_us(range, 5000.0)));
    cued.insert(*e.track);
  }
  CHECK(cued.size() == 3);

  struct Look {
    Time first_us = 0;   // start of dwell 0
    Time dwell_us = 0;
    std::int64_t k = 0;
  };
  std::map<std::int64_t, Look> started;
  std::map<std::string, std::int64_t> busy_us;                          // antenna time by kind
  std::map<std::string, std::set<Time>> used;                           // dwell lengths by target
  std::map<std::string, std::int64_t> dwells, on_air_us;                // of each target
  const Csv looks = apptest::read_csv(r.run_dir / "looks.csv");
  for (std::size_t i = 0; i < looks.rows.size(); ++i) {
    const std::int64_t job = int_at(looks, i, "job_id");
    INFO("job " << job);
    const Time dwell = int_at(looks, i, "dwell_us");
    const std::int64_t k = int_at(looks, i, "k");
    CHECK(dwell == length.at(job));
    if (looks.at(i, "start_us").empty()) continue;
    const Time start = int_at(looks, i, "start_us");
    CHECK(int_at(looks, i, "end_us") - start == k * dwell + t_sw);
    started[job] = Look{start + t_sw, dwell, k};
    busy_us[looks.at(i, "task_kind")] += k * dwell + t_sw;
    if (const std::string& target = looks.at(i, "truth_target_id"); !target.empty()) {
      used[target].insert(dwell);
      dwells[target] += k;
      on_air_us[target] += k * dwell;
    }
  }
  CHECK(used == std::map<std::string, std::set<Time>>{{"0", {1000}}, {"1", {1500}}, {"2", {2000}}});

  // Dwell i starts i dwell lengths after the first one and lasts one length.
  std::size_t n_dwells = 0;
  const Csv d = apptest::read_csv(r.run_dir / "dwells.csv");
  for (std::size_t i = 0; i < d.rows.size(); ++i) {
    if (const std::string& row = d.at(i, "row"); row != "" && row != "0") continue;
    const Look& look = started.at(int_at(d, i, "job_id"));
    INFO("job " << d.at(i, "job_id") << ", dwell " << d.at(i, "idx"));
    CHECK(int_at(d, i, "look_start_us") == look.first_us);
    CHECK(int_at(d, i, "start_us") == look.first_us + int_at(d, i, "idx") * look.dwell_us);
    CHECK(int_at(d, i, "end_us") == int_at(d, i, "start_us") + look.dwell_us);
    ++n_dwells;
  }
  CHECK(n_dwells > 0);
  // The time tag of an integrated look is the mean of its dwell starts.
  const Csv det = apptest::read_csv(r.run_dir / "detections.csv");
  CHECK(!det.rows.empty());
  for (std::size_t i = 0; i < det.rows.size(); ++i) {
    const Look& look = started.at(int_at(det, i, "job_id"));
    INFO("job " << det.at(i, "job_id"));
    CHECK(int_at(det, i, "t_meas_us") == look.first_us + (look.k - 1) * look.dwell_us / 2);
  }

  // Occupancy counts the switch (EQ-11-031), radar time and energy of a target do not (EQ-11-034).
  const auto share = [&busy_us](std::initializer_list<const char*> kinds) {
    std::int64_t us = 0;
    for (const char* k : kinds) us += busy_us[k];
    return static_cast<double>(us) / static_cast<double>(t_end);
  };
  CHECK_THAT(apptest::summary_value(r.run_dir, 36).value(), WithinRel(share({"TRACK"}), 1e-12));
  CHECK_THAT(apptest::summary_value(r.run_dir, 37).value(), WithinRel(share({"INIT", "CONFIRM"}), 1e-12));
  CHECK_THAT(apptest::summary_value(r.run_dir, 38).value(), WithinRel(share({"SEARCH"}), 1e-12));
  const Csv targets = apptest::read_csv(r.run_dir / "targets.csv");
  REQUIRE(targets.rows.size() == 3);
  for (std::size_t i = 0; i < 3; ++i) {
    const std::string& id = targets.at(i, "target_id");
    INFO("target " << id);
    CHECK_THAT(apptest::csv_real(targets.at(i, "radar_time_s")).value(),
               WithinRel(static_cast<double>(on_air_us.at(id)) / 1e6, 1e-12));
    CHECK_THAT(apptest::csv_real(targets.at(i, "energy_j")).value(),
               WithinRel(93.6 * static_cast<double>(dwells.at(id)), 1e-12));
  }
}

TEST_CASE("A straight flight sets the dwell at the predicted release even when search delays the look",
          "[app][dwell_runs]") {
  // The 1 ms limit is 299 792 458 (0.001 - 0.0000936) / 2 - 5000 = 130 865.94 m.
  // The site and aircraft are at the same height on flat ground, so R(t) = y - 450 t. At y = 130 880 m
  // the cue rounds to 130 860 m. Using truth for the first look would give 1.5 ms instead of 1 ms.
  // Each 0.2 s between fixes moves the aircraft exactly one 90 m bin. After eight fixes the first
  // TRACK request comes just after 1.4 s, for release at 3.4 s. Search delays the start to 5.4 s.
  // For y = 131 940 m the three ranges are about 131 310, 130 410 and 129 510 m. Pricing at
  // request gives too long a dwell. For y = 132 840 m they are 132 210, 131 310 and 130 410 m.
  // Pricing at start, omitting the 5 km margin or dropping the 93.6 us pulse length would each
  // give too short a dwell.
  for (const double y : {130880.0, 131940.0, 132840.0}) {
    CAPTURE(y);
    const fs::path file = scenario_file("dwell_release", R"([meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TEST-RELEASE"
title = "An approaching aircraft crosses a dwell boundary"
purpose = "EXPERIMENT"

[run]
master_seed = 1101
end_us = 5_450_000

[models]
MDL-GEO-EARTH-v1 = "FLAT"
MDL-GEO-LOS-v1 = "NONE"
MDL-RAD-RANGE-v1 = "ABS-GRID"
MDL-TRK-IMM-v1 = "CV"
MDL-RRM-SEARCH-v1 = "RESERVED"

[site]
height_m = 9000.0

[radar]
min_set_interval_us = 200_000

[tracker.imm]
single_cv_sigma_mps2 = 1.0

[search]
phase_us = 3_000_000
block_us = 2_400_000
block_period_us = 10_000_000

[alg.edf.aircraft]
band_edges_m = [0.0]
period_us = [2_000_000]
k = [1]
)" + straight_target("inbound", 100.0, 0.0, y, 180.0, 450.0));
    std::optional<sim::Vec<6>> fix;
    Case c{.set_list = {kL3}, .tag = "dwell_release", .scenario_file = file};
    c.at_step = [&fix](sim::core::StepKind, Time t, std::int64_t, const sim::core::EngineReadView& view) {
      if (!fix && t >= 1400000) {
        const sim::TrackView* v = view.track(1);
        if (v && v->t_last_update_us == 1400000) fix = v->x_upd;
      }
      return sim::core::Control::CONTINUE;
    };
    const RunOut r = apptest::run(c);
    info_run(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    const EventCopy* init = r.first("JOB_REQUEST");
    REQUIRE(init);
    REQUIRE(init->tag == "INIT");
    const double cue_m = 90.0 * std::round(y / 90.0);
    REQUIRE(init->f2);
    CHECK(std::abs(*init->f2 - cue_m) < 1e-6);
    CHECK(init->f1 == static_cast<double>(length_us(cue_m, 5000.0)));

    const auto track = std::find_if(r.events.begin(), r.events.end(), [](const EventCopy& e) {
      return e.event == "JOB_REQUEST" && e.tag == "TRACK";
    });
    REQUIRE(track != r.events.end());
    REQUIRE(track->t_us > 1400000);
    REQUIRE(track->t_us <= 1402000);
    REQUIRE(track->i1 == 3400000);
    // Allow half a range bin for the fit. Each crossing leaves over 440 m to the boundary at release.
    const double release_m = y - 450.0 * 3.4;
    REQUIRE(track->f2);
    CHECK(std::abs(*track->f2 - release_m) < 45.0);
    const Time dwell = length_us(release_m, 5000.0);
    CHECK(track->f1 == static_cast<double>(dwell));
    // The recorded prediction must also follow the fitted velocity exactly, even when the true
    // range is in the same band. The interval from the last fix to release is 2 s.
    REQUIRE(fix);
    const auto& x = fix->v;
    const double predicted_m = std::hypot(x[0] + 2 * x[3], x[1] + 2 * x[4], x[2] + 2 * x[5]);
    CHECK(std::abs(*track->f2 - predicted_m) < 1e-6);
    const auto start = std::find_if(track, r.events.end(), [track](const EventCopy& e) {
      return e.event == "LOOK_START" && e.job == track->job;
    });
    REQUIRE(start != r.events.end());
    CHECK(start->t_us == 5400000);
    CHECK(start->f1 == static_cast<double>(dwell));
  }
}

TEST_CASE("A target beyond the window of its look returns no echo and has the reason RANGE_WINDOW", "[app][dwell_runs]") {
  const RunOut r = apptest::run(Case{.set_list = {kL3}, .tag = "dwell_cross", .scenario_file = window_crossing("dwell_cross")});
  info_run(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  const std::map<std::int64_t, Time> length = lengths_of(r, 0.0);
  const Csv d = apptest::read_csv(r.run_dir / "dwells.csv");
  std::size_t beyond = 0;
  std::set<Time> used;
  for (std::size_t i = 0; i < d.rows.size(); ++i) {
    const Time dwell = length.at(int_at(d, i, "job_id"));
    const double range = apptest::csv_real(d.at(i, "truth_range_m")).value();
    INFO("job " << d.at(i, "job_id") << ", dwell of " << dwell << " us, range " << range);
    used.insert(dwell);
    REQUIRE(range < window_m(2000));   // inside the coverage of the run, which has the window of the longest dwell
    if (range > window_m(dwell)) {
      ++beyond;
      CHECK(d.at(i, "truth_in_gate") == "0");
      CHECK(d.at(i, "truth_gate_reason") == "RANGE_WINDOW");
      CHECK(int_at(d, i, "n_det") == 0);
    } else {
      CHECK(d.at(i, "truth_gate_reason") != "RANGE_WINDOW");
    }
  }
  CHECK(beyond > 0);
  CHECK(used == std::set<Time>{1000, 1500});
}

TEST_CASE("One length of all dwells: BLAIR, and BY-RANGE with equal limits, give one result", "[app][dwell_runs]") {
  const fs::path file = window_crossing("dwell_equal");
  const auto hash = [&file](const char* tag, std::vector<std::string> set_list) {
    const RunOut r = apptest::run(Case{.set_list = std::move(set_list), .tag = tag, .observe = false, .scenario_file = file});
    info_run(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    return r.result_hash();
  };
  const std::string blair = hash("dwell_equal_a", {kBlair});
  CHECK(hash("dwell_equal_b", {"radar.dwell_max_us=1000"}) == blair);
  CHECK(hash("dwell_equal_c", {}) != blair);
}

namespace {

void check_archived_arc(int km, Time dwell_us, std::string_view expected_hash) {
  const fs::path file = scenario_file("dwell_one", R"([meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-ARC-SINGLE"
title = "Single aircraft on a constant-range arc at )" + std::to_string(km) + R"( km"
purpose = "EXPERIMENT"

[run]
master_seed = 1101
end_us = 2_000_000

[models]
MDL-RAD-DWELL-v1 = "BLAIR"
MDL-RRM-SEARCH-v1 = "NONE"

[radar]
dwell_time_us = )" + std::to_string(dwell_us) + R"(

[track_class.aircraft]
dwells = 2

[alg.edf.aircraft]
band_edges_m = [0.0]
period_us = [1_000_000]
k = [2]

[[target]]
name = "t1"
kind = "AIRCRAFT-ARC"
spawn_us = 0
rcs_mean_m2 = 10.0
arc.slant_range_m = )" + std::to_string(km) + R"(_000.0
arc.alt_m = 5000.0
arc.speed_mps = 280.0
arc.center_bearing_deg = 0.0
arc.direction = "CW"
arc.turns = []
cue_pd = 0.9
)");
  const RunOut r = apptest::run(Case{.tag = "dwell_one", .observe = false, .scenario_file = file});
  info_run(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  CHECK(r.result_hash() == expected_hash);

  // Both kinds of resolved file in format 1.0 omit the dwell selection.
  const std::string line = "MDL-RAD-DWELL-v1 = \"BLAIR\"\n";
  for (const char* name : {"config.resolved.toml", "scenario.resolved.toml"}) {
    INFO(name);
    std::string text = apptest::read_text(r.run_dir / name);
    REQUIRE(text.find(line) != std::string::npos);
    text.erase(text.find(line), line.size());
    const fs::path archived = scenario_file("dwell_again", text);
    const RunOut again = apptest::run(Case{.tag = "dwell_again", .observe = false, .scenario_file = archived});
    info_run(again);
    REQUIRE(again.result.status == sim::log::RunStatus::OK);
    CHECK(again.result_hash() == expected_hash);
    CHECK(apptest::read_text(again.run_dir / "config.resolved.toml").find(line) != std::string::npos);
    if (dwell_us == 1000) {
      const RunOut by_range = apptest::run(Case{.set_list = {"models.MDL-RAD-DWELL-v1=\"BY-RANGE\""},
                                                .tag = "dwell_override", .observe = false, .scenario_file = archived});
      info_run(by_range);
      REQUIRE(by_range.result.status == sim::log::RunStatus::OK);
      CHECK(by_range.result_hash() != expected_hash);
    }
  }
}

}  // namespace

TEST_CASE("A run with one dwell length of 1.2 ms keeps its result hash, also from a file without a selection",
          "[app][dwell_runs]") {
  check_archived_arc(150, 1200, "bbe0d122d3bca9ddf8989270ee2fc16b19cfb7bf43cf8a96e183b99f7a990f91");
}

TEST_CASE("A resolved file without a selection keeps the 1 ms result at 133 km unless BY-RANGE is selected",
          "[app][dwell_runs]") {
  // A 1 ms window reaches 135.866 km. The echo at 133 km fits, but the 5 km margin takes the
  // predicted range outside that window, so BY-RANGE must give a different result.
  check_archived_arc(133, 1000, "6f326a377e8169b8ab1188d30cbfe7d84d145f70e198e4266bbcf5adc855cdca");
}

TEST_CASE("The end of a run and looks of 2 ms dwells", "[app][dwell_runs]") {
  const fs::path file = three_ranges("dwell_end");
  const RunOut whole = apptest::run(Case{.set_list = {kL3}, .tag = "dwell_end_whole", .scenario_file = file});
  info_run(whole);
  REQUIRE(whole.result.status == sim::log::RunStatus::OK);
  // The second TRACK look of the far target: two dwells of 2 ms after the switch of 100 us, 4 100 us in all.
  const Csv looks = apptest::read_csv(whole.run_dir / "looks.csv");
  std::vector<std::size_t> far;
  for (std::size_t i = 0; i < looks.rows.size(); ++i) {
    if (looks.at(i, "task_kind") == "TRACK" && looks.at(i, "truth_target_id") == "2" && !looks.at(i, "start_us").empty())
      far.push_back(i);
  }
  REQUIRE(far.size() > 1);
  const std::string job = looks.at(far[1], "job_id");
  const Time start = int_at(looks, far[1], "start_us");
  REQUIRE(int_at(looks, far[1], "end_us") == start + 4100);

  // The host starts a look that ends at the end of the run, and no look that would end 1 us later.
  for (const Time t_end : {start + 4100, start + 4099}) {
    INFO("run.end_us = " << t_end);
    const RunOut r = apptest::run(Case{.set_list = {kL3, "run.end_us=" + std::to_string(t_end)}, .tag = "dwell_end_cut",
                                       .scenario_file = file});
    info_run(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    const std::map<std::int64_t, Time> length = lengths_of(r, 5000.0);
    const Csv c = apptest::read_csv(r.run_dir / "looks.csv");
    bool found = false;
    std::set<Time> unstarted;
    for (std::size_t i = 0; i < c.rows.size(); ++i) {
      CHECK(int_at(c, i, "dwell_us") == length.at(int_at(c, i, "job_id")));
      if (c.at(i, "start_us").empty() && c.at(i, "task_kind") == "TRACK") unstarted.insert(int_at(c, i, "dwell_us"));
      if (c.at(i, "job_id") != job) continue;
      found = true;
      CHECK(int_at(c, i, "dwell_us") == 2000);
      if (t_end == start + 4100) {
        CHECK(int_at(c, i, "end_us") == t_end);
      } else {
        CHECK(c.at(i, "start_us").empty());
        CHECK(c.at(i, "job_state") == "RELEASED");
      }
    }
    CHECK(found);
    CHECK(unstarted.contains(1000));
    CHECK(unstarted.contains(1500));
  }

  // A run stopped inside the look: the record of its start has the length, looks.csv has no row of it.
  const RunOut stopped =
      apptest::run(Case{.set_list = {kL3}, .tag = "dwell_end_stop", .stop_at_us = start + 1, .scenario_file = file});
  REQUIRE(stopped.result.status == sim::log::RunStatus::ABORT_USER);
  std::optional<double> started_with;
  for (const EventCopy& e : stopped.events)
    if (e.event == "LOOK_START" && std::to_string(*e.job) == job) started_with = e.f1;
  CHECK(started_with == std::optional<double>(2000.0));
}
