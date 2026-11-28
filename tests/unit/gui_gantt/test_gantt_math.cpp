// SPDX-License-Identifier: MIT
// Beam-timeline column math (CH13 13.2.7): TV-GUI-001 (EQ-13-001 to EQ-13-004, Algorithm 13.2) on the pure functions
// and end to end through the record index and the frame builder, plus the properties the section states (absolute
// grid, floor toward minus infinity, no clamping of t_L), the marker rule of 13.5.2 and the axis ticks.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <vector>

#include "gui/panels/gantt/gantt_frame.hpp"
#include "gui/panels/gantt/gantt_index.hpp"
#include "gui/panels/gantt/gantt_math.hpp"
#include "unit/gui_gantt/scene.hpp"

using namespace sim::gui::gantt;
using sim::Time;
using sim::gui::display::TimelineMark;

namespace {

// TV-GUI-001 input bars (13.8).
const std::vector<Segment> kTvBars{{0, 2000, TimelineMark::TRACK},
                                   {2000, 3000, TimelineMark::SEARCH},
                                   {5000, 8000, TimelineMark::TRACK},
                                   {8000, 23000, TimelineMark::STOP_DECISION},
                                   {23000, 24000, TimelineMark::INIT}};

constexpr std::size_t kTrack = kind_slot(TimelineMark::TRACK);
constexpr std::size_t kInit = kind_slot(TimelineMark::INIT);
constexpr std::size_t kSearch = kind_slot(TimelineMark::SEARCH);
constexpr std::size_t kStop = kind_slot(TimelineMark::STOP_DECISION);

KindOcc occ(std::int64_t track, std::int64_t search, std::int64_t stop, std::int64_t init = 0) {
  KindOcc o{};
  o[kTrack] = track;
  o[kSearch] = search;
  o[kStop] = stop;
  o[kInit] = init;
  return o;
}

// The TV prints pixels with 4 decimals: equal at that rounding.
bool printed(double x, double tv) { return std::fabs(x - tv) <= 0.5e-4 + 1e-12; }

std::int64_t sum(const KindOcc& o) {
  std::int64_t s = 0;
  for (const std::int64_t v : o) s += v;
  return s;
}

}  // namespace

TEST_CASE("TV-GUI-001 window [0, 20000) us on 7 px: aggregated, q = 2858, absolute column edges and fractions",
          "[TV][GUI][TV-GUI-001][gui_gantt]") {
  const LaneAxis ax{100.0, 7, 0, 20000};
  // EQ-13-004: (t_R - t_L) m_px = 40 000 > N_px t_d = 7000; 0.35 px per dwell.
  CHECK(aggregated(20000, 7, 2.0, 1000));
  CHECK(7.0 * 1000.0 / 20000.0 == 0.35);
  // EQ-13-002
  const ColumnGrid g = column_grid(0, 20000, 7);
  CHECK(g.q == 2858);
  CHECK(g.base == 0);
  const std::array<Time, 9> edges{0, 2858, 5716, 8574, 11432, 14290, 17148, 20006, 22864};
  for (int l = 0; l < 9; ++l) CHECK(g.edge(l) == edges[static_cast<std::size_t>(l)]);
  CHECK(g.columns() == 8);
  // EQ-13-003 numerators (integer us, the fraction is numerator / 2858)
  std::vector<KindOcc> o;
  column_occupancy(g, kTvBars, o);
  REQUIRE(o.size() == 8);
  CHECK(o[0] == occ(2000, 858, 0));
  CHECK(o[1] == occ(716, 142, 0));
  CHECK(2858 - sum(o[1]) == 2000);  // empty 2000/2858
  CHECK(o[2] == occ(2284, 0, 574));
  for (int l = 3; l <= 7; ++l) CHECK(o[static_cast<std::size_t>(l)] == occ(0, 0, 2858));
  CHECK(sum(o[0]) == 2858);  // empty 0
  // Start pixels x(a_l) (EQ-13-001): 100.0000, 101.0003, ..., 107.0021
  const std::array<double, 8> x_tv{100.0000, 101.0003, 102.0006, 103.0009, 104.0012, 105.0015, 106.0018, 107.0021};
  for (int l = 0; l < 8; ++l) {
    const double x = x_of(ax, g.edge(l));
    CHECK(printed(x, x_tv[static_cast<std::size_t>(l)]));
    CHECK(std::fabs(x - (100.0 + static_cast<double>(edges[static_cast<std::size_t>(l)]) * 7.0 / 20000.0)) < 1e-12);
  }
  // Algorithm 13.2: column 7 lies outside the lane and is not drawn; columns 0 - 6 are.
  LanePlan plan;
  plan_lane(ax, kTvBars, LanePlanParams{2.0, 1000, 1.0}, false, plan);
  REQUIRE(plan.aggregated);
  REQUIRE(plan.columns.size() == 7);
  for (int l = 0; l < 7; ++l) {
    const ColumnDraw& c = plan.columns[static_cast<std::size_t>(l)];
    CHECK(c.l_first == l);
    CHECK(c.l_last == l);
    CHECK(c.occ == o[static_cast<std::size_t>(l)]);
    CHECK(printed(c.x_a, x_tv[static_cast<std::size_t>(l)]));
  }
  CHECK(plan.columns[6].x_b == 107.0);  // clipped to the lane end X_0 + N_px
  // Bar-end pixels: 0 -> 100.0, 2000 -> 100.7, 5000 -> 101.75, 8000 -> 102.8, 23000 -> 108.05 (outside the window)
  CHECK(x_of(ax, 0) == 100.0);
  CHECK(printed(x_of(ax, 2000), 100.7));
  CHECK(printed(x_of(ax, 5000), 101.75));
  CHECK(printed(x_of(ax, 8000), 102.8));
  CHECK(printed(x_of(ax, 23000), 108.05));
}

TEST_CASE("TV-GUI-001 sliding window: t_L = 1000 keeps q and the absolute grid; edges tied to t_L would move",
          "[TV][GUI][TV-GUI-001][gui_gantt]") {
  const ColumnGrid g0 = column_grid(0, 20000, 7);
  const ColumnGrid g1 = column_grid(1000, 21000, 7);
  CHECK(g1.q == 2858);
  CHECK(g1.base == 0);
  for (int l = 0; l < 9; ++l) CHECK(g1.edge(l) == g0.edge(l));
  // The rejected rule a_l = t_L + floor(l (t_R - t_L) / N_px) moves every edge by 1000 us.
  for (int l = 1; l < 8; ++l) {
    const Time tied0 = 0 + (static_cast<Time>(l) * 20000) / 7;
    const Time tied1 = 1000 + (static_cast<Time>(l) * 20000) / 7;
    CHECK(tied1 - tied0 == 1000);
    CHECK(g1.edge(l) % g1.q == 0);
  }
  // A further 3000 us shift (generator output): the grid moves by whole columns only.
  const ColumnGrid g3 = column_grid(3000, 23000, 7);
  CHECK(g3.q == 2858);
  CHECK(g3.base == 1);
  CHECK(g3.edge(0) == 2858);
  CHECK(g3.edge(8) == 25722);
}

TEST_CASE("TV-GUI-001 run start t_L = -3000: floor toward minus infinity (-2, not -1), empty columns 0 and 1",
          "[TV][GUI][TV-GUI-001][gui_gantt]") {
  CHECK(floor_div(-3000, 2858) == -2);
  CHECK((-3000 - 2858 + 1) / 2858 == -2);
  CHECK(-3000 / 2858 == -1);  // C++ truncation toward zero: the wrong value
  const LaneAxis ax{100.0, 7, -3000, 17000};
  const ColumnGrid g = column_grid(-3000, 17000, 7);
  CHECK(g.q == 2858);
  CHECK(g.base == -2);
  const std::array<Time, 9> edges{-5716, -2858, 0, 2858, 5716, 8574, 11432, 14290, 17148};
  for (int l = 0; l < 9; ++l) CHECK(g.edge(l) == edges[static_cast<std::size_t>(l)]);
  std::vector<KindOcc> o;
  column_occupancy(g, kTvBars, o);
  REQUIRE(o.size() == 8);
  CHECK(o[0] == KindOcc{});
  CHECK(o[1] == KindOcc{});
  std::vector<KindOcc> o0;
  column_occupancy(column_grid(0, 20000, 7), kTvBars, o0);
  for (int l = 2; l <= 7; ++l) CHECK(o[static_cast<std::size_t>(l)] == o0[static_cast<std::size_t>(l - 2)]);
  const std::array<double, 8> x_tv{99.0494, 100.0497, 101.0500, 102.0503, 103.0506, 104.0509, 105.0512, 106.0515};
  for (int l = 0; l < 8; ++l) CHECK(printed(x_of(ax, g.edge(l)), x_tv[static_cast<std::size_t>(l)]));
  // Column 0 starts left of the lane; only [100, 100.0497) of it would be visible. Columns 0 and 1 are empty and so
  // are not drawn; column 2 is the first drawn one.
  LanePlan plan;
  plan_lane(ax, kTvBars, LanePlanParams{2.0, 1000, 1.0}, false, plan);
  REQUIRE(!plan.columns.empty());
  CHECK(plan.columns.front().l_first == 2);
  CHECK(printed(plan.columns.front().x_a, 101.0500));
  CHECK(std::max(100.0, x_of(ax, g.edge(0))) == 100.0);
  CHECK(printed(std::min(107.0, x_of(ax, g.edge(1))), 100.0497));
}

TEST_CASE("TV-GUI-001 default window: 10 s on 1000 px is aggregated (0.1 px per dwell), 500 000 us or less is bars",
          "[TV][GUI][TV-GUI-001][gui_gantt]") {
  CHECK(aggregated(10'000'000, 1000, 2.0, 1000));
  CHECK(1000.0 * 1000.0 / 10'000'000.0 == 0.1);
  CHECK_FALSE(aggregated(500'000, 1000, 2.0, 1000));
  CHECK(aggregated(500'001, 1000, 2.0, 1000));
  CHECK_FALSE(aggregated(400'000, 1000, 2.0, 1000));
}

TEST_CASE("TV-GUI-001 end to end: looks.csv and events.csv rows through the index and the BEAM and KIND lanes",
          "[TV][GUI][TV-GUI-001][gui_gantt]") {
  gantt_test::Scene s(1000, 0);
  gantt_test::make_tv_gui_001_scene(s);
  TimelineIndex index;
  index.update(s.stores, &s.rs);
  REQUIRE(index.looks().size() == 4);
  REQUIRE(index.stops().size() == 1);
  CHECK(index.stops()[0].s == 8000);
  CHECK(index.stops()[0].e == 23000);
  CHECK(index.stops()[0].closed);
  const LaneAxis ax{100.0, 7, 0, 20000};
  const ColumnGrid g = column_grid(0, 20000, 7);
  const sim::gui::ViewModel vm = s.view(10000);
  ViewState view;
  seed(view, s.gui, 1);
  FrameScratch scratch;
  Frame f;
  LanePlan plan;
  SECTION("BEAM: one lane, the TV numerators") {
    view.rows = sim::gui::GanttRows::BEAM;
    build_frame(index, vm, view, Window{0, 20000}, 10000, g.edge(0), g.edge(g.columns()), f, scratch, SwitchingLayout::SeparateRow);
    REQUIRE(f.lanes.size() == 1);
    plan_lane(ax, f.lanes[0].segs, LanePlanParams{2.0, 1000, 1.0}, false, plan);
    REQUIRE(plan.aggregated);
    REQUIRE(plan.occ.size() == 8);
    CHECK(plan.occ[0] == occ(2000, 858, 0));
    CHECK(plan.occ[1] == occ(716, 142, 0));
    CHECK(plan.occ[2] == occ(2284, 0, 574));
    for (int l = 3; l <= 7; ++l) CHECK(plan.occ[static_cast<std::size_t>(l)] == occ(0, 0, 2858));
  }
  SECTION("KIND: each kind in its own lane, the same numerators") {
    view.rows = sim::gui::GanttRows::KIND;
    build_frame(index, vm, view, Window{0, 20000}, 10000, g.edge(0), g.edge(g.columns()), f, scratch, SwitchingLayout::SeparateRow);
    REQUIRE(f.lanes.size() == kKindLanes.size());
    const auto lane_occ = [&](LaneKind k, std::size_t l) {
      for (const Lane& lane : f.lanes) {
        if (lane.kind != k) continue;
        plan_lane(ax, lane.segs, LanePlanParams{2.0, 1000, 1.0}, false, plan);
        return plan.occ[l];
      }
      return KindOcc{};
    };
    CHECK(lane_occ(LaneKind::TRACK, 0)[kTrack] == 2000);
    CHECK(lane_occ(LaneKind::SEARCH, 0)[kSearch] == 858);
    CHECK(lane_occ(LaneKind::TRACK, 1)[kTrack] == 716);
    CHECK(lane_occ(LaneKind::SEARCH, 1)[kSearch] == 142);
    CHECK(lane_occ(LaneKind::TRACK, 2)[kTrack] == 2284);
    CHECK(lane_occ(LaneKind::STOP, 2)[kStop] == 574);
    CHECK(lane_occ(LaneKind::STOP, 5)[kStop] == 2858);
    CHECK(sum(lane_occ(LaneKind::INIT, 7)) == 0);  // INIT [23000, 24000) is right of column 7's end 22864
    CHECK(sum(lane_occ(LaneKind::BLOCK, 0)) == 0);
  }
}

TEST_CASE("EQ-13-002 grid covers the window, edges are multiples of q, q depends only on the width and N_px",
          "[gui_gantt]") {
  for (const int n : {1, 7, 640, 1000, 1919}) {
    for (const Time span : {Time{10'000}, Time{500'000}, Time{10'000'000}, Time{123'456'789}}) {
      const ColumnGrid ref = column_grid(0, span, n);
      for (const Time t_l : {Time{-5'000'000}, Time{-3000}, Time{-1}, Time{0}, Time{1}, Time{2857}, Time{77'777'777}}) {
        const ColumnGrid g = column_grid(t_l, t_l + span, n);
        INFO("n " << n << " span " << span << " t_L " << t_l);
        CHECK(g.q == ref.q);
        CHECK(g.edge(0) <= t_l);
        CHECK(g.edge(0) > t_l - g.q);
        CHECK(g.edge(g.columns()) > t_l + span - 1);  // the N_px + 1 columns reach t_R
        CHECK(g.edge(0) % g.q == 0);
        CHECK(g.column_of(t_l) == 0);
      }
    }
  }
  CHECK(floor_div(-2858, 2858) == -1);
  CHECK(floor_div(-1, 2858) == -1);
  CHECK(floor_div(0, 2858) == 0);
  CHECK(floor_div(2857, 2858) == 0);
  CHECK(ceil_div(20000, 7) == 2858);
  CHECK(ceil_div(14, 7) == 2);
}

TEST_CASE("EQ-13-001 inverse and the 1 px gap of single bars", "[gui_gantt]") {
  const LaneAxis ax{20.0, 1000, 1'000'000, 1'400'000};
  for (const Time t : {Time{1'000'000}, Time{1'000'400}, Time{1'200'000}, Time{1'399'600}}) {  // whole pixels
    CHECK(t_at(ax, x_of(ax, t)) == t);
  }
  CHECK(t_at(ax, 20.0) == 1'000'000);
  CHECK(t_at(ax, 19.5) < 1'000'000);
  CHECK(bar_right(10.0, 20.0, 1.0) == 19.0);
  CHECK(bar_right(10.0, 11.0, 1.0) == 10.5);  // never more than half the bar
  // Bar mode: clipped to the window, the gap taken off, no gap where the window cuts the bar.
  const std::vector<Segment> bars{{900'000, 1'002'000, TimelineMark::TRACK},
                                  {1'100'000, 1'102'000, TimelineMark::SEARCH},
                                  {1'399'000, 1'401'000, TimelineMark::INIT},
                                  {1'500'000, 1'501'000, TimelineMark::INIT}};
  LanePlan plan;
  plan_lane(ax, bars, LanePlanParams{2.0, 1000, 1.0}, true, plan);
  REQUIRE_FALSE(plan.aggregated);  // 400 000 us x 2 = 800 000 < 1000 x 1000
  REQUIRE(plan.bars.size() == 3);
  CHECK(plan.bars[0].x_a == 20.0);
  CHECK(plan.bars[0].x_b == x_of(ax, 1'002'000) - 1.0);
  CHECK(plan.bars[1].x_b == x_of(ax, 1'102'000) - 1.0);
  CHECK(plan.bars[2].x_b == 1020.0);  // cut by t_R: drawn to the lane end
}

TEST_CASE("Algorithm 13.2 merged runs of equal columns and BEAM band fractions", "[gui_gantt]") {
  const LaneAxis ax{100.0, 7, 0, 20000};
  LanePlan plan;
  plan_lane(ax, kTvBars, LanePlanParams{2.0, 1000, 1.0}, true, plan);
  REQUIRE(plan.columns.size() == 4);  // 0, 1, 2 differ; 3 - 6 merge (7 is outside)
  CHECK(plan.columns[3].l_first == 3);
  CHECK(plan.columns[3].l_last == 6);
  CHECK(plan.columns[3].x_b == 107.0);
  CHECK(plan.columns[3].occ == occ(0, 0, 2858));
  // The occupancy of every column sums to at most q; the sum over columns is the bars' time inside the grid.
  std::int64_t total = 0;
  for (const KindOcc& o : plan.occ) {
    CHECK(sum(o) <= plan.grid.q);
    total += sum(o);
  }
  CHECK(total == 2000 + 1000 + 3000 + (22864 - 8000));
}

TEST_CASE("13.5.2 markers: one per kind and pixel column with the count, the earliest one stands for the column",
          "[gui_gantt]") {
  const LaneAxis ax{0.0, 100, 0, 100'000};  // 1000 us per pixel
  const std::vector<MarkerItem> items{{1500, TimelineMark::LATE, 7},          {1100, TimelineMark::LATE, 3},
                                      {1900, TimelineMark::CLAMP, 4},         {2100, TimelineMark::LATE, 5},
                                      {-10, TimelineMark::LATE, 1},           {100'000, TimelineMark::LATE, 2},
                                      {99'999, TimelineMark::DECISION_REPORT, 9}};
  std::vector<MarkerDraw> out;
  bin_markers(ax, items, out);
  REQUIRE(out.size() == 4);
  CHECK(out[0].mark == TimelineMark::LATE);
  CHECK(out[0].px == 1);
  CHECK(out[0].count == 2);
  CHECK(out[0].ref == 3);  // t = 1100 before 1500
  CHECK(out[0].x == 1.5);
  CHECK(out[1].mark == TimelineMark::LATE);
  CHECK(out[1].px == 2);
  CHECK(out[1].count == 1);
  CHECK(out[2].mark == TimelineMark::CLAMP);
  CHECK(out[2].px == 1);
  CHECK(out[3].mark == TimelineMark::DECISION_REPORT);
  CHECK(out[3].px == 99);
}

TEST_CASE("time axis: 1-2-5 steps on an absolute grid, labels in seconds with the digits the step needs",
          "[gui_gantt]") {
  Ticks k = axis_ticks(-5'000'000, 5'000'000, 1000, 90.0);
  CHECK(k.step == 1'000'000);  // 100 px apart
  CHECK(k.first == -5'000'000);
  CHECK(k.count == 11);
  k = axis_ticks(1'234'567, 1'534'567, 1500, 90.0);  // 0.3 s on 1500 px: 20 000 us = 100 px
  CHECK(k.step == 20'000);
  CHECK(k.first == 1'240'000);
  CHECK(k.first % k.step == 0);
  CHECK(tick_label(12'000'000, 1'000'000) == "12");
  CHECK(tick_label(12'400'000, 200'000) == "12.4");
  CHECK(tick_label(12'345'000, 5'000) == "12.345");
  CHECK(tick_label(1'240'000, 20'000) == "1.24");
  CHECK(tick_label(-2'000'000, 1'000'000) == "-2");
  CHECK(tick_label(-500'000, 100'000) == "-0.5");
  CHECK(tick_label(0, 1) == "0.000000");
  CHECK(tick_label(7, 1) == "0.000007");
}
