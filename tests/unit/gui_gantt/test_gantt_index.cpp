// SPDX-License-Identifier: MIT
// The record index of the beam timeline (13.2.7 data column): looks.csv rows, stop and block pairs and decision
// reports from events.csv, indexed incrementally; strings that have not arrived (13.3b.6), the store cap, a new run.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

#include "gui/panels/gantt/gantt_index.hpp"
#include "unit/gui_gantt/scene.hpp"

using namespace sim::gui::gantt;
using gantt_test::LookSpec;
using gantt_test::Scene;
using sim::Time;
using sim::gui::JobKindCode;
using sim::gui::JobStateCode;
using sim::gui::kNoTimeUs;
using sim::gui::Ring;
using sim::gui::display::TimelineMark;

namespace {

LookSpec done(sim::JobId id, JobKindCode kind, sim::TrackId track, Time s, Time e) {
  LookSpec l;
  l.job = id;
  l.kind = kind;
  l.track = track;
  l.release = s;
  l.deadline = s + 100'000;
  l.start = s;
  l.end = e;
  l.k = 1;
  return l;
}

}  // namespace

TEST_CASE("index: looks.csv rows decoded (kind, track, state, times, lateness, clamp, read-out cells)", "[gui_gantt]") {
  Scene s(1000, 100);
  LookSpec a = done(11, JobKindCode::TRACK, 4, 1'000, 3'100);
  a.deadline = 2'000;  // late by 1100 us
  a.release_req = 500;
  a.release = 900;
  a.clamped = true;
  a.k = 2;
  s.look(a);
  LookSpec d;
  d.job = 12;
  d.kind = JobKindCode::CONFIRM;
  d.track = 5;
  d.state = JobStateCode::DISCARDED;
  d.release = 2'000;
  d.deadline = 4'000;
  d.t_term = 6'000;
  d.end_cause = "EXPIRY";
  s.look(d);
  TimelineIndex ix;
  CHECK(ix.update(s.stores, &s.rs));  // first call: a start
  REQUIRE(ix.looks().size() == 2);
  const LookRec& r = ix.looks()[0];
  CHECK(r.job == 11);
  CHECK(r.kind == JobKindCode::TRACK);
  CHECK(r.track == 4);
  CHECK(r.state == JobStateCode::DONE);
  CHECK(r.release_req == 500);
  CHECK(r.release == 900);
  CHECK(r.deadline == 2'000);
  CHECK(r.start == 1'000);
  CHECK(r.end == 3'100);
  CHECK(r.lateness == 1'100);
  CHECK(r.late());
  CHECK(r.clamped);
  CHECK(r.executed());
  CHECK(r.readout[0] == 11u);  // job_id cell
  const LookRec& q = ix.looks()[1];
  CHECK(q.dropped());
  CHECK_FALSE(q.executed());
  CHECK(q.start == kNoTimeUs);
  CHECK(q.t_term == 6'000);
  CHECK(s.stores.strings.text(q.end_cause) == "EXPIRY");
  std::vector<std::uint32_t> ids;
  ix.executed_overlapping(3'000, 4'000, ids);
  CHECK(ids == std::vector<std::uint32_t>{0});
  ix.executed_overlapping(3'100, 4'000, ids);  // [1000, 3100) ends at 3100
  CHECK(ids.empty());
  ix.dropped_in(5'000, 6'001, ids);
  CHECK(ids == std::vector<std::uint32_t>{1});
  ix.dropped_in(6'001, 9'000, ids);
  CHECK(ids.empty());
  ix.released_overlapping(3'000, 3'500, ids);  // [900, 2000] no, [2000, 4000] yes
  CHECK(ids == std::vector<std::uint32_t>{1});
  CHECK_FALSE(ix.update(s.stores, &s.rs));  // nothing new
  CHECK(ix.looks().size() == 2);
}

TEST_CASE("index: STOP_START / STOP_END and BLOCK_START / BLOCK_END pairs, decision reports, an open stop",
          "[gui_gantt]") {
  Scene s;
  s.event(1'000, "STOP_START", "DECISION", 1'400);
  s.event(1'000, "DECISION_REPORT", "ZERO", 1, 400, "select_next");
  s.event(1'400, "STOP_END", "DECISION");
  s.event(2'000, "BLOCK_START", "", 7, 2'500);
  s.event(2'300, "BLOCK_END", "", 7);  // ended before its planned end: the end row wins
  s.event(3'000, "STOP_START", "DECISION", 3'800);
  TimelineIndex ix;
  ix.update(s.stores, &s.rs);
  REQUIRE(ix.stops().size() == 2);
  CHECK(ix.stops()[1].e == 3'800);  // planned end from i1
  CHECK_FALSE(ix.stops()[1].closed);
  // the end row of the second stop arrives later
  s.event(3'800, "STOP_END", "DECISION");
  s.event(4'000, "STOP_START", "DECISION");  // no end yet: open
  s.event(4'500, "TRACK_INIT", "SEARCH");    // other events are not the timeline's
  ix.update(s.stores, &s.rs);
  REQUIRE(ix.stops().size() == 3);
  CHECK(ix.stops()[0].kind == TimelineMark::STOP_DECISION);
  CHECK(ix.stops()[0].s == 1'000);
  CHECK(ix.stops()[0].e == 1'400);
  CHECK(ix.stops()[0].closed);
  CHECK(ix.stops()[1].kind == TimelineMark::STOP_DECISION);
  CHECK(ix.stops()[1].e == 3'800);
  CHECK(ix.stops()[1].closed);
  CHECK(ix.stops()[2].e == kNoTimeUs);
  REQUIRE(ix.blocks().size() == 1);
  CHECK(ix.blocks()[0].block == 7);
  CHECK(ix.blocks()[0].e == 2'300);
  CHECK(ix.blocks()[0].closed);
  REQUIRE(ix.decisions().size() == 1);
  CHECK(ix.decisions()[0].t == 1'000);
  std::vector<std::uint32_t> ids;
  ix.stops_overlapping(4'100, 5'000, 4'200, ids);  // the open stop reaches the display time 4200
  CHECK(ids == std::vector<std::uint32_t>{2});
  ix.stops_overlapping(4'300, 5'000, 4'200, ids);
  CHECK(ids.empty());
  ix.stops_overlapping(0, 10'000, 9'000, ids);
  CHECK(ids.size() == 3);
  ix.decisions_in(1'000, 1'001, ids);
  CHECK(ids.size() == 1);
}

TEST_CASE("index: rows whose strings have not arrived wait for a later frame", "[gui_gantt]") {
  Scene s;
  s.hold_strings(true);
  s.look(done(1, JobKindCode::SEARCH, 0, 0, 1'000));
  TimelineIndex ix;
  ix.update(s.stores, &s.rs);
  CHECK(ix.looks().empty());
  s.flush_strings();
  ix.update(s.stores, &s.rs);
  CHECK(ix.looks().size() == 1);
}

TEST_CASE("index: incremental, and rows the store's cap dropped leave the index", "[gui_gantt]") {
  Scene s(1000, 0, 100);  // looks store cap: 100 rows
  TimelineIndex ix;
  Time t = 0;
  for (int batch = 0; batch < 100; ++batch) {
    for (int i = 0; i < 50; ++i, t += 1'000) {
      s.look(done(static_cast<sim::JobId>(batch * 50 + i + 1), JobKindCode::SEARCH, 0, t, t + 1'000));
    }
    ix.update(s.stores, &s.rs);
    REQUIRE(ix.live_looks() == s.stores[Ring::LOOK].size());
  }
  CHECK(s.stores[Ring::LOOK].dropped() == 4'900);
  std::vector<std::uint32_t> ids;
  ix.executed_overlapping(0, t, ids);
  REQUIRE(ids.size() == 100);  // only the rows the store still holds
  CHECK(ix.looks()[ids.front()].job == 4'901);
  CHECK(ix.looks()[ids.back()].job == 5'000);
  CHECK(ix.looks().size() < 4'096 + 100);  // the dropped prefix was compacted away
}

TEST_CASE("index: the finished look that a stopped recording has no row of is taken once", "[gui_gantt]") {
  Scene s(1000, 100);
  s.look(done(1, JobKindCode::TRACK, 1, 1'000, 3'100));
  TimelineIndex ix;
  ix.update(s.stores, &s.rs);
  CHECK(ix.last_look_end() == 3'100);
  // The same strings in the same order give the row of job 2 the string cells of this scene.
  Scene rows(1000, 100);
  rows.look(done(1, JobKindCode::TRACK, 1, 1'000, 3'100));
  rows.look(done(2, JobKindCode::TRACK, 1, 5'000, 7'100));
  const auto& looks = rows.stores[Ring::LOOK];
  s.stores.ended_look.assign(looks.row(1), looks.row(1) + looks.columns());
  ix.clear();
  for (int frame = 0; frame < 3; ++frame) ix.update(s.stores, &s.rs);
  REQUIRE(ix.looks().size() == 2);
  CHECK(ix.looks()[1].job == 2);
  CHECK(ix.looks()[1].executed());
  CHECK(ix.last_look_end() == 7'100);
  std::vector<std::uint32_t> ids;
  ix.executed_overlapping(5'000, 6'000, ids);
  CHECK(ids == std::vector<std::uint32_t>{1});
  // The next run in the same stores has no such look until the stores hold its own.
  s.new_run();
  CHECK(s.stores.ended_look.empty());
  s.look(done(1, JobKindCode::TRACK, 1, 1'000, 3'100));
  CHECK(ix.update(s.stores, &s.rs));
  CHECK(ix.looks().size() == 1);
  s.new_run();
  s.look(done(1, JobKindCode::TRACK, 1, 1'000, 3'100));
  s.stores.ended_look.assign(looks.row(1), looks.row(1) + looks.columns());
  CHECK(ix.update(s.stores, &s.rs));
  REQUIRE(ix.looks().size() == 2);
  CHECK(ix.looks()[1].job == 2);
}

TEST_CASE("index: other stores, another run or the rows of another run start it over", "[gui_gantt]") {
  Scene a;
  a.look(done(1, JobKindCode::SEARCH, 0, 0, 1'000));
  a.look(done(2, JobKindCode::SEARCH, 0, 1'000, 2'000));
  TimelineIndex ix;
  ix.update(a.stores, &a.rs);
  CHECK(ix.looks().size() == 2);
  // A new run in the same session: the stores are reset and refilled (same objects).
  a.new_run();
  a.look(done(77, JobKindCode::TRACK, 3, 0, 2'000));
  CHECK(ix.update(a.stores, &a.rs));
  REQUIRE(ix.looks().size() == 1);
  CHECK(ix.looks()[0].job == 77);
  // A rerun that is already ahead.
  a.new_run();
  a.look(done(500, JobKindCode::TRACK, 3, 0, 2'000));
  a.look(done(501, JobKindCode::TRACK, 3, 2'000, 4'000));
  CHECK(ix.update(a.stores, &a.rs));
  CHECK(ix.looks().front().job == 500);
  // The same first job in a run of another policy.
  a.new_run();
  for (sim::JobId job = 500; job < 503; ++job) {
    const Time t = static_cast<Time>(job - 500) * 3'000;
    a.look(done(job, JobKindCode::TRACK, 3, t, t + 3'000));
  }
  CHECK(ix.update(a.stores, &a.rs));
  REQUIRE(ix.looks().size() == 3);
  CHECK(ix.looks().front().end == 3'000);
  // Another run static (COMPARE side, new run): a start.
  sim::gui::RunStatic other = a.rs;
  CHECK(ix.update(a.stores, &other));
  CHECK_FALSE(ix.update(a.stores, &other));
}

TEST_CASE("demo scene: every row indexed, executed looks never overlap on the one beam", "[gui_gantt]") {
  Scene s(1000, 100);
  gantt_test::make_demo_scene(s, 3'000'000, 2'000'000);
  TimelineIndex ix;
  ix.update(s.stores, &s.rs);
  CHECK(ix.looks().size() == s.stores[Ring::LOOK].size());
  std::vector<std::uint32_t> ids;
  ix.executed_overlapping(0, 3'000'000, ids);
  REQUIRE(ids.size() > 100);
  for (std::size_t i = 1; i < ids.size(); ++i) {
    CHECK(ix.looks()[ids[i - 1]].end <= ix.looks()[ids[i]].start);
  }
  CHECK(std::any_of(ids.begin(), ids.end(), [&](std::uint32_t i) { return ix.looks()[i].late(); }));
  CHECK(std::any_of(ids.begin(), ids.end(), [&](std::uint32_t i) { return ix.looks()[i].clamped; }));
  CHECK(ix.stops().size() > 10);
  CHECK(ix.blocks().size() == 1);  // the second block is after the running look
  CHECK(ix.decisions().size() > 10);
  for (const SpanRec& r : ix.stops()) CHECK(r.closed);
}
