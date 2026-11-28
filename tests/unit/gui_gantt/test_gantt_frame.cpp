// SPDX-License-Identifier: MIT
// The frame of the beam timeline (13.2.7) without drawing: the lanes of KIND, BEAM and TRACK with their bars and
// markers, the running look, the queue lane (sort orders, "+N", overdue), the read-out columns and their exact copy,
// and the pixel layout.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <numeric>
#include <string>
#include <vector>

#include "gui/panels/gantt/gantt_frame.hpp"
#include "gui/panels/gantt/gantt_layout.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/gantt/gantt_readout.hpp"
#include "unit/gui_gantt/scene.hpp"

using namespace sim::gui::gantt;
using gantt_test::LookSpec;
using gantt_test::Scene;
using sim::Time;
using sim::TrackId;
using sim::gui::GanttRows;
using sim::gui::JobKindCode;
using sim::gui::JobRow;
using sim::gui::JobStateCode;
using sim::gui::display::TimelineMark;

namespace {

constexpr Time kDisp = 2'000'000;
const Window kWin{kDisp - 150'000, kDisp + 150'000};

struct Fixture {
  Scene s{1000, 100};
  TimelineIndex ix;
  ViewState view;
  Frame f;
  FrameScratch scratch;
  Fixture() {
    gantt_test::make_demo_scene(s, 3'000'000, kDisp);
    ix.update(s.stores, &s.rs);
    seed(view, s.gui, 1);
  }
  void build(GanttRows rows, Window w = kWin) {
    view.rows = rows;
    const sim::gui::ViewModel vm = s.view(kDisp);
    build_frame(ix, vm, view, w, kDisp, w.t_l, w.t_r, f, scratch, SwitchingLayout::SeparateRow);
  }
  std::size_t count(const Lane& l, TimelineMark m) const {
    return static_cast<std::size_t>(
        std::count_if(l.markers.begin(), l.markers.end(), [m](const MarkerItem& x) { return x.mark == m; }));
  }
  std::size_t segs_of(const Lane& l, TimelineMark m) const {
    return static_cast<std::size_t>(
        std::count_if(l.segs.begin(), l.segs.end(), [m](const Segment& x) { return x.kind == m; }));
  }
};

}  // namespace

TEST_CASE("KIND: lanes SEARCH, INIT, CONFIRM, TRACK, STOP, BLOCK hold their records and markers", "[gui_gantt]") {
  Fixture fx;
  fx.build(GanttRows::KIND);
  REQUIRE(fx.f.lanes.size() == 7);
  const std::array<LaneKind, 7> order{LaneKind::SEARCH, LaneKind::INIT, LaneKind::CONFIRM,
                                      LaneKind::TRACK,  LaneKind::STOP, LaneKind::BLOCK, LaneKind::SWITCH};
  for (std::size_t i = 0; i < order.size(); ++i) CHECK(fx.f.lanes[i].kind == order[i]);
  CHECK(lane_token(LaneKind::STOP) == "STOP");
  const Lane& search = fx.f.lanes[0];
  const Lane& init = fx.f.lanes[1];
  const Lane& confirm = fx.f.lanes[2];
  const Lane& track = fx.f.lanes[3];
  const Lane& stop = fx.f.lanes[4];
  CHECK(fx.segs_of(search, TimelineMark::SEARCH) > 10);
  CHECK(fx.segs_of(init, TimelineMark::INIT) == 3);       // track 4 starts inside the window
  CHECK(fx.segs_of(confirm, TimelineMark::CONFIRM) == 3);
  CHECK(fx.segs_of(track, TimelineMark::TRACK) > 3);
  // Every search look has a 100 us lead on the Switching row, sharing its record.
  const Lane& switching = fx.f.lanes[6];
  CHECK(fx.segs_of(search, TimelineMark::SWITCH) == 0);
  for (std::size_t k = 0; k < search.segs.size(); ++k) {
    const auto ref = std::find(switching.seg_ref.begin(), switching.seg_ref.end(), search.seg_ref[k]);
    REQUIRE(ref != switching.seg_ref.end());
    const Segment& lead = switching.segs[static_cast<std::size_t>(ref - switching.seg_ref.begin())];
    CHECK(lead.kind == TimelineMark::SWITCH);
    CHECK(lead.e - lead.s == 100);
    CHECK(lead.e == search.segs[k].s);
  }
  CHECK(fx.count(track, TimelineMark::LATE) >= 1);
  CHECK(fx.count(track, TimelineMark::CLAMP) >= 1);
  CHECK(fx.count(track, TimelineMark::DISCARD) == 2);  // the discarded and the cancelled job
  std::vector<std::string_view> dropped;
  for (const auto& mark : track.markers) if (mark.mark == TimelineMark::DISCARD) {
    const auto& ref = fx.f.refs[mark.ref];
    REQUIRE(ref.source == ItemRef::Source::LOOK);
    dropped.push_back(dropped_job_key(fx.ix.looks()[ref.index]));
  }
  std::sort(dropped.begin(), dropped.end());
  CHECK(dropped == std::vector<std::string_view>{"panel.gantt.canceled_job", "panel.gantt.discarded_job"});
  CHECK(fx.segs_of(stop, TimelineMark::STOP_DECISION) >= 1);
  // one report at the start of each decision stop (a stop that began just before the window has its report outside)
  CHECK(fx.count(stop, TimelineMark::DECISION_REPORT) <= fx.segs_of(stop, TimelineMark::STOP_DECISION));
  CHECK(fx.count(stop, TimelineMark::DECISION_REPORT) + 1 >= fx.segs_of(stop, TimelineMark::STOP_DECISION));
  CHECK(fx.f.lanes[5].segs.empty());  // no reserved block in this window
  CHECK(fx.f.running_lane == 3);
  CHECK(std::all_of(fx.f.lanes.begin(), fx.f.lanes.end(), [](const Lane& l) { return l.thin.empty(); }));
  // Every bar and marker points at a reference of the frame.
  for (const Lane& l : fx.f.lanes) {
    REQUIRE(l.segs.size() == l.seg_ref.size());
    for (const std::uint32_t r : l.seg_ref) CHECK(r < fx.f.refs.size());
    for (const MarkerItem& m : l.markers) CHECK(m.ref < fx.f.refs.size());
  }
}

TEST_CASE("Existing consumers keep switch intervals on the matching job lane", "[gui_gantt]") {
  Fixture fx;
  const auto vm = fx.s.view(kDisp);
  build_frame(fx.ix, vm, fx.view, kWin, kDisp, kWin.t_l, kWin.t_r, fx.f, fx.scratch);
  REQUIRE(fx.f.lanes.size() == 6);
  const auto& search = fx.f.lanes.front();
  CHECK(fx.segs_of(search, TimelineMark::SWITCH) == fx.segs_of(search, TimelineMark::SEARCH));
}

TEST_CASE("KIND: a reserved block lands in BLOCK", "[gui_gantt]") {
  Fixture fx;
  fx.build(GanttRows::KIND, Window{900'000, 1'600'000});
  CHECK(fx.segs_of(fx.f.lanes[5], TimelineMark::RESERVED) == 1);
}

TEST_CASE("BEAM: one lane with every bar and marker of the KIND lanes", "[gui_gantt]") {
  Fixture fx;
  fx.build(GanttRows::KIND);
  std::size_t segs = 0;
  std::size_t marks = 0;
  for (const Lane& l : fx.f.lanes) {
    segs += l.segs.size();
    marks += l.markers.size();
  }
  fx.build(GanttRows::BEAM);
  REQUIRE(fx.f.lanes.size() == 1);
  CHECK(fx.f.lanes[0].kind == LaneKind::BEAM);
  CHECK(fx.f.lanes[0].segs.size() == segs);
  CHECK(fx.f.lanes[0].markers.size() == marks);
  CHECK(fx.f.running_lane == 0);
}

TEST_CASE("TRACK: one lane for every selected track in TrackId order, release-deadline bars",
          "[gui_gantt]") {
  Fixture fx;
  fx.s.selection.tracks = {2, 1, 2, 99};
  fx.s.gui.gantt_max_track_rows = 2;
  fx.build(GanttRows::TRACK);
  REQUIRE(fx.f.lanes.size() == 3);
  CHECK(fx.f.lanes[0].track == 1);
  CHECK(fx.f.lanes[1].track == 2);
  CHECK(fx.f.lanes[2].track == 99);
  CHECK(fx.f.tracks_hidden == 0);
  const Lane& t1 = fx.f.lanes[0];
  CHECK(!t1.thin.empty());
  for (const ThinBar& b : t1.thin) CHECK(b.r <= b.d);
  CHECK(fx.f.running_lane == 0);  // the running look is track 1's
  CHECK(fx.count(fx.f.lanes[1], TimelineMark::LATE) >= 1);
  CHECK(fx.count(t1, TimelineMark::DISCARD) == 1);  // the cancelled job of track 1
  for (const Lane& l : fx.f.lanes) {
    for (const Segment& sg : l.segs) CHECK(sg.kind != TimelineMark::STOP_DECISION);  // stops belong to no track
  }
  // The thin bars include the track's unstarted job.
  const auto queued = std::count_if(t1.thin.begin(), t1.thin.end(), [&](const ThinBar& b) {
    return fx.f.refs[b.ref].source == ItemRef::Source::QUEUE;
  });
  CHECK(queued == 1);
  fx.s.selection.tracks.clear();
  fx.build(GanttRows::TRACK);
  CHECK(fx.f.lanes.empty());
  CHECK(fx.f.no_tracks);
  std::size_t hidden = 0;
  CHECK(track_rows(std::vector<TrackId>{5, 0, 3, 5}, 32, hidden) == std::vector<TrackId>{3, 5});
  CHECK(hidden == 0);
}

TEST_CASE("queue lane: release order by default, deadline or JobId on request, ties by JobId; +N; overdue",
          "[gui_gantt]") {
  std::vector<JobRow> jobs(5);
  const std::array<std::pair<Time, Time>, 5> rd{{{300, 900}, {100, 950}, {100, 700}, {200, 700}, {50, 1200}}};
  for (std::size_t i = 0; i < jobs.size(); ++i) {
    jobs[i].id = static_cast<sim::JobId>(10 + i);
    jobs[i].release_us = rd[i].first;
    jobs[i].deadline_us = rd[i].second;
  }
  std::vector<std::uint32_t> o;
  sort_queue(jobs, QueueOrder::RELEASE, o);
  CHECK(o == std::vector<std::uint32_t>{4, 1, 2, 3, 0});  // 50, 100 (J11), 100 (J12), 200, 300
  sort_queue(jobs, QueueOrder::DEADLINE, o);
  CHECK(o == std::vector<std::uint32_t>{2, 3, 0, 1, 4});  // 700 (J12), 700 (J13), 900, 950, 1200
  sort_queue(jobs, QueueOrder::JOB_ID, o);
  CHECK(o == std::vector<std::uint32_t>{0, 1, 2, 3, 4});

  Fixture fx;
  fx.s.gui.gantt_max_queue_rows = 3;
  fx.build(GanttRows::KIND);
  CHECK(fx.f.queue_total == fx.s.unstarted.size());
  REQUIRE(fx.f.queue.size() == 3);
  CHECK(fx.f.queue_hidden == fx.s.unstarted.size() - 3);
  // release order: the overdue job (released 80 ms before t_disp) comes first
  const JobRow& first = fx.s.unstarted[fx.f.queue[0].job];
  CHECK(first.deadline_us < kDisp);
  CHECK(fx.f.queue[0].overdue);
  CHECK_FALSE(fx.f.queue[1].overdue);
  fx.s.gui.gantt_max_queue_rows = 0;
  fx.build(GanttRows::KIND);
  CHECK(fx.f.queue.empty());
  CHECK(fx.f.queue_hidden == fx.s.unstarted.size());
}

TEST_CASE("read-out: the 14 looks.csv columns of 13.2.7 with exact values, and the exact copy", "[gui_gantt]") {
  Scene s(1000, 0);
  LookSpec l;
  l.job = 42;
  l.kind = JobKindCode::TRACK;
  l.track = 7;
  l.release_req = 1'000;
  l.release = 1'500;
  l.deadline = 3'000;
  l.start = 2'000;
  l.end = 4'000;
  l.k = 2;
  l.clamped = true;
  s.look(l);
  TimelineIndex ix;
  ix.update(s.stores, &s.rs);
  Readout r;
  look_readout(ix.looks()[0], s.stores.strings, r);
  REQUIRE(r.rows.size() == 14);
  const std::array<const char*, 14> names{"job_id",     "task_kind",   "track_id", "release_req_us", "release_us",
                                          "deadline_us", "start_us",   "end_us",   "lateness_us",    "k",
                                          "wf0",         "clamped",    "job_state", "end_cause"};
  const std::array<const char*, 14> values{"42",   "TRACK", "7", "1000", "1500", "3000", "2000",
                                           "4000", "1000",  "2", "8",    "1",    "DONE", ""};
  for (std::size_t i = 0; i < 14; ++i) {
    CHECK(r.rows[i].name == names[i]);
    CHECK(r.rows[i].text == values[i]);
  }
  CHECK(r.rows[3].unit == "µs");
  CHECK(r.rows[0].unit.empty());
  CHECK(readout_copy_text(r) ==
        "job_id\ttask_kind\ttrack_id\trelease_req_us\trelease_us\tdeadline_us\tstart_us\tend_us\tlateness_us\tk\twf0\t"
        "clamped\tjob_state\tend_cause\n42\tTRACK\t7\t1000\t1500\t3000\t2000\t4000\t1000\t2\t8\t1\tDONE\t");
  // An unstarted job: the same columns, the ones a looks.csv row fills only later are empty.
  JobRow j;
  j.id = 9;
  j.kind = JobKindCode::SEARCH;
  j.state = JobStateCode::PENDING;
  j.release_req_us = j.release_us = 5'000;
  j.deadline_us = 9'000;
  j.k = 1;
  job_readout(j, r);
  REQUIRE(r.rows.size() == 14);
  CHECK(r.rows[0].text == "9");
  CHECK(r.rows[1].text == "SEARCH");
  CHECK(r.rows[2].text.empty());
  CHECK(r.rows[6].text.empty());
  CHECK(r.rows[11].text == "0");
  CHECK(r.rows[12].text == "PENDING");
  // An events.csv row: all 17 columns.
  s.event(8'000, "STOP_START", "DECISION", 8'300);
  ix.update(s.stores, &s.rs);
  CHECK(event_blank_mask(ix.stops()[0].row, s.stores.strings, false) == 0);  // a control event: nothing blanked
  event_readout(ix.stops()[0].row, s.stores.strings, 0, r);
  REQUIRE(r.rows.size() == 17);
  CHECK(r.rows[1].name == "t_us");
  CHECK(r.rows[1].text == "8000");
  CHECK(r.rows[2].text == "STOP_START");
  CHECK(r.rows[9].text == "DECISION");
  CHECK(r.rows[11].text == "8300");
  CHECK(r.rows[13].text.empty());  // f1: empty, never 0
}

TEST_CASE("read-out: a string cell that has not arrived shows ? and makes the copy empty", "[gui_gantt]") {
  Scene s;
  LookSpec l;
  l.job = 1;
  l.kind = JobKindCode::SEARCH;
  l.release = 0;
  l.deadline = 10;
  l.start = 0;
  l.end = 5;
  s.look(l);
  TimelineIndex ix;
  ix.update(s.stores, &s.rs);
  LookRec rec = ix.looks()[0];
  rec.readout[13] = sim::gui::cell_string(999);  // end_cause index beyond the table
  Readout r;
  look_readout(rec, s.stores.strings, r);
  CHECK(r.rows[13].text == "?");
  CHECK_FALSE(r.rows[13].copyable);
  CHECK(readout_copy_text(r).empty());
}

TEST_CASE("aggregated column read-out: interval and EQ-13-003 numerators, display fractions", "[gui_gantt]") {
  const ColumnGrid g = column_grid(0, 20000, 7);
  KindOcc o{};
  o[kind_slot(TimelineMark::TRACK)] = 716;
  o[kind_slot(TimelineMark::SEARCH)] = 142;
  const ColumnReadout c = column_readout(g, 1, o);
  CHECK(c.a == 2858);
  CHECK(c.b == 5716);
  CHECK(c.q == 2858);
  CHECK(fraction_text(716, 2858) == "0.2505");
  CHECK(fraction_text(2858, 2858) == "1.0000");
}

TEST_CASE("layout: KIND lanes, BEAM bands, TRACK thin band, queue rows; hit tests", "[gui_gantt]") {
  const Layout k = lay_out(GanttRows::KIND, 6, 16, true, 17.0f, 1.0f);
  REQUIRE(k.lanes.size() == 6);
  for (std::size_t i = 0; i < 6; ++i) {
    const LaneGeom& g = k.lanes[i];
    CHECK(g.band_y0 == g.y0);
    CHECK(g.band_y1 <= g.bar_y0);
    CHECK(g.bar_y1 - g.bar_y0 >= 12.0f);
    CHECK(g.y1 - g.y0 >= 17.0f + 2.0f);  // the lane name fits
    CHECK(g.thin_y1 == g.thin_y0);  // no release-deadline band outside TRACK rows
    if (i > 0) CHECK(g.y0 == k.lanes[i - 1].y1);
    CHECK(lane_at(k, 0.5f * (g.y0 + g.y1)) == static_cast<int>(i));
  }
  CHECK(k.queue_y0 == k.lanes.back().y1);
  CHECK(k.queue_head_y1 > k.queue_y0);
  CHECK(queue_row_at(k, k.queue_head_y1 + 0.5f * k.sub_h) == 0);
  CHECK(queue_row_at(k, k.queue_head_y1 + 15.5f * k.sub_h) == 15);
  CHECK(queue_row_at(k, k.queue_head_y1 + 16.5f * k.sub_h) == -1);
  CHECK(k.more_y1 > k.queue_head_y1 + 16.0f * k.sub_h);
  CHECK(lane_at(k, k.queue_y0 + 1.0f) == -1);
  const Layout b = lay_out(GanttRows::BEAM, 1, 0, false, 17.0f, 1.5f);
  const LaneGeom& bg = b.lanes[0];
  CHECK(bg.kind_band_h() * static_cast<float>(kBarKindCount) == bg.bar_y1 - bg.bar_y0);
  CHECK(bg.kind_band_h() >= 17.0f);
  CHECK(bg.kind_band_y0(0) == bg.bar_y0);
  CHECK(bg.kind_band_y0(kBarKindCount - 1) + bg.kind_band_h() == bg.bar_y1);
  const Layout t = lay_out(GanttRows::TRACK, 3, 2, false, 17.0f, 1.0f);
  CHECK(t.lanes[0].thin_y1 > t.lanes[0].thin_y0);
  CHECK(t.more_y1 == t.queue_head_y1 + 2.0f * t.sub_h);
}

TEST_CASE("pick: the bar under the mouse time, or the nearest within the tolerance", "[gui_gantt]") {
  const std::vector<Segment> segs{{0, 100, TimelineMark::TRACK}, {300, 400, TimelineMark::SEARCH},
                                  {1000, 1500, TimelineMark::INIT}};
  CHECK(pick_segment(segs, 50, 0) == 0);
  CHECK(pick_segment(segs, 100, 0) == -1);
  CHECK(pick_segment(segs, 120, 50) == 0);
  CHECK(pick_segment(segs, 280, 50) == 1);
  CHECK(pick_segment(segs, 200, 150) == 1);  // 101 us after bar 0, 100 us before bar 1: the nearer one
  CHECK(pick_segment(segs, 700, 100) == -1);
  CHECK(pick_segment(segs, 1200, 0) == 2);
}

TEST_CASE("read-out of an events.csv row follows the operator-view blanking of 13.2.10", "[gui_gantt]") {
  Scene s;
  s.event(1'000, "STOP_START", "DECISION", 1'300);
  TimelineIndex ix;
  ix.update(s.stores, &s.rs);
  Readout r;
  event_readout(ix.stops()[0].row, s.stores.strings, 1u << 11, r);  // i1 blanked
  CHECK(r.rows[11].text.empty());
  CHECK(r.rows[11].copyable);
  CHECK(r.rows[2].text == "STOP_START");
}

TEST_CASE("Eviction reports the recorded cutoff and retains inspected values", "[gui_gantt]") {
  Scene scene{1000, 0, 1};
  scene.look({.job = 5, .start = 100, .end = 1100});
  sim::gui::RunInspection inspection;
  sim::gui::InspectedRecord selected;
  selected.inspected = 1100;
  selected.record_row = std::pair{sim::gui::Ring::LOOK, scene.look_seq};
  selected.fields.push_back({"job_id", "5", ""});
  inspection.select(selected);
  CHECK_FALSE(inspection.selected->retained_from(scene.stores));
  scene.look({.job = 6, .start = 2100, .end = 3100});
  REQUIRE(inspection.selected->retained_from(scene.stores));
  CHECK(inspection.selected->retained_from(scene.stores) == scene.stores[sim::gui::Ring::LOOK].first_time());
  CHECK(inspection.selected->fields.front().value == "5");
  CHECK(inspection.selected->inspected == 1100);
}
