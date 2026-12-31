// SPDX-License-Identifier: MIT
// Layers of 13.2.5 / 13.2.6, the PPI camera (EQ-13-015 view, fit, zoom, pan, follow, rings), the scope limits, and
// TV-GUI-008 through the screens' own path: track marks of the scene (EQ-13-014 / EQ-13-016) mapped by the camera.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <optional>

#include <pharos/geo.hpp>

#include "gui/panels/geo/draw.hpp"
#include "gui/panels/geo/layers.hpp"
#include "gui/panels/geo/scene.hpp"
#include "gui/panels/geo/view.hpp"
#include "unit/gui_geo/world.hpp"

using namespace sim::gui;
using namespace sim::gui::geoview;
using sim::Vec;

namespace {

double printed(int decimals) { return 0.5 * std::pow(10.0, -decimals) + 1e-12; }

struct Tv008 {
  Vec<3> p;
  double sxs, sys;   // SLANT pixels, full precision (independent Python calculation)
  double gxs, gys;   // GROUND pixels
  double b_deg, r_km;
  double psxs, psys, pgxs, pgys, pb, pr;  // printed: pixels 4 decimals, B-scope 6 decimals
};

const std::array<Tv008, 4> kTv008{{
    {{{0.0, 100000.0, 0.0}}, 640.0, 300.0, 640.0, 300.0, 0.0, 100.0, 640.0, 300.0, 640.0, 300.0, 0.0, 100.0},
    {{{60000.0, 80000.0, 5000.0}}, 880.2998127340094, 379.6002496879874, 880.0, 380.0, 36.86989764584402,
     100.12492197250393, 880.2998, 379.6002, 880.0, 380.0, 36.869898, 100.124922},
    {{{-86602.54037844385, 50000.0, 3000.0}}, 293.4339889717978, 499.9100202408926, 293.5898384862246, 500.0,
     -59.99999999999999, 100.04498987955367, 293.4340, 499.9100, 293.5898, 500.0, -60.000000, 100.044990},
    {{{20000.0, 120000.0, 90000.0}}, 739.512324375942, 102.92605374434788, 720.0, 220.0, 9.462322208025617,
     151.32745950421557, 739.5123, 102.9261, 720.0, 220.0, 9.462322, 151.327460},
}};

}  // namespace

TEST_CASE("13.2.5 / 13.2.6 layer table: per-projection layers, ended tracks, latest look and track-target links",
          "[gui_geo][layers]") {
  int ppi = 0, b = 0, c = 0;
  for (const LayerInfo& i : kLayers) {
    ppi += layer_applies(i.layer, GeoScreen::PPI) ? 1 : 0;
    b += layer_applies(i.layer, GeoScreen::B_SCOPE) ? 1 : 0;
    c += layer_applies(i.layer, GeoScreen::C_SCOPE) ? 1 : 0;
  }
  CHECK(ppi == 13);
  CHECK(b == 13);
  CHECK(c == 11);
  CHECK(!layer_applies(Layer::DETECTIONS, GeoScreen::PPI));
  CHECK(layer_applies(Layer::DETECTIONS, GeoScreen::C_SCOPE));
  CHECK(!layer_applies(Layer::RANGE_RINGS, GeoScreen::C_SCOPE));
  CHECK(!layer_applies(Layer::GATE, GeoScreen::C_SCOPE));
  // Only the truth layer is hidden in the operator view (13.2.5 column "Operator view").
  for (const LayerInfo& i : kLayers) CHECK(i.truth == (i.layer == Layer::TRUTH || i.layer == Layer::TRACK_LINK));
  CHECK(layer_label_key(Layer::WEDGES, GeoScreen::C_SCOPE) == "geo.layer.footprints");
  CHECK(layer_label_key(Layer::WEDGES, GeoScreen::PPI) == "geo.layer.wedges");
}

TEST_CASE("Layer toggles: every layer of a screen starts on; the truth layer needs the analyst view", "[gui_geo][layers]") {
  LayerSet s = LayerSet::defaults(GeoScreen::PPI);
  for (const LayerInfo& i : kLayers) CHECK(s.on(i.layer) == layer_applies(i.layer, GeoScreen::PPI));
  CHECK(!layer_drawn(s, Layer::TRUTH, GeoScreen::PPI, false));
  CHECK(layer_drawn(s, Layer::TRUTH, GeoScreen::PPI, true));
  s.set(Layer::WEDGES, false);
  CHECK(!layer_drawn(s, Layer::WEDGES, GeoScreen::PPI, true));
  s.set(Layer::WEDGES, true);
  CHECK(s == LayerSet::defaults(GeoScreen::PPI));
  // A layer the screen does not have is never drawn, even when its bit is set.
  LayerSet c = LayerSet::defaults(GeoScreen::C_SCOPE);
  c.set(Layer::RANGE_RINGS, true);
  CHECK(!layer_drawn(c, Layer::RANGE_RINGS, GeoScreen::C_SCOPE, true));
}

TEST_CASE("PPI camera: EQ-13-015 view, fit to the field of view, zoom about the cursor, pan, follow", "[gui_geo][view]") {
  const Canvas c{100.0, 50.0, 1000.0, 600.0};
  // Blair face: alpha_f = 0, B_max = 60 deg, GuiParams::ppi_max_range_m = 150 km. The sector spans x in +-129 903.8 m and
  // y in [0, 150 000] m; on a 1000 x 600 px canvas the width limits the scale.
  const PpiCamera f = fit_camera(c, 0.0, sim::geo::deg_to_rad(60.0), 150000.0);
  CHECK(std::fabs(f.xc_m) <= 1e-6);
  CHECK(std::fabs(f.yc_m - 75000.0) <= 1e-6);
  const double width_m = 2.0 * 150000.0 * std::sin(sim::geo::deg_to_rad(60.0));
  CHECK(std::fabs(f.kappa - kFitMargin * 1000.0 / width_m) <= 1e-12 * f.kappa);
  const display::PpiView v = ppi_view(f, c);
  CHECK(v.cx_px == 600.0);
  CHECK(v.cy_px == 350.0);
  for (const double a_deg : {-60.0, -30.0, 0.0, 30.0, 60.0}) {
    const Vec2d px = display::to_screen(v, display::ppi_polar(150000.0, sim::geo::deg_to_rad(a_deg)));
    CHECK(px.x >= c.x0);
    CHECK(px.x <= c.x0 + c.w);
    CHECK(px.y >= c.y0);
    CHECK(px.y <= c.y0 + c.h);
  }
  // A face looking east (alpha_f = 90 deg): the sector lies to the right, centred on y = 0.
  const PpiCamera e = fit_camera(c, sim::geo::deg_to_rad(90.0), sim::geo::deg_to_rad(60.0), 150000.0);
  CHECK(std::fabs(e.xc_m - 75000.0) <= 1e-6);
  CHECK(std::fabs(e.yc_m) <= 1e-6);

  const Vec2d at{850.0, 200.0};
  const Vec2d before = display::from_screen(ppi_view(f, c), at);
  const PpiCamera z = zoom_camera(f, c, at, 2.0);
  CHECK(std::fabs(z.kappa - 2.0 * f.kappa) <= 1e-15);
  const Vec2d after = display::from_screen(ppi_view(z, c), at);
  CHECK(std::fabs(after.x - before.x) <= 1e-6);
  CHECK(std::fabs(after.y - before.y) <= 1e-6);
  CHECK(zoom_camera(f, c, at, 0.0).kappa == f.kappa);  // a bad factor changes nothing
  CHECK(zoom_camera(f, c, at, 1e12).kappa == kMaxKappa);

  const PpiCamera p = pan_camera(f, Vec2d{10.0, -20.0});
  const Vec2d moved = display::to_screen(ppi_view(p, c), display::from_screen(ppi_view(f, c), at));
  CHECK(std::fabs(moved.x - (at.x + 10.0)) <= 1e-9);
  CHECK(std::fabs(moved.y - (at.y - 20.0)) <= 1e-9);

  const PpiCamera k = centre_camera(f, Vec2d{1234.0, 5678.0});
  const Vec2d centre = display::to_screen(ppi_view(k, c), Vec2d{1234.0, 5678.0});
  CHECK(centre.x == c.centre().x);
  CHECK(centre.y == c.centre().y);
  CHECK(k.kappa == f.kappa);
}

TEST_CASE("Range rings every ppi_ring_step_m up to the farthest visible radius, thinned when crowded",
          "[gui_geo][view]") {
  const Canvas c{0.0, 0.0, 800.0, 800.0};
  const PpiCamera cam{0.0, 0.0, 0.004};  // 25 km = 100 px; corners at 141.4 km
  CHECK(std::fabs(farthest_radius_m(cam, c) - std::hypot(100000.0, 100000.0)) <= 1e-6);
  const std::vector<double> r = ring_radii(cam, c, 25000.0, 8.0);
  REQUIRE(r.size() == 5);
  CHECK(r.front() == 25000.0);
  CHECK(r.back() == 125000.0);
  // Zoomed far out (25 km = 2 px): every 4th ring, so neighbours are 8 px apart.
  const PpiCamera out{0.0, 0.0, 0.00008};
  const std::vector<double> t = ring_radii(out, c, 25000.0, 8.0);
  REQUIRE(t.size() >= 2);
  CHECK(t[0] == 100000.0);
  CHECK(t[1] == 200000.0);
  CHECK((t[1] - t[0]) * out.kappa >= 8.0);
  CHECK(t.size() <= kMaxRings);
  CHECK(ring_radii(cam, c, 0.0, 8.0).empty());
}

TEST_CASE("13.2.6 scope limits: B-scope [-B_max, B_max] x [0, max range km], C-scope E in [e_b - E_max, e_b + E_max]",
          "[gui_geo][view]") {
  geo_test::World w;  // Blair face: B_max 60 deg, e_b 15 deg, E_max 60 deg
  const AxisLimits b = scope_home(GeoScreen::B_SCOPE, w.rs, w.ds.gui);
  CHECK(std::fabs(b.x0 + 60.0) <= 1e-12);
  CHECK(std::fabs(b.x1 - 60.0) <= 1e-12);
  CHECK(b.y0 == 0.0);
  CHECK(b.y1 == 150.0);
  const AxisLimits c = scope_home(GeoScreen::C_SCOPE, w.rs, w.ds.gui);
  CHECK(std::fabs(c.y0 + 45.0) <= 1e-12);
  CHECK(std::fabs(c.y1 - 75.0) <= 1e-12);
  const AxisLimits m = centre_limits(c, Vec2d{10.0, 20.0});
  CHECK(std::fabs((m.x1 - m.x0) - (c.x1 - c.x0)) <= 1e-12);
  CHECK(std::fabs(0.5 * (m.y0 + m.y1) - 20.0) <= 1e-12);
  RunStatic empty;
  const AxisLimits d = scope_home(GeoScreen::C_SCOPE, empty, GuiParams{});
  CHECK(d.x0 == -60.0);
  CHECK(d.y0 == -45.0);
}

TEST_CASE("The maps show the window of the longest dwell only when a target flies beyond what they show otherwise",
          "[gui_geo][view]") {
  // Far ends of the receive windows of dwells of 1.0, 1.2 and 2.0 ms with a pulse of 93.6 us.
  constexpr double kWindow10 = 135'865.942, kWindow12 = 165'845.188, kWindow20 = 285'762.171;
  struct Case {
    const char* what;
    double shortest, longest, target, map;  // windows, farthest covered target, ppi_max_range_m
    double window, beam, fit;
  };
  const Case cases[]{
      {"no target in the coverage", kWindow10, kWindow20, 0, 150e3, kWindow10, 150e3, 150e3},
      {"near targets", kWindow10, kWindow20, 129'700, 150e3, kWindow10, 150e3, 150e3},
      {"a target beyond the shortest dwell", kWindow10, kWindow20, 140e3, 150e3, kWindow20, 150e3, 150e3},
      {"a target beyond the map range", kWindow10, kWindow20, 243e3, 150e3, kWindow20, kWindow20, kWindow20},
      {"one length, near targets", kWindow12, kWindow12, 100e3, 150e3, kWindow12, 150e3, kWindow12},
      {"one length, target beyond the map range", kWindow12, kWindow12, 160e3, 150e3, kWindow12, kWindow12, kWindow12},
      {"another map range, near targets", kWindow10, kWindow20, 100e3, 50e3, kWindow10, 50e3, kWindow10},
      {"another map range, a target inside it", kWindow10, kWindow20, 160e3, 200e3, kWindow20, 200e3, 200e3},
      {"another map range, a far target", kWindow10, kWindow20, 243e3, 200e3, kWindow20, 200e3, kWindow20}};
  for (const Case& c : cases) {
    INFO(c.what);
    geo_test::World w;
    w.rs.radar.r_max_m = c.shortest;
    w.rs.radar.r_max_long_m = c.longest;
    w.rs.target_range_max_m = c.target;
    w.ds.gui.ppi_max_range_m = c.map;
    const MapRanges m = map_ranges(w.rs, w.ds.gui);
    CHECK(m.window_m == c.window);
    CHECK(m.beam_m == c.beam);
    CHECK(m.fit_m == c.fit);
    CHECK(scope_home(GeoScreen::B_SCOPE, w.rs, w.ds.gui).y1 == c.beam / 1000.0);
  }
}

TEST_CASE("TV-GUI-008 through the screens: scene marks (EQ-13-014, EQ-13-016) and the PPI camera (EQ-13-015)",
          "[gui_geo][TV-GUI-008]") {
  geo_test::World w;
  w.ds.gui.track_predict = TrackPredict::NONE;  // the marks sit at the TV positions
  for (std::size_t i = 0; i < kTv008.size(); ++i) {
    w.add_track(static_cast<sim::TrackId>(i + 1), sim::TrackStatus::CONFIRMED, InitPhase::NONE, kTv008[i].p,
                Vec<3>{{0.0, 0.0, 0.0}}, 1'000'000);
  }
  const ViewModel vm = w.view(1'000'000);
  const display::BeamwidthTables bw;
  // The TV screen: (X_c, Y_c) = (0, 75 000) m at pixel (640, 400), kappa = 0.004 px/m.
  const PpiCamera cam{0.0, 75000.0, 0.004};
  const Canvas canvas{0.0, 0.0, 1280.0, 800.0};
  const PpiMap map(ppi_view(cam, canvas));
  for (const PpiRangeAxis axis : {PpiRangeAxis::SLANT, PpiRangeAxis::GROUND}) {
    GeoScene s;
    build_scene(vm, SceneOptions{GeoScreen::PPI, axis, LayerSet::defaults(GeoScreen::PPI)}, bw, s);
    REQUIRE(s.tracks.size() == kTv008.size());
    for (std::size_t i = 0; i < kTv008.size(); ++i) {
      INFO("row " << i << (axis == PpiRangeAxis::SLANT ? " SLANT" : " GROUND"));
      const Vec2d px = map.px(s.tracks[i].pos);
      const double ex = axis == PpiRangeAxis::SLANT ? kTv008[i].sxs : kTv008[i].gxs;
      const double ey = axis == PpiRangeAxis::SLANT ? kTv008[i].sys : kTv008[i].gys;
      const double px_x = axis == PpiRangeAxis::SLANT ? kTv008[i].psxs : kTv008[i].pgxs;
      const double px_y = axis == PpiRangeAxis::SLANT ? kTv008[i].psys : kTv008[i].pgys;
      CHECK(std::fabs(px.x - ex) <= 1e-6);  // TV tolerance 1e-6 px against the full-precision values
      CHECK(std::fabs(px.y - ey) <= 1e-6);
      CHECK(std::fabs(px.x - px_x) <= printed(4));  // and the printed table at its rounding
      CHECK(std::fabs(px.y - px_y) <= printed(4));
    }
  }
  GeoScene b;
  build_scene(vm, SceneOptions{GeoScreen::B_SCOPE, PpiRangeAxis::SLANT, LayerSet::defaults(GeoScreen::B_SCOPE)}, bw, b);
  REQUIRE(b.tracks.size() == kTv008.size());
  for (std::size_t i = 0; i < kTv008.size(); ++i) {
    INFO("B-scope row " << i);
    CHECK(std::fabs(b.tracks[i].pos.x - kTv008[i].b_deg) <= 1e-9);
    CHECK(std::fabs(b.tracks[i].pos.y - kTv008[i].r_km) <= 1e-9);
    CHECK(std::fabs(b.tracks[i].pos.x - kTv008[i].pb) <= printed(6));
    CHECK(std::fabs(b.tracks[i].pos.y - kTv008[i].pr) <= printed(6));
  }
}

TEST_CASE("Two projection panes keep independent layers and follow settings", "[gui_geo]") {
  ScreenState plan(GeoScreen::PPI);
  ScreenState elevation(GeoScreen::C_SCOPE);
  ViewModel vm;
  plan.sync(vm);
  elevation.sync(vm);
  plan.layers.set(Layer::TRACKS, false);
  plan.follow = true;
  CHECK(elevation.layers.on(Layer::TRACKS));
  CHECK_FALSE(elevation.follow);
}
