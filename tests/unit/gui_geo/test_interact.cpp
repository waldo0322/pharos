// SPDX-License-Identifier: MIT
// Label declutter (13.2.5, 13.5.2), trail thinning (13.5.2), picking, wedge hit tests, click selection (13.2.0) and
// follow (13.3.6 F).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include <pharos/geo.hpp>

#include "gui/panels/geo/interact.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include "unit/gui_geo/world.hpp"

using namespace sim::gui;
using namespace sim::gui::geoview;

TEST_CASE("13.2.5 label declutter: in TrackId order, a label overlapping a kept one is left out", "[gui_geo][interact]") {
  // Boxes in drawing order (TrackId 1, 2, 3, 4): 2 overlaps 1, 3 overlaps 2 only, 4 overlaps 1 and 3.
  const std::vector<Box> boxes{{0, 0, 20, 10}, {15, 5, 35, 15}, {30, 12, 50, 22}, {10, 8, 40, 20}};
  const std::vector<char> keep = declutter(boxes);
  REQUIRE(keep.size() == 4);
  CHECK(keep[0] == 1);
  CHECK(keep[1] == 0);  // overlaps label 1
  CHECK(keep[2] == 1);  // overlaps only label 2, which was left out
  CHECK(keep[3] == 0);
  // Touching edges do not overlap.
  CHECK(!overlaps(Box{0, 0, 10, 10}, Box{10, 0, 20, 10}));
  CHECK(declutter(std::vector<Box>{}).empty());
  // Placement against labels already drawn (range-ring text yields to TrackIds) and inside the plot area.
  const std::vector<Box> drawn{{0, 0, 20, 10}};
  CHECK(!box_free(Box{5, 5, 15, 15}, drawn));
  CHECK(box_free(Box{25, 0, 30, 10}, drawn));
  const Box bounds{0, 0, 100, 50};
  const Box right = clamp_box(Box{95, 10, 115, 20}, bounds);  // past the right edge: moved left, size kept
  CHECK(right.x0 == 80.0);
  CHECK(right.x1 == 100.0);
  CHECK(right.y0 == 10.0);
  const Box top = clamp_box(Box{10, -8, 30, 2}, bounds);
  CHECK(top.y0 == 0.0);
  CHECK(top.y1 == 10.0);
  const Box wide = clamp_box(Box{-10, 0, 140, 10}, bounds);  // wider than the area: aligned left
  CHECK(wide.x0 == 0.0);
}

TEST_CASE("13.5.2 trail thinning: keep a vertex only 2 px or more from the last kept one", "[gui_geo][interact]") {
  const std::vector<Vec2d> px{{0, 0}, {1, 0}, {1.9, 0}, {2, 0}, {3, 0}, {3.5, 1.5}, {10, 0}};
  const std::vector<Vec2d> t = thin_trail(px);
  REQUIRE(t.size() == 4);
  CHECK(t[0].x == 0.0);
  CHECK(t[1].x == 2.0);
  CHECK(t[2].x == 3.5);  // hypot(1.5, 1.5) = 2.12 from (2, 0)
  CHECK(t[3].x == 10.0);
  CHECK(thin_trail(std::vector<Vec2d>{}).empty());
  CHECK(thin_trail(std::vector<Vec2d>{{5, 5}}).size() == 1);
}

TEST_CASE("Picking: the nearest target within the radius; ties go to tracks, then the lower index", "[gui_geo][interact]") {
  const std::vector<PickTarget> t{{PickKind::DETECTION, 0, {10, 10}}, {PickKind::TRACK, 1, {14, 10}},
                                  {PickKind::TRACK, 0, {10, 14}}, {PickKind::TRUTH, 0, {30, 30}}};
  const std::optional<PickTarget> a = nearest_pick(t, Vec2d{12, 10}, 5.0);  // detection 0 and track 1 both at 2 px
  REQUIRE(a.has_value());
  CHECK(a->kind == PickKind::TRACK);
  CHECK(a->index == 1);
  const std::optional<PickTarget> b = nearest_pick(t, Vec2d{10, 11}, 5.0);
  REQUIRE(b.has_value());
  CHECK(b->kind == PickKind::DETECTION);
  CHECK(!nearest_pick(t, Vec2d{100, 100}, 5.0).has_value());
}

TEST_CASE("Wedge hit test: PPI sector, B-scope band, C-scope footprint; newest wedge first", "[gui_geo][interact]") {
  WedgeItem w;
  w.has_width = true;
  w.geo.alpha_lo_rad = sim::geo::deg_to_rad(10.0);
  w.geo.alpha_hi_rad = sim::geo::deg_to_rad(12.0);
  w.geo.b_lo_rad = sim::geo::deg_to_rad(10.0);
  w.geo.b_hi_rad = sim::geo::deg_to_rad(12.0);
  w.footprint.centre_deg = Vec2d{11.0, 5.0};
  w.footprint.semi_b_deg = 1.0;
  w.footprint.semi_e_deg = 2.0;
  const Vec2d in = display::ppi_polar(100000.0, sim::geo::deg_to_rad(11.0));
  CHECK(wedge_contains(GeoScreen::PPI, w, in, 150000.0));
  CHECK(!wedge_contains(GeoScreen::PPI, w, display::ppi_polar(160000.0, sim::geo::deg_to_rad(11.0)), 150000.0));
  CHECK(!wedge_contains(GeoScreen::PPI, w, display::ppi_polar(100000.0, sim::geo::deg_to_rad(13.0)), 150000.0));
  // Across north: alpha in [-1, 1] deg.
  WedgeItem n = w;
  n.geo.alpha_lo_rad = sim::geo::deg_to_rad(-1.0);
  n.geo.alpha_hi_rad = sim::geo::deg_to_rad(1.0);
  CHECK(wedge_contains(GeoScreen::PPI, n, display::ppi_polar(1000.0, sim::geo::deg_to_rad(359.5)), 150000.0));
  CHECK(wedge_contains(GeoScreen::B_SCOPE, w, Vec2d{11.0, 140.0}, 150000.0));
  CHECK(!wedge_contains(GeoScreen::B_SCOPE, w, Vec2d{11.0, 151.0}, 150000.0));
  CHECK(wedge_contains(GeoScreen::C_SCOPE, w, Vec2d{11.5, 6.5}, 150000.0));
  CHECK(!wedge_contains(GeoScreen::C_SCOPE, w, Vec2d{11.9, 6.9}, 150000.0));
  WedgeItem aim = w;
  aim.has_width = false;
  CHECK(!wedge_contains(GeoScreen::PPI, aim, in, 150000.0));
  GeoScene s;
  s.wedges = {w, w};
  const std::optional<PickTarget> p = wedge_pick(GeoScreen::PPI, s, in, Vec2d{1, 2}, 150000.0);
  REQUIRE(p.has_value());
  CHECK(p->kind == PickKind::WEDGE);
  CHECK(p->index == 1);  // the newest (last in drawing order)
}

TEST_CASE("Click selection (13.2.0): track, truth (analyst view), detection, wedge, nothing; Ctrl toggles",
          "[gui_geo][interact]") {
  GeoScene s;
  s.tracks.resize(2);
  s.tracks[0].id = 3;
  s.tracks[1].id = 5;
  s.truth.resize(1);
  s.truth[0].target_id = 101;
  s.detections.resize(2);
  s.detections[0].assoc_track = 5;
  s.wedges.resize(1);
  s.wedges[0].track = 3;
  const std::vector<EvalTrackRow> eval{{3, 101, false, -1, false}, {5, 0, false, -1, false}, {8, 101, false, -1, false}};
  Selection cur;
  cur.tracks = {5};

  SelectionChange c = click_selection(cur, PickTarget{PickKind::TRACK, 0, {}}, s, eval, false, false);
  CHECK(c.tracks == std::vector<sim::TrackId>{3});
  CHECK(c.targets.empty());  // operator view: no TargetId
  c = click_selection(cur, PickTarget{PickKind::TRACK, 0, {}}, s, eval, true, false);
  CHECK(c.targets == std::vector<std::int64_t>{101});
  c = click_selection(cur, PickTarget{PickKind::TRACK, 0, {}}, s, eval, false, true);
  CHECK(c.tracks == std::vector<sim::TrackId>{5, 3});
  c = click_selection(cur, PickTarget{PickKind::TRACK, 1, {}}, s, eval, false, true);
  CHECK(c.tracks.empty());  // Ctrl+click on a selected track removes it
  c = click_selection(cur, PickTarget{PickKind::TRUTH, 0, {}}, s, eval, true, false);
  CHECK(c.targets == std::vector<std::int64_t>{101});
  CHECK(c.tracks == std::vector<sim::TrackId>{3, 8});
  c = click_selection(cur, PickTarget{PickKind::TRUTH, 0, {}}, s, eval, false, false);
  CHECK(c.targets.empty());  // never a TargetId in the operator view
  c = click_selection(cur, PickTarget{PickKind::DETECTION, 0, {}}, s, eval, false, false);
  CHECK(c.tracks == std::vector<sim::TrackId>{5});
  c = click_selection(cur, PickTarget{PickKind::DETECTION, 1, {}}, s, eval, false, false);
  CHECK(c.tracks.empty());  // an unassociated detection selects nothing
  c = click_selection(cur, PickTarget{PickKind::WEDGE, 0, {}}, s, eval, false, false);
  CHECK(c.tracks == std::vector<sim::TrackId>{3});
  c = click_selection(cur, std::nullopt, s, eval, false, false);
  CHECK(c.tracks.empty());
  c = click_selection(cur, std::nullopt, s, eval, false, true);
  CHECK(c.tracks == std::vector<sim::TrackId>{5});  // Ctrl+click on nothing keeps the selection
}

TEST_CASE("Follow (F): the first selected track that has a mark, else the first selected target", "[gui_geo][interact]") {
  GeoScene s;
  s.tracks.resize(2);
  s.tracks[0].id = 3;
  s.tracks[0].pos = Vec2d{1, 2};
  s.tracks[1].id = 5;
  s.tracks[1].pos = Vec2d{3, 4};
  s.truth.resize(1);
  s.truth[0].target_id = 101;
  s.truth[0].pos = Vec2d{7, 8};
  Selection sel;
  sel.tracks = {9, 5};
  REQUIRE(follow_point(s, sel).has_value());
  CHECK(follow_point(s, sel)->x == 3.0);
  sel.tracks.clear();
  sel.targets = {101};
  CHECK(follow_point(s, sel)->y == 8.0);
  sel.targets.clear();
  CHECK(!follow_point(s, sel).has_value());
}

TEST_CASE("Changing to radar observations clears inspected aircraft and their copy", "[gui_geo][interact]") {
  RunInspection inspection;
  InspectedRecord radar;
  radar.track = 11;
  inspection.pinned = radar;
  InspectedRecord aircraft;
  aircraft.aircraft = 0;
  aircraft.analyst = true;
  inspection.select(aircraft);
  inspection.detail_copy = "value from target 0";
  inspection.copy_analyst = true;
  inspection.history_selection.emplace();
  inspection.history_selection->targets = {0};
  inspection.restrict_viewpoint();
  CHECK_FALSE(inspection.selected);
  CHECK_FALSE(inspection.detail_copy);
  CHECK(inspection.history_selection->targets.empty());
  REQUIRE(inspection.pinned);
  CHECK(inspection.pinned->track == 11);
}

TEST_CASE("The records of a look name its scheduled track and the track that received a detection", "[gui_geo]") {
  CHECK(record_label("track_id", nullptr, true).label == "Scheduled track");
  CHECK(record_label("assoc_track_id", nullptr, true).label == "Assigned track");
  CHECK(record_label("track_id").label == "Track ID");
}

TEST_CASE("The truth columns of a look name a count and the time of the compared estimate", "[gui_geo]") {
  CHECK(record_label("truth_illum").label == "Illumination count");
  for (const char* column : {"truth_p_e_m", "truth_p_n_m", "truth_p_u_m", "truth_v_e_mps", "truth_v_n_mps",
                             "truth_v_u_mps"}) {
    CAPTURE(column);
    CHECK(record_label(column).description.ends_with(" at the time of the compared estimate."));
  }
}

TEST_CASE("The end of a track says whether the tracker or the policy ended it", "[gui_geo]") {
  CHECK(track_end_reason("REJECT") == "Refused by the policy");
  CHECK(track_end_reason("SHED") == "Dropped by the policy");
  CHECK(track_end_reason("EXISTENCE") == "Deleted by the tracker");
  CHECK(track_end_reason("SCENARIO_END") == "Scenario ended");
}

TEST_CASE("Model probability readouts use the run's configured IMM mode ordering", "[gui_geo]") {
  RunStatic run;
  run.models.push_back({"MDL-TRK-IMM-v1", "CV-CA"});
  CHECK(record_label("mu_1", &run).label == "Model probability · constant acceleration");
  run.models.front().variant = "CV-CT-CA";
  CHECK(record_label("mu_1", &run).label == "Model probability · coordinated turn");
  CHECK(record_label("mu_2", &run).label == "Model probability · constant acceleration");
}
