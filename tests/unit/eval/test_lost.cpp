// SPDX-License-Identifier: MIT
// tests/unit/eval/test_lost.cpp: TV-EVL-001 (two-way beamwidths), TV-EVL-002 (F1 cases A - I and J), TV-EVL-021
// (low-elevation ratio) and TV-EVL-028 (pointing error), CH11 11.13.1; the one-way beamwidth and the look cell of
// metric 88 (CH11 11.10.10).

#include <array>
#include <cmath>
#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <pharos/geo.hpp>

#include "core/records/codes.hpp"
#include "eval/lost.hpp"
#include "eval_fakes.hpp"

using Catch::Matchers::WithinAbs;
using namespace sim;
using namespace sim::eval;

namespace {

double rad2deg(double r) { return geo::rad_to_deg(r); }

}  // namespace

TEST_CASE("TV-EVL-001 MODEL and TEXT two-way beamwidths", "[TV][EVL][lost][TST-EVL-006]") {
  const BeamwidthLaw model(BwSource::MODEL, 1.6);
  const BeamwidthLaw text(BwSource::TEXT, 1.6);
  struct Row {
    double x_deg, model_rad, text_rad;
  };
  const std::array<Row, 8> rows = {{{0.0, 2.7815246333e-02, 2.7925268032e-02},
                                    {7.3, 2.8042549605e-02, 2.8153467580e-02},
                                    {15.0, 2.8796474948e-02, 2.8910364825e-02},
                                    {30.0, 3.2118361333e-02, 3.2245322031e-02},
                                    {45.0, 3.9337198379e-02, 3.9492292784e-02},
                                    {52.17, 4.5353351046e-02, 4.5531266617e-02},
                                    {60.0, 5.5635841895e-02, 5.5850536064e-02},
                                    {65.0, 5.5635841895e-02, 5.5850536064e-02}}};
  for (const Row& r : rows) {
    CAPTURE(r.x_deg);
    bool cm = false, ct = false;
    CHECK_THAT(model.width(evt::deg(r.x_deg), &cm), WithinAbs(r.model_rad, 1e-9));
    CHECK_THAT(text.width(evt::deg(r.x_deg), &ct), WithinAbs(r.text_rad, 1e-9));
    CHECK_THAT(model.width(evt::deg(-r.x_deg)), WithinAbs(r.model_rad, 1e-9));   // |x|
    CHECK(cm == (r.x_deg > 60.0));   // W-EVLBWCLAMP condition; the once-per-track record is in test_evaluator.cpp
    CHECK(ct == (r.x_deg > 60.0));
  }
  // The TEXT law passes both published values exactly: 1.6 deg / cos 60 deg = 3.2 deg.
  CHECK_THAT(rad2deg(text.width(evt::deg(60.0))), WithinAbs(3.2, 1e-9));
}

TEST_CASE("TV-EVL-002 F1 criterion cases A - I", "[TV][EVL][lost][TST-EVL-005]") {
  const geo::GeoConfig g = evt::test_geo();
  const BeamwidthLaw model(BwSource::MODEL, 1.6);
  const BeamwidthLaw text(BwSource::TEXT, 1.6);
  LostParams axis{};
  LostParams angular{};
  angular.variant = LostVariant::ANGULAR;
  namespace rec = core::records;
  struct Case {
    const char* name;
    double re, be, ee, rt, bt, et;
    double dr, db, de, gamma, thb, the;
    std::uint8_t axes;   // AXIS violated axes (MODEL)
    bool angular_lost, visible;
    double dn_axis;
    std::uint8_t text_axes;
    double dn_text;
  };
  constexpr std::uint8_t B = rec::kAxisB, E = rec::kAxisE, RR = rec::kAxisR;
  const std::array<Case, 9> cases = {{
      {"A", 80000, 0, 15, 80000, 1.59, 15, 0, 1.59, 0, 1.5358188, 1.5936962, 1.5936962, 0, false, false, 0.997681, 0,
       0.993750},
      {"B", 80000, 0, 15, 80000, 1.61, 15, 0, 1.61, 0, 1.5551372, 1.5936962, 1.5936962, B, false, false, 1.010230, B,
       1.006250},
      {"C", 80000, 0, 15, 80000, 0, 13.39, 0, 0, -1.61, 1.6100000, 1.5936962, 1.5936962, E, true, false, 1.010230, E,
       1.006250},
      {"D", 80000, 0, 15, 82362, 0, 15, 2362, 0, 0, 0, 1.5936962, 1.5936962, 0, false, false, 0.999788, 0, 0.999788},
      {"E", 80000, 0, 15, 82363, 0, 15, 2363, 0, 0, 0, 1.5936962, 1.5936962, RR, true, false, 1.000212, RR, 1.000212},
      {"F", 80000, 0, 15, 80000, 1.2, 16.2, 0, 1.2, 1.2, 1.6660728, 1.5936962, 1.5936962, 0, true, false, 0.752967, 0,
       0.750000},
      {"G", 60000, 45, 15, 60000, 47.26, 15, 0, 2.26, 0, 2.1829829, 2.2538554, 1.5936962, B, true, false, 1.002726, 0,
       0.998788},
      {"H", 40000, -10, 50, 40500, -10.5, 48.2, 500, -0.5, -1.8, 1.8295155, 1.6182819, 1.9455521, 0, true, false,
       0.925187, 0, 0.921546},
      {"I", 100000, 20, 5, 100600, 20.4, 5.3, 600, 0.4, 0.3, 0.4987088, 1.6959776, 1.6182819, 0, false, true, 0.253968,
       0, 0.253968},
  }};
  for (const Case& c : cases) {
    CAPTURE(c.name);
    const Vec<3> est = evt::be2enu(c.re, c.be, c.ee);
    const Vec<3> tru = evt::be2enu(c.rt, c.bt, c.et);
    const AngleErrors e = angle_errors(g.site, tru, est, model);
    CHECK_FALSE(e.r_min);
    CHECK_THAT(e.dr_m, WithinAbs(c.dr, 1e-6));
    CHECK_THAT(rad2deg(e.db_rad), WithinAbs(c.db, 1e-7));
    CHECK_THAT(rad2deg(e.de_rad), WithinAbs(c.de, 1e-7));
    CHECK_THAT(rad2deg(e.gamma_rad), WithinAbs(c.gamma, 1e-7));
    CHECK_THAT(rad2deg(e.thb_rad), WithinAbs(c.thb, 1e-7));
    CHECK_THAT(rad2deg(e.the_rad), WithinAbs(c.the, 1e-7));
    const LostResult ax = classify(e, axis);
    CHECK(ax.lost == (c.axes != 0));
    CHECK(ax.axes == c.axes);
    CHECK(ax.visible == c.visible);
    CHECK_THAT(ax.dn, WithinAbs(c.dn_axis, 1e-6));
    const LostResult an = classify(e, angular);
    CHECK(an.lost == c.angular_lost);
    CHECK(an.visible == c.visible);   // V uses the per-axis form in both variants (EQ-11-014)
    const LostResult tx = classify(angle_errors(g.site, tru, est, text), axis);
    CHECK(tx.axes == c.text_axes);
    CHECK_THAT(tx.dn, WithinAbs(c.dn_text, 1e-6));
  }
}

TEST_CASE("TV-EVL-002 case J: estimate within 1 m of the site", "[TV][EVL][lost][TST-EVL-005]") {
  const geo::GeoConfig g = evt::test_geo();
  const BeamwidthLaw model(BwSource::MODEL, 1.6);
  const Vec<3> est{{0.3, 0.4, 0.0}};
  const Vec<3> tru = evt::be2enu(80000.0, 1.59, 15.0);
  const AngleErrors e = angle_errors(g.site, tru, est, model);   // must not throw (no E-NUM)
  REQUIRE(e.r_min);
  CHECK_THAT(std::fabs(e.dr_m), WithinAbs(79999.5, 1e-6));
  for (const LostVariant v : {LostVariant::AXIS, LostVariant::ANGULAR}) {
    LostParams p{};
    p.variant = v;
    const LostResult r = classify(e, p);
    CHECK(r.lost);
    CHECK(r.axes == core::records::kAxisR);
    CHECK_FALSE(r.visible);
    CHECK_THAT(r.dn, WithinAbs(33.8622222222, 1e-9));
  }
}

TEST_CASE("TV-EVL-028 pointing error of EQ-11-020", "[TV][EVL][lost][TST-EVL-013]") {
  // Expected values as printed: eps_x rel 1e-10; beamwidths and nu within half a unit of the tenth decimal.
  const geo::GeoConfig g = evt::test_geo();
  const BeamwidthLaw model(BwSource::MODEL, kBwText0Deg);
  const world::radar::AntennaPattern pattern(world::radar::PatternVariant::BLAIR_PI,
                                             world::radar::AngleArg::BE_SEPARABLE,
                                             world::radar::PatternNorm::PUBLISHED, g.site);
  struct Row {
    const char* name;
    double r_hat, b_hat, e_hat, r, b, e;
    double eps_r, eps_x, thb, the, nu_b, nu_e, nu;
  };
  const std::array<Row, 3> rows = {{
      {"P1", 80000, 0, 15, 80150, 0.4, 15.3, -150, 683.981749008, 0.0278152463, 0.0278152463, -0.2509888615,
       -0.1882416461, 0.2509888615},
      {"P2", 60000, 30, 25, 59800, 31.2, 24.5, 200, 1251.396574736, 0.0321183613, 0.0282443467, -0.6520865373,
       0.3089696620, 0.6520865373},
      {"P3", 45000, -50, 40, 45020, -50.9, 41.1, -20, 1017.719433927, 0.0432738548, 0.0306907749, 0.3629896932,
       -0.6255502451, 0.6255502451},
  }};
  double a20 = 0.0, a21 = 0.0, a22 = 0.0;
  for (const Row& w : rows) {
    CAPTURE(w.name);
    const PointingError p = pointing_error(g.site, evt::be2enu(w.r, w.b, w.e), w.r_hat, evt::deg(w.b_hat),
                                           evt::deg(w.e_hat), model, pattern);
    CHECK_THAT(p.eps_r_m, WithinAbs(w.eps_r, 1e-8));
    CHECK_THAT(p.eps_x_m, Catch::Matchers::WithinRel(w.eps_x, 1e-10));
    CHECK_THAT(model.width(evt::deg(w.b_hat)), WithinAbs(w.thb, 5e-11));
    CHECK_THAT(model.width(evt::deg(w.e_hat) - g.site.tilt_rad), WithinAbs(w.the, 5e-11));
    CHECK_THAT(p.nu_b, WithinAbs(w.nu_b, 5e-11));
    CHECK_THAT(p.nu_e, WithinAbs(w.nu_e, 5e-11));
    CHECK_THAT(p.nu, WithinAbs(w.nu, 5e-11));
    CHECK_FALSE(p.clamped);
    a20 += p.eps_r_m * p.eps_r_m;
    a21 += p.eps_x_m * p.eps_x_m;
    a22 += p.nu;
  }
  // The three samples as one run: metric 20 a = 62 900, metric 21 a = 3 069 577.266429, metric 22 a = 1.5286256438.
  CHECK_THAT(a20, WithinAbs(62900.0, 1e-6));
  CHECK_THAT(a21, WithinAbs(3069577.266429, 5e-7));
  CHECK_THAT(a22, WithinAbs(1.5286256438, 5e-11));
}

TEST_CASE("TV-EVL-021 low-elevation exposure ratio", "[TV][EVL][lost]") {
  const BeamwidthLaw model(BwSource::MODEL, 1.6);
  const double eb = evt::deg(15.0);
  struct Row {
    double e_deg, width_deg;
    bool low;
  };
  const std::array<Row, 5> rows = {{{0.5, 1.6461300, true},
                                    {1.0, 1.6424857, true},
                                    {1.5, 1.6389820, true},
                                    {1.7, 1.6376196, false},
                                    {2.0, 1.6356175, false}}};
  int n_low = 0;
  for (const Row& r : rows) {
    CAPTURE(r.e_deg);
    CHECK_THAT(rad2deg(model.model_width(evt::deg(r.e_deg) - eb)), WithinAbs(r.width_deg, 1e-7));
    const bool low = low_elevation(evt::deg(r.e_deg), eb, model);
    CHECK(low == r.low);
    if (low) ++n_low;
  }
  CHECK(n_low == 3);   // phi = 3/5
}

TEST_CASE("metric 88: BLAIR-PI one-way beamwidth and the look cell (CH11 11.10.10, CH06 TV-RAD-008)", "[EVL][lost]") {
  const BeamwidthLaw model(BwSource::MODEL, 1.6);
  const BeamwidthLaw text(BwSource::TEXT, 1.6);
  // theta_1w of TV-RAD-008 (1e-5 deg), the argument |x| clamped to 60 deg, the same table for both sources.
  struct Width {
    double x_deg, width_deg;
  };
  const std::array<Width, 5> widths = {{{0.0, 2.224139}, {30.0, 2.568310}, {45.0, 3.145934}, {60.0, 4.452748},
                                        {65.0, 4.452748}}};
  for (const Width& w : widths) {
    CAPTURE(w.x_deg);
    CHECK_THAT(rad2deg(model.one_way_width(evt::deg(w.x_deg))), WithinAbs(w.width_deg, 1e-5));
    CHECK(model.one_way_width(evt::deg(-w.x_deg)) == model.one_way_width(evt::deg(w.x_deg)));
    CHECK(text.one_way_width(evt::deg(w.x_deg)) == model.one_way_width(evt::deg(w.x_deg)));
  }
  CHECK(model.one_way_width(evt::deg(65.0)) == model.one_way_width(evt::deg(60.0)));

  const geo::GeoConfig g = evt::test_geo();   // alpha_f = 0, e_b = 15 deg
  struct Row {
    double r_hat, b_hat, e_hat;   // command (m, deg, deg)
    double r, b, e;               // truth (m, deg, deg)
    bool inside;
  };
  const std::array<Row, 22> rows = {{
      // Command at broadside on both axes: half widths 1.11207 deg, gate half-length 775 m; the bounds are inclusive.
      {80000, 0, 15, 80000, 0, 15, true},
      {80000, 0, 15, 80774, 1.11, 16.11, true},
      {80000, 0, 15, 79226, -1.11, 13.89, true},
      {80000, 0, 15, 80776, 0, 15, false},
      {80000, 0, 15, 79224, 0, 15, false},
      {80000, 0, 15, 80000, 1.12, 15, false},
      {80000, 0, 15, 80000, -1.12, 15, false},
      {80000, 0, 15, 80000, 0, 16.12, false},
      {80000, 0, 15, 80000, 0, 13.88, false},
      // Broadside angles 30 deg (bearing) and 30 - 15 = 15 deg (elevation): half widths 1.284155 and 1.1513 deg.
      {60000, 30, 30, 60000, 31.28, 30, true},
      {60000, 30, 30, 60000, 31.29, 30, false},
      {60000, 30, 30, 60000, 28.72, 30, true},
      {60000, 30, 30, 60000, 28.71, 30, false},
      {60000, 30, 30, 60000, 30, 31.150, true},
      {60000, 30, 30, 60000, 30, 31.153, false},
      {60000, 30, 30, 60000, 30, 28.850, true},
      {60000, 30, 30, 60000, 30, 28.847, false},
      // A command beyond 60 deg reads the width of 60 deg: half width 2.226374 deg.
      {60000, 65, 15, 60000, 67.22, 15, true},
      {60000, 65, 15, 60000, 67.24, 15, false},
      // The bearing difference is wrapped (EQ-04-011): 179.5 deg to -179.6 deg is 0.9 deg.
      {60000, 179.5, 15, 60000, -179.6, 15, true},
      {60000, 179.5, 15, 60000, -177.0, 15, false},
      {60000, -179.5, 15, 60000, 179.6, 15, true},
  }};
  for (const Row& w : rows) {
    CAPTURE(w.r_hat, w.b_hat, w.e_hat, w.r, w.b, w.e);
    const LookCell cell = look_cell(g.site, w.r_hat, evt::deg(w.b_hat), evt::deg(w.e_hat), 775.0, model);
    CHECK(in_look_cell(g.site, evt::be2enu(w.r, w.b, w.e), cell) == w.inside);
  }
  const LookCell c0 = look_cell(g.site, 80000.0, 0.0, evt::deg(15.0), 775.0, model);
  CHECK(c0.gate_half_m == 775.0);
  CHECK_THAT(rad2deg(c0.half_b_rad), WithinAbs(1.1120695, 5e-6));
  CHECK_THAT(rad2deg(c0.half_e_rad), WithinAbs(1.1120695, 5e-6));
  const LookCell c60 = look_cell(g.site, 60000.0, evt::deg(60.0), evt::deg(15.0), 775.0, model);
  const LookCell c65 = look_cell(g.site, 60000.0, evt::deg(65.0), evt::deg(15.0), 775.0, model);
  CHECK(c65.half_b_rad == c60.half_b_rad);
  CHECK_THAT(rad2deg(c60.half_b_rad), WithinAbs(2.226374, 5e-6));
}
