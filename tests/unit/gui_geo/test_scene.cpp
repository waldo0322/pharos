// SPDX-License-Identifier: MIT
// Scene of the geographic screens (13.2.5, 13.2.6): what each layer draws from the view model, with TV-GUI-012 and
// the wedge and gate parts of TV-GUI-008 bound through the scene builder.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <limits>
#include <optional>

#include <pharos/geo.hpp>

#include "gui/display/predict.hpp"
#include "gui/panels/geo/scene.hpp"
#include "unit/gui_geo/world.hpp"

using namespace sim::gui;
using namespace sim::gui::geoview;
using sim::TrackStatus;
using sim::Vec;

namespace {

double printed(int decimals) { return 0.5 * std::pow(10.0, -decimals) + 1e-12; }
bool rel_close(double a, double b, double rel = 1e-9) { return std::fabs(a - b) <= rel * std::fabs(b); }

GeoScene scene_of(const ViewModel& vm, GeoScreen s, PpiRangeAxis axis = PpiRangeAxis::SLANT,
                  const display::BeamwidthTables& bw = display::BeamwidthTables{}) {
  GeoScene out;
  build_scene(vm, SceneOptions{s, axis, LayerSet::defaults(s)}, bw, out);
  return out;
}

GeoScene scene_with(const ViewModel& vm, GeoScreen s, const LayerSet& layers) {
  GeoScene out;
  build_scene(vm, SceneOptions{s, PpiRangeAxis::SLANT, layers}, display::BeamwidthTables{}, out);
  return out;
}

display::BeamwidthTables tables() {
  display::BeamwidthTables bw;
  const std::array<double, 601> t = geo_test::beamwidth_table();
  bw.assign(t, t);
  return bw;
}

Vec<3> v3(double x, double y, double z) { return Vec<3>{{x, y, z}}; }

}  // namespace

TEST_CASE("Track marks: display position (EQ-13-024), 13.4.2 glyphs and labels, selection", "[gui_geo][scene]") {
  geo_test::World w;
  w.add_track(3, TrackStatus::CONFIRMED, InitPhase::NONE, v3(50000, 80000, 3000), v3(-200, 150, 0), 10'000'000);
  w.add_track(5, TrackStatus::CONFIRMED, InitPhase::NONE, v3(60000, 70000, 2000), v3(0, 0, 0), 10'000'000, 2);
  w.add_track(7, TrackStatus::INIT, InitPhase::ACQUIRE, v3(-30000, 90000, 1000), v3(0, 0, 0), 10'000'000);
  w.add_track(9, TrackStatus::INIT, InitPhase::CONFIRMING, v3(10000, 40000, 1000), v3(0, 0, 0), 10'000'000);
  w.add_track(11, TrackStatus::INIT, InitPhase::ACQUIRE, v3(0, 50000, 0), v3(0, 0, 0), 10'000'000)
      .x_upd[0] = std::numeric_limits<double>::quiet_NaN();  // replay ACQUIRE without posterior
  w.ds.selection.tracks = {5};
  const ViewModel vm = w.view(10'750'000);
  const GeoScene s = scene_of(vm, GeoScreen::PPI);
  REQUIRE(s.tracks.size() == 4);
  CHECK(s.tracks[0].id == 3);
  CHECK(s.tracks[1].id == 5);
  CHECK(s.tracks[2].id == 7);
  CHECK(s.tracks[3].id == 9);
  CHECK(s.tracks[0].glyph == display::TrackGlyph::CONFIRMED);
  CHECK(s.tracks[1].glyph == display::TrackGlyph::COASTING);
  CHECK(s.tracks[2].glyph == display::TrackGlyph::INIT_ACQUIRE);
  CHECK(s.tracks[3].glyph == display::TrackGlyph::INIT_CONFIRMING);
  CHECK(s.tracks[0].label == "3");
  CHECK(s.tracks[1].label == "5 m2");
  CHECK(!s.tracks[0].selected);
  CHECK(s.tracks[1].selected);
  // The mark is f(p_d) with p_d = p + v Delta, Delta = 0.75 s.
  CHECK(s.tracks[0].pred.p_d.v[0] == 49850.0);
  CHECK(s.tracks[0].pred.p_d.v[1] == 80112.5);
  const std::optional<Vec2d> q = display::ppi_plane(s.tracks[0].pred.p_d, PpiRangeAxis::SLANT, 0.0);
  REQUIRE(q.has_value());
  CHECK(s.tracks[0].pos.x == q->x);
  CHECK(s.tracks[0].pos.y == q->y);
  // The leader ends at f(p_d + v T), T = gui.ppi.vel_leader_s = 30 s.
  const std::optional<Vec2d> le = display::ppi_leader_end(s.tracks[0].pred, 30.0, PpiRangeAxis::SLANT, 0.0);
  REQUIRE(s.tracks[0].leader_end.has_value());
  CHECK(s.tracks[0].leader_end->x == le->x);
  CHECK(s.tracks[0].ellipse.has_value());
  // gui.track.predict = NONE shows the posterior position itself.
  w.ds.gui.track_predict = TrackPredict::NONE;
  const GeoScene n = scene_of(w.view(10'750'000), GeoScreen::PPI, PpiRangeAxis::GROUND);
  CHECK(n.tracks[0].pos.x == 50000.0);
  CHECK(n.tracks[0].pos.y == 80000.0);
  w.ds.gui.track_predict = TrackPredict::CV;  // vm reads the same display state
  // Scopes: (B deg, r km) and (B deg, E deg) of the same p_d.
  const GeoScene b = scene_of(vm, GeoScreen::B_SCOPE);
  const GeoScene c = scene_of(vm, GeoScreen::C_SCOPE);
  const std::optional<sim::geo::Rbe> rbe = display::rbe_of(s.tracks[0].pred.p_d, 0.0);
  REQUIRE(rbe.has_value());
  CHECK(b.tracks[0].pos.x == display::bscope_point(*rbe).x);
  CHECK(b.tracks[0].pos.y == display::bscope_point(*rbe).y);
  CHECK(c.tracks[0].pos.y == display::cscope_point(*rbe).y);
  CHECK(!scene_of(ViewModel{}, GeoScreen::PPI).truth_drawn);
  CHECK(scene_of(ViewModel{}, GeoScreen::PPI).tracks.empty());
}

TEST_CASE("Ended tracks: x at the last posterior position with the end reason, during gui.track.ended_fade_us",
          "[gui_geo][scene]") {
  geo_test::World w;
  w.add_look(4, 18'000'000, 18'000'000, v3(40000, 60000, 1000));
  w.add_look(4, 19'000'000, 0, v3(0, 0, 0), false);  // a miss: no posterior columns
  // The row carries the last posterior position (the tap's or the replay index's p_last).
  w.ended.push_back(EndedTrackRow{4, 20'000'000, w.token("TRACK_DELETE"), w.token("EXISTENCE"), {40000, 60000, 1000}});
  const GeoScene s = scene_of(w.view(22'000'000), GeoScreen::PPI, PpiRangeAxis::GROUND);
  REQUIRE(s.tracks.size() == 1);
  CHECK(s.tracks[0].ended);
  CHECK(s.tracks[0].glyph == display::TrackGlyph::ENDED);
  CHECK(s.tracks[0].label == "4 EXISTENCE");
  CHECK(s.tracks[0].pos.x == 40000.0);
  CHECK(s.tracks[0].pos.y == 60000.0);
  CHECK(s.tracks[0].look_row == 0);
  CHECK(scene_of(w.view(25'000'001), GeoScreen::PPI).tracks.empty());  // after the 5 s fade
  CHECK(scene_of(w.view(19'500'000), GeoScreen::PPI).tracks.empty());  // replay before the end
}

TEST_CASE("Ended tracks: drawn from the row's position even when the store holds no look row of the track",
          "[gui_geo][scene]") {
  geo_test::World w;  // the capped live store dropped every LOOK row of track 6
  w.ended.push_back(EndedTrackRow{6, 20'000'000, w.token("TRACK_DELETE"), w.token("EXISTENCE"), {30000, 10000, 500}});
  w.ended.push_back(EndedTrackRow{7, 20'000'000, w.token("TRACK_DELETE"), w.token("INIT_FAIL")});  // never had one
  const GeoScene s = scene_of(w.view(21'000'000), GeoScreen::PPI, PpiRangeAxis::GROUND);
  REQUIRE(s.tracks.size() == 1);
  CHECK(s.tracks[0].id == 6);
  CHECK(s.tracks[0].pos.x == 30000.0);
  CHECK(s.tracks[0].pos.y == 10000.0);
  CHECK(s.tracks[0].look_row == kNoRow);
}

TEST_CASE("Trails: posterior positions of the last gui.ppi.trail_us, bounded by t_disp", "[gui_geo][scene]") {
  geo_test::World w;
  w.add_track(3, TrackStatus::CONFIRMED, InitPhase::NONE, v3(50000, 50000, 0), v3(0, 0, 0), 35'000'000);
  for (int k = 1; k <= 40; ++k) {
    const sim::Time t = k * 1'000'000;
    w.add_look(3, t, t - 500, v3(1000.0 * k, 50000, 0), k != 20);  // look 20 missed: no posterior
    w.add_look(8, t + 10, t, v3(-1000.0 * k, 50000, 0));
  }
  w.ds.gui.track_predict = TrackPredict::NONE;
  const GeoScene s = scene_of(w.view(35'000'000), GeoScreen::PPI, PpiRangeAxis::GROUND);
  REQUIRE(s.tracks.size() == 1);
  const TrackMark& m = s.tracks[0];
  // t_post in [5 s, 35 s]: looks 6 .. 35 (look 5 has t_post 4.9995 s), minus the miss at 20.
  REQUIRE(m.trail.size() == 29);
  CHECK(m.trail.front().x == 6000.0);
  CHECK(m.trail.back().x == 35000.0);
  for (const Vec2d& p : m.trail) CHECK(p.x > 0.0);  // track 8's rows are not mixed in
  CHECK(m.look_row == 68);  // the newest LOOK row of track 3 with t_term <= 35 s (record order 0, 1, ...)
  LayerSet no_trail = LayerSet::defaults(GeoScreen::PPI);
  no_trail.set(Layer::TRAIL, false);
  CHECK(scene_with(w.view(35'000'000), GeoScreen::PPI, no_trail).tracks[0].trail.empty());
}

TEST_CASE("Wedges: DWELL record kind and gate, 13.4.2 opacity order, the running dwell and the gate layer",
          "[gui_geo][scene]") {
  geo_test::World w;
  w.add_dwell(1000, "TRACK", 3, 60000, 0.1, 0.05, 900.0);
  w.add_dwell(2000, "SEARCH", 0, 75000, -0.3, 0.03);
  w.add_dwell(3000, "INIT", 7, 50000, 0.2, 0.02);
  w.wedges = {Wedge{1000, 60000, 0.1, 0.05, false}, Wedge{2000, 75000, -0.3, 0.03, false},
              Wedge{3000, 50000, 0.2, 0.02, false}, Wedge{3500, 1, 0, 0, false}};
  w.set_running(JobKindCode::CONFIRM, 9, 4000, 40000, 0.4, 0.04);
  const ViewModel vm = w.view(4500);
  const GeoScene s = scene_of(vm, GeoScreen::PPI);
  REQUIRE(s.wedges.size() == 5);
  CHECK(s.wedges[0].kind == JobKindCode::TRACK);
  CHECK(s.wedges[1].kind == JobKindCode::SEARCH);
  CHECK(s.wedges[2].kind == JobKindCode::INIT);
  CHECK(!s.wedges[3].kind.has_value());  // no record with that start time
  CHECK(s.wedges[3].color == display::Color::GREY_60);
  CHECK(s.wedges[4].kind == JobKindCode::CONFIRM);
  CHECK(s.wedges[4].running);
  CHECK(s.wedges[0].color == display::Color::SKY_BLUE);
  CHECK(s.wedges[1].color == display::Color::BLUISH_GREEN);
  CHECK(s.wedges[0].dwell_row == 0);
  CHECK(s.wedges[2].dwell_row == 2);
  CHECK(s.wedges[4].dwell_row == kNoRow);
  CHECK(s.wedges[0].track == 3);
  CHECK(s.wedges[4].track == 9);
  CHECK(s.wedges[0].gate_half_m == 900.0);  // from the record
  CHECK(s.wedges[4].gate_half_m == 775.0);  // RunStatic for the running dwell
  // i = 0 is the newest (the running dwell): fill 0.25, outline 1; i = 4: fill 0.25 (1 - 4/16), outline 0.75.
  CHECK(s.wedges[4].order == 0);
  CHECK(s.wedges[4].alpha.fill == 0.25);
  CHECK(s.wedges[4].alpha.outline == 1.0);
  CHECK(s.wedges[0].order == 4);
  CHECK(s.wedges[0].alpha.fill == 0.1875);
  CHECK(s.wedges[0].alpha.outline == 0.75);
  CHECK(!s.wedges[0].has_width);  // no beamwidth table: aim lines
  REQUIRE(s.gate.has_value());
  CHECK(s.gate->r_hat_m == 40000.0);
  CHECK(s.gate->geo.gate_lo_m == 40000.0 - 775.0);
  CHECK(s.gate->geo.gate_hi_m == 40000.0 + 775.0);
  CHECK(s.gate->kind == JobKindCode::CONFIRM);
  const GeoScene t = scene_of(vm, GeoScreen::PPI, PpiRangeAxis::SLANT, tables());
  CHECK(t.wedges[0].has_width);
  CHECK(t.wedges[0].geo.alpha_hi_rad > t.wedges[0].geo.alpha_lo_rad);
  CHECK(t.wedges[0].footprint.semi_b_deg > 0.0);
  LayerSet off = LayerSet::defaults(GeoScreen::PPI);
  off.set(Layer::WEDGES, false);
  off.set(Layer::GATE, false);
  const GeoScene o = scene_with(vm, GeoScreen::PPI, off);
  CHECK(o.wedges.empty());
  CHECK(!o.gate.has_value());
  CHECK(!scene_of(vm, GeoScreen::C_SCOPE).gate.has_value());  // the C-scope has no gate layer
  // Receive-window labels name the waveform of the newest DWELL record (always radar.waveform.id).
  REQUIRE(s.waveform.has_value());
  CHECK(*s.waveform == 8);
}

TEST_CASE("TV-GUI-008 wedge edges and gate ring through the scene (EQ-13-017)", "[gui_geo][TV-GUI-008]") {
  geo_test::World w;
  w.wedges = {Wedge{1000, 120000.0, 0.0, 0.0, false}, Wedge{2000, 120000.0, sim::geo::deg_to_rad(30.0), 0.0, false},
              Wedge{3000, 120000.0, sim::geo::deg_to_rad(60.0), 0.0, false}};
  w.set_running(JobKindCode::TRACK, 1, 4000, 120000.0, 0.0, 0.0);  // gate: r_hat 120 000 m, G_h 775 m
  const GeoScene s = scene_of(w.view(5000), GeoScreen::PPI, PpiRangeAxis::SLANT, tables());
  REQUIRE(s.gate.has_value());
  CHECK(s.gate->geo.gate_lo_m == 119225.0);
  CHECK(s.gate->geo.gate_hi_m == 120775.0);
  const GeoScene g = scene_of(w.view(5000), GeoScreen::PPI, PpiRangeAxis::GROUND, tables());
  CHECK(g.gate->geo.gate_lo_m == 119225.0);  // e_hat = 0: cos e = 1 on the GROUND axis
  if (!geo_test::beamwidth_is_blair()) SKIP("radar unit not configured: no BLAIR-PI table for the widths");
  constexpr std::array<double, 3> width4{1.5937, 1.8402, 3.1877};
  constexpr std::array<double, 3> width6{1.593696, 1.840247, 3.187699};  // TV-RAD-008
  constexpr std::array<double, 3> aim{0.0, 30.0, 60.0};
  for (std::size_t i = 0; i < 3; ++i) {
    INFO("b_hat = " << aim[i] << " deg");
    const WedgeItem& it = s.wedges[i];
    const double width = sim::geo::rad_to_deg(it.geo.width_rad);
    CHECK(std::fabs(width - width4[i]) <= printed(4));
    CHECK(std::fabs(width - width6[i]) <= printed(6));
    CHECK(std::fabs(sim::geo::rad_to_deg(it.geo.alpha_lo_rad) - (aim[i] - 0.5 * width)) <= 1e-12);
    CHECK(std::fabs(sim::geo::rad_to_deg(it.geo.alpha_hi_rad) - (aim[i] + 0.5 * width)) <= 1e-12);
  }
}

TEST_CASE("Truth layer: only in the analyst view; marks, trails, track-truth links and F1 marks", "[gui_geo][scene]") {
  geo_test::World w;
  w.add_track(3, TrackStatus::CONFIRMED, InitPhase::NONE, v3(50000, 80000, 3000), v3(0, 0, 0), 10'000'000);
  w.add_track(5, TrackStatus::CONFIRMED, InitPhase::NONE, v3(-50000, 80000, 3000), v3(0, 0, 0), 10'000'000);
  w.add_truth(101, 10'000'000, v3(50100, 80050, 3000), v3(100, 0, 0));
  TruthRow& lost = w.add_truth(102, 10'000'000, v3(-50100, 80050, 3000), v3(0, 0, 0));
  lost.state = TargetEvalState::FAILED;
  lost.cause = w.token("F1");
  w.add_truth(103, 10'000'000, v3(0, 120000, 3000), v3(0, 0, 0));
  w.eval = {EvalTrackRow{3, 101, false, -1, false}, EvalTrackRow{5, 102, false, -1, false}};
  for (int k = 0; k <= 10; ++k) w.add_truth_record(k * 1'000'000, 101, v3(49100.0 + 100.0 * k, 80050, 3000));
  w.add_truth_record(10'500'000, 101, v3(1.0, 1.0, 1.0));  // after t_disp: not in the trail
  w.ds.selection.targets = {101};

  const GeoScene op = scene_of(w.view(10'020'000), GeoScreen::PPI, PpiRangeAxis::GROUND);
  CHECK(op.truth.empty());
  CHECK(op.links.empty());
  CHECK(!op.truth_drawn);

  w.ds.truth_shown = true;
  const GeoScene an = scene_of(w.view(10'020'000), GeoScreen::PPI, PpiRangeAxis::GROUND);
  REQUIRE(an.truth.size() == 3);
  CHECK(an.truth_drawn);
  CHECK(an.truth[0].target_id == 101);
  CHECK(an.truth[0].label == "101");
  CHECK(an.truth[0].selected);
  CHECK(!an.truth[0].f1_lost);
  CHECK(an.truth[1].f1_lost);  // FAILED with cause F1
  // EQ-13-028 extrapolation: 20 ms at 100 m/s east.
  CHECK(std::fabs(an.truth[0].pos.x - 50102.0) <= 1e-9);
  REQUIRE(an.links.size() == 2);
  CHECK(an.links[0].track == 3);
  CHECK(an.links[0].target == 101);
  CHECK(an.links[0].a.x == 50000.0);
  CHECK(std::fabs(an.links[0].b.x - 50102.0) <= 1e-9);
  // Truth trail: TRUTH records of the last 30 s up to t_disp (0 .. 10 s).
  CHECK(an.truth[0].trail.size() == 11);
  CHECK(an.truth[2].trail.empty());
  // A bound track flagged F1-lost marks its target too.
  w.eval[0].f1_lost = true;
  CHECK(scene_of(w.view(10'020'000), GeoScreen::PPI).truth[0].f1_lost);
  // The truth layer switched off draws nothing even in the analyst view.
  LayerSet off = LayerSet::defaults(GeoScreen::PPI);
  off.set(Layer::TRUTH, false);
  const GeoScene none = scene_with(w.view(10'020'000), GeoScreen::PPI, off);
  CHECK(none.truth.empty());
  CHECK(!none.truth_drawn);
}

TEST_CASE("C-scope detections of the last 5 s; the symbol comes from task_kind and assoc only (13.2.6)",
          "[gui_geo][scene]") {
  geo_test::World w;
  const double d = sim::geo::deg_to_rad(1.0);
  w.add_det(1'000'000, 10 * d, 5 * d, 0.2 * d, 0.3 * d, "OWN", "TRACK", 3);           // outside the window
  w.add_det(6'000'000, 11 * d, 5 * d, 0.2 * d, 0.3 * d, "OWN", "TRACK", 3, true);     // truth_false_alarm = 1
  w.add_det(9'000'000, 12 * d, 6 * d, 0.2 * d, 0.3 * d, "NONE", "SEARCH", 0);
  w.add_det(10'000'000, 13 * d, 7 * d, 0.2 * d, 0.3 * d, "CONSUMED", "TRACK", 5);
  w.add_det(10'500'000, 14 * d, 7 * d, 0.2 * d, 0.3 * d, "OPPORTUNISTIC", "TRACK", 6);
  w.add_det(11'000'000, 15 * d, 8 * d, 0.2 * d, 0.3 * d, "NEW_TRACK", "SEARCH", 12);
  w.add_det(11'000'001, 16 * d, 8 * d, 0.2 * d, 0.3 * d, "OWN", "TRACK", 3);          // after t_disp
  const GeoScene s = scene_of(w.view(11'000'000), GeoScreen::C_SCOPE);
  REQUIRE(s.detections.size() == 5);  // [t_disp - 5 s, t_disp]
  CHECK(s.detections[0].filled);      // OWN, although truth_false_alarm says it is a false alarm
  CHECK(!s.detections[1].filled);     // NONE
  CHECK(s.detections[1].search);
  CHECK(!s.detections[2].filled);     // CONSUMED
  CHECK(s.detections[3].filled);      // OPPORTUNISTIC
  CHECK(s.detections[4].filled);      // NEW_TRACK
  CHECK(s.detections[4].search);
  CHECK(s.detections[1].assoc_track == 0);
  CHECK(s.detections[4].assoc_track == 12);
  CHECK(std::fabs(s.detections[0].pos.x - 11.0) <= 1e-12);
  CHECK(std::fabs(s.detections[0].pos.y - 5.0) <= 1e-12);
  CHECK(std::fabs(s.detections[0].sigma_b_deg - 0.2) <= 1e-12);
  CHECK(std::fabs(s.detections[0].sigma_e_deg - 0.3) <= 1e-12);
  // The same rows with every truth column changed give the same symbols (REQ-GUI-022).
  w.ds.truth_shown = true;
  const GeoScene a = scene_of(w.view(11'000'000), GeoScreen::C_SCOPE);
  for (std::size_t i = 0; i < s.detections.size(); ++i) CHECK(a.detections[i].filled == s.detections[i].filled);
  CHECK(scene_of(w.view(11'000'000), GeoScreen::PPI).detections.empty());      // PPI: no detection layer
  CHECK(scene_of(w.view(11'000'000), GeoScreen::B_SCOPE).detections.empty());
  CHECK(detection_filled("OWN"));
  CHECK(!detection_filled("?"));  // a token that has not arrived
}

TEST_CASE("TV-GUI-012 through the screens: the scene's ellipses on PPI GROUND and SLANT, C-scope and B-scope",
          "[gui_geo][TV-GUI-012]") {
  geo_test::World w;
  TrackRow& t = w.add_track(1, TrackStatus::CONFIRMED, InitPhase::NONE, v3(50000, 80000, 3000), v3(-200, 150, 0),
                            10'000'000);
  const double pp[3][3] = {{400.0, 120.0, 0.0}, {120.0, 900.0, 0.0}, {0.0, 0.0, 2500.0}};
  const double pv[3] = {30.0, 20.0, 10.0};
  const double vv[3] = {100.0, 64.0, 25.0};
  t.p_upd.fill(0.0);
  for (int i = 0; i < 3; ++i) {
    for (int j = i; j < 3; ++j) t.p_upd[static_cast<std::size_t>(display::cov_index(i, j))] = pp[i][j];
    t.p_upd[static_cast<std::size_t>(display::cov_index(i, 3 + i))] = pv[i];
    t.p_upd[static_cast<std::size_t>(display::cov_index(3 + i, 3 + i))] = vv[i];
  }
  const ViewModel vm = w.view(10'750'000);  // Delta = 0.75 s, gui.track.ellipse_prob = 0.95
  const GeoScene g = scene_of(vm, GeoScreen::PPI, PpiRangeAxis::GROUND);
  REQUIRE(g.tracks.size() == 1);
  CHECK(std::fabs(g.gamma - 2.447747) <= printed(6));
  REQUIRE(g.tracks[0].ellipse.has_value());
  const display::Ellipse& ge = *g.tracks[0].ellipse;
  CHECK(rel_close(ge.semi_major, 77.2168258163579));
  CHECK(rel_close(ge.semi_minor, 53.1840029293624));
  CHECK(std::fabs(ge.semi_major - 77.216826) <= printed(6));
  CHECK(std::fabs(ge.semi_minor - 53.184003) <= printed(6));
  CHECK(std::fabs(sim::geo::rad_to_deg(ge.phi_rad) - 76.343934) <= printed(6));
  CHECK(ge.centre.x == 49850.0);
  CHECK(ge.centre.y == 80112.5);

  const GeoScene s = scene_of(vm, GeoScreen::PPI, PpiRangeAxis::SLANT);
  REQUIRE(s.tracks[0].ellipse.has_value());
  const display::Ellipse& se = *s.tracks[0].ellipse;
  CHECK(rel_close(se.sxx, 502.07816502617453));
  CHECK(rel_close(se.sxy, 120.48075563510295));
  CHECK(rel_close(se.syy, 967.3016233929544));
  CHECK(std::fabs(se.semi_major - 77.274844) <= printed(6));
  CHECK(std::fabs(se.semi_minor - 53.219690) <= printed(6));
  CHECK(std::fabs(sim::geo::rad_to_deg(se.phi_rad) - 76.309099) <= printed(6));
  CHECK(rel_close(se.centre.x, 49875.190098955914));
  CHECK(rel_close(se.centre.y, 80152.9822829008));
  CHECK(s.tracks[0].pos.x == se.centre.x);  // the symbol sits at the ellipse centre f(p_d)

  const GeoScene c = scene_of(vm, GeoScreen::C_SCOPE);
  REQUIRE(c.tracks[0].ellipse.has_value());
  const display::Ellipse& ce = *c.tracks[0].ellipse;
  CHECK(std::fabs(ce.semi_major - 0.074687) <= printed(6));
  CHECK(std::fabs(ce.semi_minor - 0.034001) <= printed(6));
  CHECK(std::fabs(sim::geo::rad_to_deg(ce.phi_rad) - 89.858656) <= printed(6));
  CHECK(rel_close(ce.centre.x, 31.89193751979947));

  const GeoScene b = scene_of(vm, GeoScreen::B_SCOPE);
  REQUIRE(b.tracks[0].ellipse.has_value());
  const display::Ellipse& be = *b.tracks[0].ellipse;
  CHECK(rel_close(be.l1, 9.571844584776889e-4));
  CHECK(rel_close(be.l2, 1.813124812645473e-4));
  CHECK(rel_close(be.centre.x, 31.89193751979947));
  CHECK(rel_close(be.centre.y, 94.40357597172894));
  const Vec2d v0 = display::ellipse_vertex(be, 0);
  const Vec2d v16 = display::ellipse_vertex(be, 16);
  CHECK(std::fabs(v0.x - 31.901216785) <= printed(9));
  CHECK(std::fabs(v0.y - 94.328417260) <= printed(9));
  CHECK(std::fabs(v16.x - 31.924648636) <= printed(9));
  CHECK(std::fabs(v16.y - 94.407614560) <= printed(9));
}
