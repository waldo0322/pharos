// SPDX-License-Identifier: MIT
// TV-GUI-008 (EQ-13-014 - EQ-13-017): PPI SLANT and GROUND mapping, the pixel map, B-scope coordinates, wedge edges
// on the BLAIR-PI two-way table, and the gate ring; plus the wedge opacity rule of 13.4.2.
//
// The TV prints 4 and 6 decimals while its tolerance is 1e-6 m, 1e-9 deg and 1e-6 px. The
// cases below compare at the stated tolerance against the full-precision values of the generator's own formulas,
// and separately check that each printed number is
// the rounding of the computed value at the printed number of decimals.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <optional>

#include <pharos/geo.hpp>

#include "gui/display/coords.hpp"

#if defined(GUI_DISPLAY_HAVE_RADAR)
#include "world/radar/pattern.hpp"
#endif

using namespace sim::gui::display;
using sim::Vec;
using sim::gui::PpiRangeAxis;

namespace {

constexpr double kTolM = 1e-6;
constexpr double kTolDeg = 1e-9;
constexpr double kTolPx = 1e-6;

// Half a unit of the last printed decimal (plus a little for binary64 noise).
double printed(int decimals) { return 0.5 * std::pow(10.0, -decimals) + 1e-12; }

struct Tv008Row {
  Vec<3> p;
  double r, alpha_deg, e_deg;      // full precision
  double sx, sy, sxs, sys;         // SLANT plane (m) and screen (px), full precision
  double gxs, gys;                 // GROUND screen (px)
  // printed: r (4), alpha and E (6), SLANT X, Y (4), xs, ys (4), GROUND (4), B-scope (6, 6)
  double pr, palpha, pe, psx, psy, psxs, psys, pgxs, pgys, pbr;
};

const std::array<Tv008Row, 4> kRows{{
    {{{0.0, 100000.0, 0.0}}, 100000.0, 0.0, 0.0, 0.0, 100000.0, 640.0, 300.0, 640.0, 300.0,
     100000.0000, 0.000000, 0.000000, 0.0, 100000.0, 640.0, 300.0, 640.0, 300.0, 100.000000},
    {{{60000.0, 80000.0, 5000.0}}, 100124.92197250393, 36.86989764584402, 2.8624052261117474, 60074.95318350235,
     80099.93757800316, 880.2998127340094, 379.6002496879874, 880.0, 380.0,
     100124.9220, 36.869898, 2.862405, 60074.9532, 80099.9376, 880.2998, 379.6002, 880.0, 380.0, 100.124922},
    {{{-86602.54037844385, 50000.0, 3000.0}}, 100044.98987955367, -59.99999999999999, 1.7183580016554574,
     -86641.50275705055, 50022.49493977685, 293.4339889717978, 499.9100202408926, 293.5898384862246, 500.0,
     100044.9899, -60.000000, 1.718358, -86641.5028, 50022.4949, 293.4340, 499.9100, 293.5898, 500.0, 100.044990},
    {{{20000.0, 120000.0, 90000.0}}, 151327.45950421557, 9.462322208025617, 36.493867195463075, 24878.0810939855,
     149268.48656391303, 739.512324375942, 102.92605374434788, 720.0, 220.0,
     151327.4595, 9.462322, 36.493867, 24878.0811, 149268.4866, 739.5123, 102.9261, 720.0, 220.0, 151.327460},
}};

const PpiView kView{640.0, 400.0, 0.0, 75000.0, 0.004};

}  // namespace

TEST_CASE("TV-GUI-008 PPI SLANT and GROUND mapping and the pixel map", "[gui_display][TV-GUI-008]") {
  for (const Tv008Row& row : kRows) {
    INFO("p = (" << row.p.v[0] << ", " << row.p.v[1] << ", " << row.p.v[2] << ")");
    const std::optional<sim::geo::Rbe> rbe = rbe_of(row.p, 0.0);
    REQUIRE(rbe.has_value());
    const double alpha_deg = sim::geo::rad_to_deg(rbe->b_rad);  // alpha_f = 0: B is the azimuth
    const double e_deg = sim::geo::rad_to_deg(rbe->e_rad);
    CHECK(std::fabs(rbe->range_m - row.r) <= kTolM);
    CHECK(std::fabs(alpha_deg - row.alpha_deg) <= kTolDeg);
    CHECK(std::fabs(e_deg - row.e_deg) <= kTolDeg);

    const std::optional<Vec2d> slant = ppi_plane(row.p, PpiRangeAxis::SLANT, 0.0);
    REQUIRE(slant.has_value());
    CHECK(std::fabs(slant->x - row.sx) <= kTolM);
    CHECK(std::fabs(slant->y - row.sy) <= kTolM);
    const Vec2d s_px = to_screen(kView, *slant);
    CHECK(std::fabs(s_px.x - row.sxs) <= kTolPx);
    CHECK(std::fabs(s_px.y - row.sys) <= kTolPx);

    const std::optional<Vec2d> ground = ppi_plane(row.p, PpiRangeAxis::GROUND, 0.0);
    REQUIRE(ground.has_value());
    CHECK(ground->x == row.p.v[0]);
    CHECK(ground->y == row.p.v[1]);
    const Vec2d g_px = to_screen(kView, *ground);
    CHECK(std::fabs(g_px.x - row.gxs) <= kTolPx);
    CHECK(std::fabs(g_px.y - row.gys) <= kTolPx);

    const Vec2d b = bscope_point(*rbe);
    CHECK(std::fabs(b.x - row.alpha_deg) <= kTolDeg);
    CHECK(std::fabs(b.y - row.r / 1000.0) <= 1e-9);  // km
    const Vec2d c = cscope_point(*rbe);
    CHECK(std::fabs(c.x - row.alpha_deg) <= kTolDeg);
    CHECK(std::fabs(c.y - row.e_deg) <= kTolDeg);

    // The printed table is the rounding of these values.
    CHECK(std::fabs(rbe->range_m - row.pr) <= printed(4));
    CHECK(std::fabs(alpha_deg - row.palpha) <= printed(6));
    CHECK(std::fabs(e_deg - row.pe) <= printed(6));
    CHECK(std::fabs(slant->x - row.psx) <= printed(4));
    CHECK(std::fabs(slant->y - row.psy) <= printed(4));
    CHECK(std::fabs(s_px.x - row.psxs) <= printed(4));
    CHECK(std::fabs(s_px.y - row.psys) <= printed(4));
    CHECK(std::fabs(g_px.x - row.pgxs) <= printed(4));
    CHECK(std::fabs(g_px.y - row.pgys) <= printed(4));
    CHECK(std::fabs(b.x - row.palpha) <= printed(6));
    CHECK(std::fabs(b.y - row.pbr) <= printed(6));
  }
}

TEST_CASE("EQ-13-014 with a face azimuth and EQ-13-015 inverse", "[gui_display]") {
  const double af = sim::geo::deg_to_rad(40.0);
  const Vec<3> p{{60000.0, 80000.0, 5000.0}};
  const std::optional<Vec2d> s0 = ppi_plane(p, PpiRangeAxis::SLANT, 0.0);
  const std::optional<Vec2d> s1 = ppi_plane(p, PpiRangeAxis::SLANT, af);
  REQUIRE(s0.has_value());
  REQUIRE(s1.has_value());
  CHECK(std::fabs(s0->x - s1->x) <= 1e-9);  // the plane uses the azimuth from north, whatever alpha_f is
  CHECK(std::fabs(s0->y - s1->y) <= 1e-9);
  const std::optional<sim::geo::Rbe> rbe = rbe_of(p, af);
  REQUIRE(rbe.has_value());
  CHECK(std::fabs(sim::geo::rad_to_deg(rbe->b_rad) - (36.86989764584402 - 40.0)) <= 1e-9);
  const Vec2d px = to_screen(kView, *s0);
  const Vec2d back = from_screen(kView, px);
  CHECK(std::fabs(back.x - s0->x) <= 1e-6);
  CHECK(std::fabs(back.y - s0->y) <= 1e-6);
  // Outside the domain: r < 1 m is not drawn on SLANT; NaN positions are not drawn at all.
  CHECK(!ppi_plane(Vec<3>{{0.2, 0.3, 0.1}}, PpiRangeAxis::SLANT, 0.0).has_value());
  CHECK(ppi_plane(Vec<3>{{0.2, 0.3, 0.1}}, PpiRangeAxis::GROUND, 0.0).has_value());
  const double nan = std::nan("");
  CHECK(!ppi_plane(Vec<3>{{nan, nan, nan}}, PpiRangeAxis::SLANT, 0.0).has_value());
  CHECK(!ppi_plane(Vec<3>{{nan, nan, nan}}, PpiRangeAxis::GROUND, 0.0).has_value());
  const Vec2d q = ppi_polar(1000.0, sim::geo::deg_to_rad(90.0));
  CHECK(std::fabs(q.x - 1000.0) <= 1e-9);
  CHECK(std::fabs(q.y) <= 1e-9);
}

TEST_CASE("TV-GUI-008 gate ring and wedge opacity", "[gui_display][TV-GUI-008]") {
  BeamwidthTables bw;
  BeamwidthTables::Table flat{};
  flat.fill(sim::geo::deg_to_rad(2.0));
  bw.assign(flat, flat);
  REQUIRE(bw.ok());
  const WedgeGeometry s = wedge_geometry(120000.0, 0.0, 0.0, 775.0, bw, 0.0, PpiRangeAxis::SLANT);
  CHECK(s.gate_lo_m == 119225.0);
  CHECK(s.gate_hi_m == 120775.0);
  const double e = sim::geo::deg_to_rad(10.0);
  const WedgeGeometry g = wedge_geometry(120000.0, 0.0, e, 775.0, bw, 0.0, PpiRangeAxis::GROUND);
  CHECK(std::fabs(g.gate_lo_m - 119225.0 * std::cos(e)) <= 1e-9);
  CHECK(std::fabs(g.gate_hi_m - 120775.0 * std::cos(e)) <= 1e-9);
  // alpha_f shifts the azimuths, not the face-relative edges.
  const double af = sim::geo::deg_to_rad(40.0);
  const WedgeGeometry f = wedge_geometry(120000.0, 0.0, 0.0, 775.0, bw, af, PpiRangeAxis::SLANT);
  CHECK(std::fabs(f.alpha_lo_rad - (af - sim::geo::deg_to_rad(1.0))) <= 1e-15);
  CHECK(std::fabs(f.b_lo_rad + sim::geo::deg_to_rad(1.0)) <= 1e-15);
  // 13.4.2: fill 0.25 (1 - i / N_w), outline 1 - i / N_w.
  CHECK(wedge_alpha(0, 16).fill == 0.25);
  CHECK(wedge_alpha(0, 16).outline == 1.0);
  CHECK(wedge_alpha(4, 16).fill == 0.1875);
  CHECK(wedge_alpha(4, 16).outline == 0.75);
  CHECK(wedge_alpha(16, 16).outline == 0.0);  // outside the last N_w dwells
  CHECK(wedge_alpha(0, 0).fill == 0.0);
  // RunStatic tables: accepted only with 601 nodes per axis.
  sim::gui::RadarStatic rs;
  CHECK(!bw.assign(rs));
  CHECK(!bw.ok());
  rs.bw_two_way_b.assign(601, 0.01);
  rs.bw_two_way_e.assign(601, 0.02);
  CHECK(bw.assign(rs));
  CHECK(bw.two_way_b(0.3) == 0.01);
  CHECK(bw.two_way_e(-0.3) == 0.02);
  const Footprint fp = beam_footprint(sim::geo::deg_to_rad(30.0), sim::geo::deg_to_rad(20.0),
                                      sim::geo::deg_to_rad(15.0), bw);
  CHECK(std::fabs(fp.centre_deg.x - 30.0) <= 1e-12);
  CHECK(std::fabs(fp.centre_deg.y - 20.0) <= 1e-12);
  CHECK(std::fabs(fp.semi_b_deg - sim::geo::rad_to_deg(0.005)) <= 1e-15);
  CHECK(std::fabs(fp.semi_e_deg - sim::geo::rad_to_deg(0.01)) <= 1e-15);
}

#if defined(GUI_DISPLAY_HAVE_RADAR)
TEST_CASE("TV-GUI-008 wedge edges on the BLAIR-PI two-way table (EQ-13-017)", "[gui_display][TV-GUI-008]") {
  using namespace sim::world::radar;
  const BeamwidthTable t = build_beamwidth_table(pattern_kappa(PatternVariant::BLAIR_PI), 4, 0);
  BeamwidthTables bw;
  bw.assign(t, t);
  struct Edge {
    double b_hat_deg;
    double width_deg;         // printed with 4 decimals
    double lo_deg, hi_deg;    // printed with 5 decimals (from the 4-decimal width)
    double width_tv_rad008;   // TV-RAD-008, 6 decimals
  };
  constexpr std::array<Edge, 3> edges{{{0.0, 1.5937, -0.79685, 0.79685, 1.593696},
                                       {30.0, 1.8402, 29.07990, 30.92010, 1.840247},
                                       {60.0, 3.1877, 58.40615, 61.59385, 3.187699}}};
  for (const Edge& e : edges) {
    INFO("b_hat = " << e.b_hat_deg << " deg");
    const double b = sim::geo::deg_to_rad(e.b_hat_deg);
    const WedgeGeometry w = wedge_geometry(120000.0, b, 0.0, 775.0, bw, 0.0, PpiRangeAxis::SLANT);
    const double width = sim::geo::rad_to_deg(w.width_rad);
    CHECK(std::fabs(width - e.width_deg) <= printed(4));
    CHECK(std::fabs(width - e.width_tv_rad008) <= printed(6));
    // The printed edges are b_hat +- (rounded width) / 2, so they can sit up to 2.5e-5 deg from the exact edges.
    CHECK(std::fabs(sim::geo::rad_to_deg(w.alpha_lo_rad) - e.lo_deg) <= 0.5 * printed(4) + printed(5));
    CHECK(std::fabs(sim::geo::rad_to_deg(w.alpha_hi_rad) - e.hi_deg) <= 0.5 * printed(4) + printed(5));
    // The edges are b_hat +- width / 2 exactly as EQ-13-017 writes them.
    CHECK(w.alpha_lo_rad == b - 0.5 * w.width_rad);
    CHECK(w.alpha_hi_rad == b + 0.5 * w.width_rad);
  }
}
#endif
