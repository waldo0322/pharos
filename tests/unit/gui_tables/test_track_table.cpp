// SPDX-License-Identifier: MIT
// TRACKS model (CH13 13.2.8): column table, live sources, display columns, exact copy, sort with the TrackId tie rule,
// filters, ended rows, and the 13.3b.7 refresh rule.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "gui/display/number_text.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/tables/track_table.hpp"
#include "unit/gui_tables/table_fixtures.hpp"

using namespace sim::gui;
using namespace sim::gui::tables;
using sim::TrackStatus;
using Catch::Matchers::WithinRel;

namespace {

constexpr sim::Time kT = 5'000'000;  // t_disp

// The scene of most cases below: five live tracks in every status, two ended tracks, evaluator rows, one late job.
struct Scene {
  tt::Fixture f;
  Scene() {
    f.add_track(1, TrackStatus::CONFIRMED, InitPhase::NONE, 0, {10'000.0, 20'000.0, 3'000.0}, {100.0, -50.0, 0.0});
    TrackRow& t1 = f.tracks.front();
    f.rs.t_sw_us = 200;
    f.rs.t_d_us = 1'500;
    t1.has_pending = true;
    t1.pending = PendingRow{5'200'000, 5'500'000, 2};
    t1.p_exist = 0.1;  // the snapshot value is not the screen source: the last own look is (13.2.8)
    f.add_track(2, TrackStatus::CONFIRMED, InitPhase::NONE, 2, {0.0, 50'000.0, 0.0}, {0.0, 0.0, 0.0}, "fighter");
    f.add_track(3, TrackStatus::INIT, InitPhase::CONFIRMING, 0, {30'000.0, 0.0, 0.0}, {0.0, 0.0, 0.0});
    f.add_track(4, TrackStatus::INIT, InitPhase::ACQUIRE, 0, {tt::kNaN, tt::kNaN, tt::kNaN}, {tt::kNaN, tt::kNaN, tt::kNaN});
    f.add_track(5, TrackStatus::INIT, InitPhase::NONE, 1, {30'000.0, 0.0, 0.0}, {0.0, 0.0, 0.0});
    f.add_look({.track = 1, .start_us = 3'000'000, .end_us = 3'002'000, .rel_deadline_us = 900'000, .p_exist = 0.5});
    f.add_look({.track = 1, .start_us = 4'000'000, .end_us = 4'002'000, .rel_deadline_us = 1'000'000, .nis = 3.0,
                .p_exist = 0.99996, .pd_hat = 0.85, .truth_target = 7, .aim_b_bw = 0.123, .aim_e_bw = -0.0456,
                .accel = 12.345});
    f.add_look({.track = 1, .start_us = 6'000'000, .end_us = 6'002'000, .p_exist = 0.2});  // after t_disp (replay)
    f.add_look({.track = 6, .start_us = 2'000'000, .end_us = 2'002'000, .x = {0.0, 10'000.0, 0.0},
                .v = {3.0, 4.0, 0.0}, .nis = 4.5, .p_exist = 0.3, .cons_miss = 3, .truth_target = 11, .f1_lost = true});
    f.add_ended(6, 4'500'000, "TRACK_DELETE", "EXISTENCE");
    f.add_ended(8, 4'600'000, "COVERAGE_EXIT", "FOV_ANGLE");
    f.add_eval(1, 7, false, -1);
    f.add_eval(2, 9, true, 12'000'000);
    f.add_unstarted(2, 40, 3'000'000, 4'000'000);  // deadline before t_disp: late
    f.add_unstarted(3, 41, 4'800'000, 5'800'000);
    f.add_unstarted(1, 39, 5'200'000, 5'500'000, 3'200);  // the pending job of track 1: switching and two dwells
  }
  std::vector<TrackTableRow> rows(bool truth, sim::Time t = kT) {
    look.update(f.stores[Ring::LOOK], f.stores.strings);
    const ViewModel vm = f.view(t, truth);
    return build_track_rows(TrackBuildInput{vm, look, classes});
  }
  LookIndex look;
  std::vector<std::string> classes{"", "aircraft", "fighter", "aircraft", "aircraft", "aircraft", "aircraft"};
};

const TrackTableRow& by_id(const std::vector<TrackTableRow>& rows, sim::TrackId id) {
  const auto it = std::find_if(rows.begin(), rows.end(), [id](const TrackTableRow& r) { return r.id == id; });
  REQUIRE(it != rows.end());
  return *it;
}

std::vector<sim::TrackId> sorted_ids(const std::vector<TrackTableRow>& rows, TrackCol c, bool desc) {
  std::vector<std::size_t> order(rows.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  sort_track_order(order, rows, c, desc);
  std::vector<sim::TrackId> ids;
  for (std::size_t i : order) ids.push_back(rows[i].id);
  return ids;
}

}  // namespace

TEST_CASE("column table: 18 spec rows, 21 columns, 14 operator and 4 analyst rows, 4 display columns", "[gui_tables][tracks]") {
  const auto& cols = track_columns();
  REQUIRE(cols.size() == kTrackColCount);
  std::vector<int> rows;
  int display = 0;
  std::vector<int> analyst_rows;
  for (std::size_t i = 0; i < cols.size(); ++i) {
    CHECK(static_cast<std::size_t>(cols[i].col) == i);
    CHECK(is_string_key(cols[i].label_key));
    rows.push_back(cols[i].spec_row);
    if (cols[i].display_only) ++display;
    if (cols[i].analyst) analyst_rows.push_back(cols[i].spec_row);
  }
  CHECK(std::is_sorted(rows.begin(), rows.end()));
  rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
  CHECK(rows.size() == 18);
  analyst_rows.erase(std::unique(analyst_rows.begin(), analyst_rows.end()), analyst_rows.end());
  CHECK(analyst_rows == std::vector<int>{15, 16, 17, 18});
  CHECK(display == 5);  // range, B, E, speed, slack (rows 4, 5, 6 and the slack half of row 12)
  CHECK(track_column(TrackCol::RANGE).display_only);
  CHECK(track_column(TrackCol::SLACK).display_only);
  CHECK_FALSE(track_column(TrackCol::NEXT_DEADLINE).display_only);
  CHECK(track_column(TrackCol::RANGE).unit == "km");
  CHECK(track_column(TrackCol::LAST_LOOK).unit == "s");
  CHECK(track_column(TrackCol::SLACK).unit == "s");
  CHECK(track_column(TrackCol::REL_DEADLINE).unit == "s");
  CHECK(track_column(TrackCol::ACCEL).unit == "m/s\xC2\xB2");
}

TEST_CASE("status tokens of the 13.2.8 status column", "[gui_tables][tracks]") {
  Scene s;
  const auto rows = s.rows(false);
  CHECK(by_id(rows, 1).status == "CONFIRMED");
  CHECK(by_id(rows, 2).status == "COAST");
  CHECK(by_id(rows, 3).status == "INIT-CONFIRMING");
  CHECK(by_id(rows, 4).status == "INIT-ACQUIRE");
  CHECK(by_id(rows, 5).status == "INIT-ACQUIRE");  // INIT without a phase (replay before its first posterior row)
  CHECK(by_id(rows, 6).status == "EXISTENCE");     // TRACK_DELETE: the reason is the end reason
  CHECK(by_id(rows, 8).status == "COVERAGE_EXIT"); // COVERAGE_EXIT is the end reason itself
  CHECK(by_id(rows, 6).ended);
  CHECK_FALSE(by_id(rows, 1).ended);
  CHECK(rows.size() == 7);
}

TEST_CASE("display columns: geo::enu_to_rbe of x_upd, |v|, marked display, copied with the EQ ID", "[gui_tables][tracks]") {
  Scene s;
  const auto rows = s.rows(false);
  const TrackTableRow& r = by_id(rows, 1);
  REQUIRE(r.rbe.has_value());
  const double range = std::sqrt(10'000.0 * 10'000.0 + 20'000.0 * 20'000.0 + 3'000.0 * 3'000.0);
  CHECK_THAT(r.rbe->range_m, WithinRel(range, 1e-15));
  CHECK_THAT(r.rbe->b_rad, WithinRel(std::atan2(10'000.0, 20'000.0), 1e-15));  // alpha_f = 0
  CHECK_THAT(r.rbe->e_rad, WithinRel(std::atan2(3'000.0, std::hypot(10'000.0, 20'000.0)), 1e-15));
  CHECK(track_cell_text(r, TrackCol::RANGE) == "22.561");
  CHECK(track_cell_text(r, TrackCol::BEARING) == "26.565");
  CHECK(track_cell_text(r, TrackCol::ELEVATION) == "7.641");
  CHECK(track_cell_text(r, TrackCol::SPEED) == "111.8");
  const StringTable& st = s.f.stores.strings;
  CHECK(track_cell_copy(r, TrackCol::RANGE, st).text == display::shortest_text(r.rbe->range_m) + "\tEQ-04-009");
  CHECK(track_cell_copy(r, TrackCol::BEARING, st).text == display::shortest_text(r.rbe->b_rad) + "\tEQ-04-009");
  CHECK(track_cell_copy(r, TrackCol::SPEED, st).text == display::shortest_text(std::hypot(100.0, -50.0, 0.0)) + "\t13.2.8");
  // A replay ACQUIRE track has no posterior: the display cells stay empty.
  const TrackTableRow& acq = by_id(rows, 4);
  CHECK(track_cell_text(acq, TrackCol::RANGE).empty());
  CHECK(track_cell_text(acq, TrackCol::SPEED).empty());
  CHECK(track_cell_copy(acq, TrackCol::RANGE, st).text.empty());
}

TEST_CASE("p_exist, P_D, policy relative deadline come from the last own look at t_disp", "[gui_tables][tracks]") {
  Scene s;
  const StringTable& st = s.f.stores.strings;
  {
    const auto rows = s.rows(false);
    const TrackTableRow& r = by_id(rows, 1);
    CHECK(track_cell_text(r, TrackCol::P_EXIST) == "> 0.9999");  // Last recorded observation.
    CHECK(track_cell_copy(r, TrackCol::P_EXIST, st).text == "0.99996");
    CHECK(track_cell_text(r, TrackCol::PD_HAT) == "0.8500");
    CHECK(track_cell_text(r, TrackCol::REL_DEADLINE) == "1.000");
    CHECK(track_cell_copy(r, TrackCol::REL_DEADLINE, st).text == "1000000");
  }
  {  // a replay clock before the second look: the first look
    const auto rows = s.rows(false, 3'500'000);
    const TrackTableRow& r = by_id(rows, 1);
    CHECK(track_cell_text(r, TrackCol::P_EXIST) == "0.5000");
    CHECK(track_cell_text(r, TrackCol::PD_HAT).empty());  // that row has no pd_hat_used: empty, never 0
    CHECK(track_cell_text(r, TrackCol::REL_DEADLINE) == "0.900");
  }
  const auto rows = s.rows(false);
  const TrackTableRow& coast = by_id(rows, 2);  // no look rows
  CHECK(track_cell_text(coast, TrackCol::P_EXIST).empty());
  CHECK(track_cell_copy(coast, TrackCol::P_EXIST, st).text.empty());
  CHECK(track_cell_copy(coast, TrackCol::P_EXIST, st).copyable);
}

TEST_CASE("snapshot columns: misses, looks/hits, last look, next deadline, slack, NIS", "[gui_tables][tracks]") {
  Scene s;
  const auto rows = s.rows(false);
  const StringTable& st = s.f.stores.strings;
  const TrackTableRow& r = by_id(rows, 1);
  CHECK(track_cell_text(r, TrackCol::ID) == "1");
  CHECK(track_cell_text(r, TrackCol::CLASS) == "Aircraft");
  CHECK(track_cell_text(r, TrackCol::MISSES) == "0");
  CHECK(track_cell_text(r, TrackCol::LOOKS_HITS) == "10 of 11");
  CHECK(track_cell_text(r, TrackCol::LAST_LOOK) == "1.000");
  CHECK(track_cell_copy(r, TrackCol::LAST_LOOK, st).text == "1000000");
  CHECK(track_cell_text(r, TrackCol::NEXT_DEADLINE) == "5.500");
  CHECK(track_cell_copy(r, TrackCol::NEXT_DEADLINE, st).text == "5500000");
  CHECK(track_cell_text(r, TrackCol::SLACK) == "0.497");  // deadline - now - switching - two dwells, ms
  CHECK(track_cell_copy(r, TrackCol::SLACK, st).text == "496800\t13.2.8");
  CHECK(track_cell_text(r, TrackCol::NIS) == "1.25");
  CHECK(track_cell_copy(r, TrackCol::NIS, st).text == "1.25");
  CHECK(track_cell_text(by_id(rows, 2), TrackCol::CLASS) == "fighter");
  CHECK(track_cell_text(by_id(rows, 2), TrackCol::NEXT_DEADLINE).empty());  // no pending TRACK job
  CHECK(track_cell_text(by_id(rows, 2), TrackCol::SLACK).empty());
  // Slack after the deadline is negative; the negative-zero rule never applies to an integer.
  const auto later = s.rows(false, 5'612'345);
  CHECK(track_cell_text(by_id(later, 1), TrackCol::SLACK) == "−0.116");
}

TEST_CASE("slack uses the remaining beam time and reports missing costs", "[gui_tables][tracks]") {
  Scene scene;
  scene.f.tracks.front().has_pending = false;
  scene.f.beam.has_running = true;
  auto& job = scene.f.beam.running.job;
  job.track = 1;
  job.start_us = kT - 400;
  job.end_us = kT + 800;
  job.deadline_us = kT + 600;
  CHECK(by_id(scene.rows(false), 1).slack_us == -200);
  CHECK(by_id(scene.rows(false, kT + 300), 1).slack_us == -200);
  scene.f.tracks.front().has_pending = true;
  CHECK(by_id(scene.rows(false), 1).slack_us == 496'800);
  scene.f.unstarted.front().exec_us = 0;
  CHECK_FALSE(by_id(scene.rows(false), 1).slack_us.has_value());
}

TEST_CASE("Slack uses the pending job while another job is running for the same track", "[gui_tables][tracks]") {
  Scene s;
  s.f.beam.has_running = true;
  auto& job = s.f.beam.running.job;
  job.track = 1;
  job.deadline_us = 30'150'200;
  job.end_us = 30'151'000;
  s.f.tracks.front().pending.deadline_us = 32'125'680;
  s.f.unstarted.front().deadline_us = 32'125'680;
  s.f.unstarted.front().exec_us = 2'000;
  const auto rows = s.rows(false, 30'150'000);
  REQUIRE(by_id(rows,1).slack_us == 1'973'680);
  CHECK(track_cell_text(by_id(rows,1),TrackCol::SLACK) == "1.974");
  s.f.unstarted.front().exec_us = 0;
  CHECK_FALSE(by_id(s.rows(false,30'150'000),1).slack_us);
}

TEST_CASE("Slack and policy deadline shorter than a millisecond keep their microseconds", "[gui_tables][tracks]") {
  Scene s;
  TrackRow& track = s.f.tracks.front();
  JobRow& job = s.f.unstarted.front();
  REQUIRE(job.track == 1);
  const auto slack = [&](sim::Time left_us) {
    track.pending.deadline_us = job.deadline_us = kT + job.exec_us + left_us;
    const auto rows = s.rows(false);
    REQUIRE(by_id(rows, 1).slack_us == left_us);
    return track_cell_text(by_id(rows, 1), TrackCol::SLACK);
  };
  CHECK(slack(400) == "0.0004");
  CHECK(slack(-400) == "−0.0004");
  CHECK(slack(999) == "0.000999");
  CHECK(slack(0) == "0.000");
  CHECK(slack(4'800) == "0.005");
  s.f.add_look({.track = 1, .start_us = 7'000'000, .end_us = 7'002'000, .rel_deadline_us = 250});
  CHECK(track_cell_text(by_id(s.rows(false, 8'000'000), 1), TrackCol::REL_DEADLINE) == "0.00025");
}

TEST_CASE("Slack counts the dwells of each waiting look with their own length", "[gui_tables][tracks]") {
  tt::Fixture f;
  f.rs.t_sw_us = 100;
  f.rs.t_d_us = 1'000;
  // Two dwells of 1.0, 1.5 and 2.0 ms after a beam switch of 0.1 ms.
  const sim::Time exec[]{2'100, 3'100, 4'100};
  for (sim::TrackId id = 1; id <= 3; ++id) {
    TrackRow& t = f.add_track(id, TrackStatus::CONFIRMED, InitPhase::NONE, 0, {0.0, 50'000.0, 0.0}, {0.0, 0.0, 0.0});
    t.has_pending = true;
    t.pending = PendingRow{kT, kT + 500'000, 2};
    f.add_unstarted(id, static_cast<std::uint64_t>(50 + id), kT, kT + 500'000, exec[id - 1]);
  }
  const ViewModel vm = f.view(kT, false);
  const LookIndex look;
  const auto rows = build_track_rows(TrackBuildInput{vm, look, {}});
  CHECK(by_id(rows, 1).slack_us == 497'900);
  CHECK(by_id(rows, 2).slack_us == 496'900);
  CHECK(by_id(rows, 3).slack_us == 495'900);
}

TEST_CASE("analyst columns: filled only with truth shown (13.3.2)", "[gui_tables][tracks]") {
  Scene s;
  const StringTable& st = s.f.stores.strings;
  const auto op = s.rows(false);
  for (const TrackTableRow& r : op) {
    for (TrackCol c : {TrackCol::TARGET, TrackCol::F1, TrackCol::AIM_B, TrackCol::AIM_E, TrackCol::ACCEL}) {
      CHECK(track_cell_text(r, c).empty());
      CHECK(track_cell_copy(r, c, st).text.empty());
    }
  }
  const auto an = s.rows(true);
  const TrackTableRow& r1 = by_id(an, 1);
  CHECK(track_cell_text(r1, TrackCol::TARGET) == "7");
  CHECK(track_cell_text(r1, TrackCol::F1) == "OK");
  CHECK(track_cell_text(r1, TrackCol::AIM_B) == "0.123");
  CHECK(track_cell_text(r1, TrackCol::AIM_E) == "-0.046");
  CHECK(track_cell_copy(r1, TrackCol::AIM_E, st).text == "-0.0456");
  CHECK(track_cell_text(r1, TrackCol::ACCEL) == "12.35");  // binary64 12.345 is 12.3450000000000006...
  const TrackTableRow& r2 = by_id(an, 2);
  CHECK(track_cell_text(r2, TrackCol::TARGET) == "9");
  CHECK(track_cell_text(r2, TrackCol::F1) == "LOST 12.000000 s");
  CHECK(track_cell_copy(r2, TrackCol::F1, st).text == "LOST 12000000");
  const TrackTableRow& r6 = by_id(an, 6);  // ended: the replay sources of the last look
  CHECK(track_cell_text(r6, TrackCol::TARGET) == "11");
  CHECK(track_cell_text(r6, TrackCol::F1) == "LOST");
}

TEST_CASE("replay ended rows: the F1 state and time the track had at its end (ended_eval)", "[gui_tables][tracks]") {
  // Track 8 ended after the evaluator had decided F1 for the target it was primary of, before any look row carried
  // the decision; track 6's last look carries f1_lost = 1 of its bound target, whose primary it was not.
  Scene s;
  const StringTable& st = s.f.stores.strings;
  s.f.add_ended_eval(6, 11, false, -1);
  s.f.add_ended_eval(8, 12, true, 4'400'000);
  const auto an = s.rows(true);
  CHECK(track_cell_text(by_id(an, 8), TrackCol::F1) == "LOST 4.400000 s");
  CHECK(track_cell_copy(by_id(an, 8), TrackCol::F1, st).text == "LOST 4400000");
  CHECK(track_cell_text(by_id(an, 6), TrackCol::F1) == "OK");
  CHECK(track_cell_text(by_id(an, 6), TrackCol::TARGET) == "11");
  for (const TrackTableRow& r : s.rows(false)) CHECK(track_cell_text(r, TrackCol::F1).empty());   // analyst only
}

TEST_CASE("ended rows keep their last own-look columns and their class", "[gui_tables][tracks]") {
  Scene s;
  const auto rows = s.rows(false);
  const TrackTableRow& r = by_id(rows, 6);
  CHECK(r.ended);
  CHECK(r.glyph == display::TrackGlyph::ENDED);
  CHECK(track_cell_text(r, TrackCol::CLASS) == "Aircraft");
  CHECK(track_cell_text(r, TrackCol::RANGE) == "10.000");
  CHECK(track_cell_text(r, TrackCol::BEARING) == "0.000");
  CHECK(track_cell_text(r, TrackCol::SPEED) == "5.0");
  CHECK(track_cell_text(r, TrackCol::P_EXIST) == "0.3000");
  CHECK(track_cell_text(r, TrackCol::MISSES) == "3");
  CHECK(track_cell_text(r, TrackCol::LAST_LOOK) == "2.000");
  CHECK(track_cell_text(r, TrackCol::NIS) == "4.50");
  CHECK(track_cell_text(r, TrackCol::LOOKS_HITS).empty());
  const TrackTableRow& r8 = by_id(rows, 8);  // no look row, no class seen
  CHECK(track_cell_text(r8, TrackCol::RANGE).empty());
  CHECK(track_cell_text(r8, TrackCol::CLASS).empty());
}

TEST_CASE("sort: any column, both directions, ties in TrackId order, empty cells last", "[gui_tables][tracks]") {
  Scene s;
  const auto rows = s.rows(true);
  using V = std::vector<sim::TrackId>;
  CHECK(sorted_ids(rows, TrackCol::ID, false) == V{1, 2, 3, 4, 5, 6, 8});
  CHECK(sorted_ids(rows, TrackCol::ID, true) == V{8, 6, 5, 4, 3, 2, 1});
  // Ranges: 6 = 10 km, 1 = 22.6 km, 3 = 5 = 30 km (tie), 2 = 50 km; 4 and 8 have none.
  CHECK(sorted_ids(rows, TrackCol::RANGE, false) == V{6, 1, 3, 5, 2, 4, 8});
  CHECK(sorted_ids(rows, TrackCol::RANGE, true) == V{2, 3, 5, 1, 6, 4, 8});
  // Status order of 13.2.8: INIT-ACQUIRE, INIT-CONFIRMING, CONFIRMED, COAST, ended by reason token.
  CHECK(sorted_ids(rows, TrackCol::STATUS, false) == V{4, 5, 3, 1, 2, 8, 6});
  CHECK(sorted_ids(rows, TrackCol::STATUS, true) == V{6, 8, 2, 1, 3, 4, 5});
  CHECK(sorted_ids(rows, TrackCol::CLASS, false) == V{1, 3, 4, 5, 6, 2, 8});
  CHECK(sorted_ids(rows, TrackCol::MISSES, true) == V{6, 2, 5, 1, 3, 4, 8});
  CHECK(sorted_ids(rows, TrackCol::P_EXIST, false) == V{6, 1, 2, 3, 4, 5, 8});
  CHECK(sorted_ids(rows, TrackCol::TARGET, true) == V{6, 2, 1, 3, 4, 5, 8});
  CHECK(sorted_ids(rows, TrackCol::F1, false) == V{1, 2, 6, 3, 4, 5, 8});  // OK, LOST at 12 s, LOST without time
}

TEST_CASE("filters: class, status, late job, coasting", "[gui_tables][tracks]") {
  Scene s;
  const auto rows = s.rows(false);
  const auto ids = [&](const TrackFilter& f) {
    std::vector<sim::TrackId> out;
    for (const TrackTableRow& r : rows) {
      if (track_passes(r, f)) out.push_back(r.id);
    }
    return out;
  };
  using V = std::vector<sim::TrackId>;
  CHECK(ids({}) == V{1, 2, 3, 4, 5, 6, 8});
  CHECK(ids({.cls = "fighter"}) == V{2});
  CHECK(ids({.status = StatusFilter::INIT_ACQUIRE}) == V{4, 5});
  CHECK(ids({.status = StatusFilter::INIT_CONFIRMING}) == V{3});
  CHECK(ids({.status = StatusFilter::CONFIRMED}) == V{1});
  CHECK(ids({.status = StatusFilter::COAST}) == V{2});
  CHECK(ids({.status = StatusFilter::ENDED}) == V{6, 8});
  CHECK(ids({.late_only = true}) == V{2});  // job 40 of track 2: d_J = 4 s < t_disp = 5 s
  CHECK(ids({.coast_only = true}) == V{2});
  CHECK(ids({.cls = "aircraft", .late_only = true}).empty());

  // The running look is late too once its deadline passed.
  s.f.beam.has_running = true;
  s.f.beam.running.job.track = 3;
  s.f.beam.running.job.deadline_us = 4'999'999;
  const ViewModel vm = s.f.view(kT, false);
  CHECK(tracks_with_late_jobs(vm) == V{2, 3});
  s.f.beam.running.job.deadline_us = kT;  // d_J = t_disp: not late yet
  CHECK(tracks_with_late_jobs(s.f.view(kT, false)) == V{2});
}

TEST_CASE("model: strings change at most at text_refresh_hz; sort and filter apply at once", "[gui_tables][tracks]") {
  Scene s;
  TrackTableModel m;
  REQUIRE(m.refresh(s.f.view(kT, false, GuiState::RUNNING, 1'000'000), false));
  CHECK(m.live_count() == 5);
  CHECK(m.ended_count() == 2);
  CHECK(std::vector<std::string>(m.class_names().begin(), m.class_names().end()) == std::vector<std::string>{"aircraft", "fighter"});
  const auto text_of = [&](sim::TrackId id, TrackCol c) {
    for (std::size_t i : m.visible()) {
      if (m.rows()[i].id == id) return track_cell_text(m.rows()[i], c);
    }
    return std::string("?");
  };
  CHECK(text_of(1, TrackCol::MISSES) == "0");
  s.f.tracks.front().consecutive_misses = 4;  // a new snapshot value
  CHECK_FALSE(m.refresh(s.f.view(kT, false, GuiState::RUNNING, 1'100'000), false));
  CHECK(text_of(1, TrackCol::MISSES) == "0");  // still the string of the last refresh (13.3b.7)
  CHECK_FALSE(m.refresh(s.f.view(kT, false, GuiState::RUNNING, 1'249'999), false));
  CHECK(m.refresh(s.f.view(kT, false, GuiState::RUNNING, 1'250'000), false));
  CHECK(text_of(1, TrackCol::MISSES) == "4");
  CHECK(text_of(1, TrackCol::STATUS) == "COAST");

  m.set_sort(TrackCol::RANGE, true);  // at once
  REQUIRE(m.visible().size() == 7);
  CHECK(m.rows()[m.visible().front()].id == 2);
  m.set_filter(TrackFilter{.status = StatusFilter::ENDED});
  REQUIRE(m.visible().size() == 2);
  CHECK(m.rows()[m.visible()[0]].id == 6);
  CHECK(m.visible_position(8) == std::optional<std::size_t>(1));
  CHECK_FALSE(m.visible_position(1).has_value());

  // Truth shown: the analyst values appear at once, without waiting for the refresh period.
  m.set_filter({});
  CHECK(m.refresh(s.f.view(kT, true, GuiState::RUNNING, 1'250'001), false));
  CHECK(text_of(1, TrackCol::TARGET) == "7");
  CHECK(m.refresh(s.f.view(kT, false, GuiState::RUNNING, 1'250'002), false));
  CHECK(text_of(1, TrackCol::TARGET).empty());
}

TEST_CASE("The classes of one run do not pass to the next run in the same stores", "[gui_tables][tracks]") {
  Scene scene;
  TrackTableModel table;
  const auto class_of = [&](sim::TrackId id) {
    const auto rows = table.rows();
    const auto it = std::find_if(rows.begin(), rows.end(), [id](const TrackTableRow& r) { return r.id == id; });
    REQUIRE(it != rows.end());
    return track_cell_text(*it, TrackCol::CLASS);
  };
  REQUIRE(table.refresh(scene.f.view(kT, false, GuiState::RUNNING, 1'000'000), false));
  CHECK(class_of(2) == "fighter");
  // The next run fills the same stores. Its track 2 has ended before the table sees it, so its class is not known.
  scene.f.stores[Ring::LOOK].reset(Ring::LOOK, 0);
  scene.f.tracks.clear();
  scene.f.add_ended(2, 1'000'000, "TRACK_DELETE", "EXISTENCE");
  REQUIRE(table.refresh(scene.f.view(kT, false, GuiState::RUNNING, 2'000'000), true));
  CHECK(class_of(2).empty());
}

TEST_CASE("A published snapshot changes track membership before the text refresh period", "[gui_tables][tracks]") {
  Scene scene;
  TrackTableModel table;
  auto vm = scene.f.view(kT, false, GuiState::RUNNING, 1'000'000);
  const auto current = vm.tracks;
  vm.tracks = {};
  REQUIRE(table.refresh(vm, false));
  REQUIRE(table.live_count() == 0);
  ++vm.seq;
  vm.tracks = current;
  REQUIRE(table.refresh(vm, false));
  CHECK(table.live_count() == current.size());
  CHECK(table.visible_position(current.front().id).has_value());
}
