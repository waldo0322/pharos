// SPDX-License-Identifier: MIT
// TV-GUI-012 (EQ-13-024 - EQ-13-027, EQ-13-030) and TV-GUI-013 (EQ-13-028).
//
// TV-GUI-012 states a relative tolerance of 1e-9. Values the TV prints in full precision are compared at that
// tolerance; values printed with 6 or 9 decimals (gamma_P, semi-axes, angles, vertices) are compared at their printed
// rounding, because 6 decimals are coarser than 1e-9 relative. Full-precision references for
// the GROUND ellipse come from the generator's own formulas.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <optional>

#include <pharos/geo.hpp>

#include "core/constants.hpp"
#include "gui/display/predict.hpp"

using namespace sim::gui::display;
using sim::Mat;
using sim::Vec;
using sim::gui::PpiRangeAxis;
using sim::gui::TrackPredict;

namespace {

bool rel_close(double a, double b, double rel = 1e-9) { return std::fabs(a - b) <= rel * std::fabs(b); }
double printed(int decimals) { return 0.5 * std::pow(10.0, -decimals) + 1e-12; }

std::array<double, 6> tv_x() { return {50000.0, 80000.0, 3000.0, -200.0, 150.0, 0.0}; }

std::array<double, 21> tv_p() {
  double full[6][6] = {};
  const double pp[3][3] = {{400.0, 120.0, 0.0}, {120.0, 900.0, 0.0}, {0.0, 0.0, 2500.0}};
  const double pv[3] = {30.0, 20.0, 10.0};
  const double vv[3] = {100.0, 64.0, 25.0};
  for (int i = 0; i < 3; ++i) {
    for (int j = 0; j < 3; ++j) full[i][j] = pp[i][j];
    full[i][3 + i] = pv[i];
    full[3 + i][i] = pv[i];
    full[3 + i][3 + i] = vv[i];
  }
  std::array<double, 21> ut{};
  for (int i = 0; i < 6; ++i) {
    for (int j = i; j < 6; ++j) ut[static_cast<std::size_t>(cov_index(i, j))] = full[i][j];
  }
  return ut;
}

DisplayPrediction tv_prediction() {
  return predict_display(tv_x(), tv_p(), 10000000, 10750000, TrackPredict::CV);
}

constexpr double kGamma95 = 2.447746830680816;  // sqrt(-2 ln(1 - 0.95)), out_chk_tv_precision.txt

}  // namespace

TEST_CASE("EQ-12-005 covariance index", "[gui_display]") {
  CHECK(cov_index(0, 0) == 0);
  CHECK(cov_index(0, 5) == 5);
  CHECK(cov_index(1, 1) == 6);
  CHECK(cov_index(5, 5) == 20);
  CHECK(cov_index(3, 1) == cov_index(1, 3));
}

TEST_CASE("TV-GUI-012 display prediction (EQ-13-024)", "[gui_display][TV-GUI-012]") {
  const DisplayPrediction d = tv_prediction();
  CHECK(d.delta_s == 0.75);
  CHECK(d.p_d.v[0] == 49850.0);
  CHECK(d.p_d.v[1] == 80112.5);
  CHECK(d.p_d.v[2] == 3000.0);
  CHECK(d.p_d_pp.m[0][0] == 501.25);
  CHECK(d.p_d_pp.m[0][1] == 120.0);
  CHECK(d.p_d_pp.m[1][0] == 120.0);
  CHECK(d.p_d_pp.m[1][1] == 966.0);
  CHECK(d.p_d_pp.m[2][2] == 2500.0 + 0.75 * 20.0 + 0.5625 * 25.0);
  // GuiParams::track_predict = NONE and a negative Delta give Delta = 0.
  const DisplayPrediction none = predict_display(tv_x(), tv_p(), 10000000, 10750000, TrackPredict::NONE);
  CHECK(none.delta_s == 0.0);
  CHECK(none.p_d.v[0] == 50000.0);
  CHECK(none.p_d_pp.m[0][0] == 400.0);
  const DisplayPrediction late = predict_display(tv_x(), tv_p(), 10750000, 10000000, TrackPredict::CV);
  CHECK(late.delta_s == 0.0);
  CHECK(late.p_d.v[1] == 80000.0);
}

TEST_CASE("TV-GUI-012 GROUND ellipse (EQ-13-025)", "[gui_display][TV-GUI-012]") {
  const double g = gamma_p(0.95);
  CHECK(rel_close(g, kGamma95, 1e-15));
  CHECK(std::fabs(g - 2.447747) <= printed(6));
  const std::optional<Ellipse> e = ground_ellipse(tv_prediction(), g);
  REQUIRE(e.has_value());
  CHECK(rel_close(e->l1, 995.1553818392808));
  CHECK(rel_close(e->l2, 472.0946181607192));
  CHECK(rel_close(sim::geo::rad_to_deg(e->phi_rad), 76.34393395860681));
  CHECK(rel_close(e->semi_major, 77.2168258163579));
  CHECK(rel_close(e->semi_minor, 53.1840029293624));
  CHECK(std::fabs(e->l1 - 995.155382) <= printed(6));
  CHECK(std::fabs(e->l2 - 472.094618) <= printed(6));
  CHECK(std::fabs(sim::geo::rad_to_deg(e->phi_rad) - 76.343934) <= printed(6));
  CHECK(std::fabs(e->semi_major - 77.216826) <= printed(6));
  CHECK(std::fabs(e->semi_minor - 53.184003) <= printed(6));
  CHECK(e->centre.x == 49850.0);
  CHECK(e->centre.y == 80112.5);
}

TEST_CASE("TV-GUI-012 SLANT Jacobian and ellipse (EQ-13-026)", "[gui_display][TV-GUI-012]") {
  const DisplayPrediction d = tv_prediction();
  const std::optional<Mat<2, 3>> j = slant_jacobian(d.p_d);
  REQUIRE(j.has_value());
  const double jx[2][3] = {{1.0002232996547413, -0.00045322345657644407, 0.016789158444009893},
                           {-0.00045322345657644407, 0.999776955562506, 0.026981373236624723}};
  for (int r = 0; r < 2; ++r) {
    for (int c = 0; c < 3; ++c) CHECK(rel_close(j->m[r][c], jx[r][c]));
  }
  // Central differences of the SLANT map (step 1 m) agree; the TV quotes a largest difference of 7.8e-12.
  double worst = 0.0;
  for (int c = 0; c < 3; ++c) {
    Vec<3> a = d.p_d;
    Vec<3> b = d.p_d;
    a.v[c] += 1.0;
    b.v[c] -= 1.0;
    const std::optional<Vec2d> fa = ppi_plane(a, PpiRangeAxis::SLANT, 0.0);
    const std::optional<Vec2d> fb = ppi_plane(b, PpiRangeAxis::SLANT, 0.0);
    REQUIRE(fa.has_value());
    REQUIRE(fb.has_value());
    worst = std::fmax(worst, std::fabs((fa->x - fb->x) / 2.0 - j->m[0][c]));
    worst = std::fmax(worst, std::fabs((fa->y - fb->y) / 2.0 - j->m[1][c]));
  }
  CHECK(worst <= 1e-10);
  // At the posterior position the Jacobian differs by up to 5.6e-5: the TV requires p_d.
  const std::optional<Mat<2, 3>> jp = slant_jacobian(Vec<3>{{50000.0, 80000.0, 3000.0}});
  REQUIRE(jp.has_value());
  double dmax = 0.0;
  for (int r = 0; r < 2; ++r) {
    for (int c = 0; c < 3; ++c) dmax = std::fmax(dmax, std::fabs(jp->m[r][c] - j->m[r][c]));
  }
  CHECK(rel_close(dmax, 5.625894656169014e-05, 1e-6));

  const std::optional<Ellipse> e = slant_ellipse(d, kGamma95, 0.0);
  REQUIRE(e.has_value());
  CHECK(rel_close(e->sxx, 502.07816502617453));
  CHECK(rel_close(e->sxy, 120.48075563510295));
  CHECK(rel_close(e->syy, 967.3016233929544));
  CHECK(std::fabs(e->semi_major - 77.274844) <= printed(6));
  CHECK(std::fabs(e->semi_minor - 53.219690) <= printed(6));
  CHECK(std::fabs(sim::geo::rad_to_deg(e->phi_rad) - 76.309099) <= printed(6));
  CHECK(rel_close(e->centre.x, 49875.190098955914));
  CHECK(rel_close(e->centre.y, 80152.9822829008));
  // ppi_ellipse dispatches on the axis.
  const std::optional<Ellipse> pg = ppi_ellipse(d, kGamma95, PpiRangeAxis::GROUND, 0.0);
  const std::optional<Ellipse> ps = ppi_ellipse(d, kGamma95, PpiRangeAxis::SLANT, 0.0);
  REQUIRE(pg.has_value());
  REQUIRE(ps.has_value());
  CHECK(pg->sxx == 501.25);
  CHECK(ps->sxx == e->sxx);
}

TEST_CASE("TV-GUI-012 C-scope ellipse (EQ-13-027)", "[gui_display][TV-GUI-012]") {
  const DisplayPrediction d = tv_prediction();
  const std::optional<std::array<double, 3>> q = be_covariance(d.p_d, d.p_d_pp);
  REQUIRE(q.has_value());
  CHECK(rel_close((*q)[0], 5.877942788721112e-08));
  CHECK(rel_close((*q)[1], 5.546199168793569e-10));
  CHECK(rel_close((*q)[2], 2.836009600634655e-07));
  const std::optional<Ellipse> e = cscope_ellipse(d, kGamma95, 0.0);
  REQUIRE(e.has_value());
  CHECK(std::fabs(e->semi_major - 0.074687) <= printed(6));
  CHECK(std::fabs(e->semi_minor - 0.034001) <= printed(6));
  CHECK(std::fabs(sim::geo::rad_to_deg(e->phi_rad) - 89.858656) <= printed(6));
  CHECK(rel_close(e->centre.x, 31.89193751979947));  // B of p_d (deg), the same as the B-scope centre
}

TEST_CASE("TV-GUI-012 B-scope ellipse and vertices (EQ-13-030)", "[gui_display][TV-GUI-012]") {
  const DisplayPrediction d = tv_prediction();
  const std::optional<std::array<double, 3>> q = br_covariance(d.p_d, d.p_d_pp);
  REQUIRE(q.has_value());
  CHECK(rel_close((*q)[0], 1.9296147911819408e-4));
  CHECK(rel_close((*q)[1], -9.435269919968531e-5));
  CHECK(rel_close((*q)[2], 9.455354606240421e-4));
  const std::optional<Ellipse> e = bscope_ellipse(d, kGamma95, 0.0);
  REQUIRE(e.has_value());
  CHECK(rel_close(e->l1, 9.571844584776889e-4));
  CHECK(rel_close(e->l2, 1.813124812645473e-4));
  CHECK(rel_close(e->centre.x, 31.89193751979947));
  CHECK(rel_close(e->centre.y, 94.40357597172894));
  const Vec2d v0 = ellipse_vertex(*e, 0);
  const Vec2d v16 = ellipse_vertex(*e, 16);
  CHECK(std::fabs(v0.x - 31.901216785) <= printed(9));
  CHECK(std::fabs(v0.y - 94.328417260) <= printed(9));
  CHECK(std::fabs(v16.x - 31.924648636) <= printed(9));
  CHECK(std::fabs(v16.y - 94.407614560) <= printed(9));
  // 13.4.6 eigenvector sign rule: e1 first component positive, e2 = (-e1_y, e1_x).
  CHECK(e->e1.x > 0.0);
  CHECK(e->e2.x == -e->e1.y);
  CHECK(e->e2.y == e->e1.x);
  // The polygon closes: vertex 64 is vertex 0.
  const Vec2d v64 = ellipse_vertex(*e, 64);
  CHECK(std::fabs(v64.x - v0.x) <= 1e-12);
  CHECK(std::fabs(v64.y - v0.y) <= 1e-12);
}

TEST_CASE("EQ-13-025 ellipse limits", "[gui_display]") {
  CHECK(!ellipse_from_cov(0.0, 0.0, 0.0, kGamma95, Vec2d{}).has_value());    // lambda_1 <= 0
  CHECK(!ellipse_from_cov(-1.0, 0.0, -2.0, kGamma95, Vec2d{}).has_value());
  CHECK(!ellipse_from_cov(std::nan(""), 0.0, 1.0, kGamma95, Vec2d{}).has_value());
  const std::optional<Ellipse> flat = ellipse_from_cov(4.0, 2.0, 1.0, 1.0, Vec2d{});  // singular: lambda_2 ~ 0
  REQUIRE(flat.has_value());
  CHECK(flat->l2 >= 0.0);
  CHECK(std::fabs(flat->l1 - 5.0) <= 1e-12);
  const std::optional<Ellipse> tall = ellipse_from_cov(1.0, 0.0, 9.0, 1.0, Vec2d{});  // axis-aligned, Y major
  REQUIRE(tall.has_value());
  CHECK(tall->e1.x == 0.0);
  CHECK(tall->e1.y == 1.0);
  CHECK(tall->semi_major == 3.0);
  CHECK(tall->semi_minor == 1.0);
  const std::optional<Ellipse> neg0 = ellipse_from_cov(1.0, -0.0, 9.0, 1.0, Vec2d{});  // -0 gives the same axes
  REQUIRE(neg0.has_value());
  CHECK(neg0->e1.y == 1.0);
  // rho < 1 m: no SLANT ellipse; zenith: no scope ellipse (GEO_ZENITH), and no throw.
  DisplayPrediction z;
  z.p_d = Vec<3>{{0.0, 0.001, 5000.0}};  // rho = 1e-3 m < 1 m, and < 1e-6 r (GEO_ZENITH)
  z.p_d_pp.m[0][0] = z.p_d_pp.m[1][1] = z.p_d_pp.m[2][2] = 100.0;
  CHECK(!slant_jacobian(z.p_d).has_value());
  CHECK(!slant_ellipse(z, kGamma95, 0.0).has_value());
  CHECK(!cscope_ellipse(z, kGamma95, 0.0).has_value());
  CHECK(!bscope_ellipse(z, kGamma95, 0.0).has_value());
  CHECK(ground_ellipse(z, kGamma95).has_value());
}

TEST_CASE("PPI velocity leader end", "[gui_display]") {
  const DisplayPrediction d = tv_prediction();
  const std::optional<Vec2d> g = ppi_leader_end(d, 30.0, PpiRangeAxis::GROUND, 0.0);
  REQUIRE(g.has_value());
  CHECK(g->x == 49850.0 - 200.0 * 30.0);
  CHECK(g->y == 80112.5 + 150.0 * 30.0);
  const std::optional<Vec2d> s = ppi_leader_end(d, 30.0, PpiRangeAxis::SLANT, 0.0);
  const std::optional<Vec2d> s_ref = ppi_plane(Vec<3>{{43850.0, 84612.5, 3000.0}}, PpiRangeAxis::SLANT, 0.0);
  REQUIRE(s.has_value());
  REQUIRE(s_ref.has_value());
  CHECK(s->x == s_ref->x);
  CHECK(s->y == s_ref->y);
}

TEST_CASE("TV-GUI-013 truth extrapolation bound (EQ-13-028)", "[gui_display][TV-GUI-013]") {
  const double g0 = sim::constants::g0_mps2;
  struct Row {
    double g_mult;
    double a_printed;
    double b_short;  // Delta_m = 0.0167 s
    double b_long;   // Delta_m = 0.05 s
  };
  constexpr std::array<Row, 3> rows{{{7.0, 68.64655, 0.009572, 0.085808},
                                     {11.0, 107.87315, 0.015042, 0.134841},
                                     {2.0, 19.61330, 0.002735, 0.024517}}};
  for (const Row& r : rows) {
    const double a = r.g_mult * g0;
    INFO("a_max = " << r.g_mult << " g0");
    CHECK(std::fabs(a - r.a_printed) <= printed(5));
    CHECK(std::fabs(truth_extrapolation_bound_m(a, 0.0167) - r.b_short) <= 1e-6);
    CHECK(std::fabs(truth_extrapolation_bound_m(a, 0.05) - r.b_long) <= 1e-6);
  }
  // 0.135 m on a 375 m/px view is 3.6e-4 px.
  CHECK(std::fabs(truth_extrapolation_bound_m(11.0 * g0, 0.05) / 375.0 - 3.596e-4) <= 5e-8);
  // The extrapolated position itself.
  const Vec<3> p_m{{1000.0, 2000.0, 300.0}};
  const Vec<3> v_m{{100.0, -50.0, 2.0}};
  const Vec<3> p = extrapolate_truth(p_m, v_m, 10000000, 10050000, true);
  const double dt = sim::to_seconds(10050000) - sim::to_seconds(10000000);  // sec() of each time, then subtract
  CHECK(p.v[0] == 1000.0 + 100.0 * dt);
  CHECK(p.v[1] == 2000.0 + -50.0 * dt);
  CHECK(p.v[2] == 300.0 + 2.0 * dt);
  CHECK(std::fabs(p.v[0] - 1005.0) <= 1e-9);
  const Vec<3> q = extrapolate_truth(p_m, v_m, 10000000, 10050000, false);
  CHECK(q.v[0] == 1000.0);
  // From the truth.csv cells of a TruthRow.
  sim::gui::TruthRow row;
  row.cells.fill(sim::gui::kEmptyFloatCell);
  row.cells[0] = sim::gui::cell_int(0);
  row.cells[1] = sim::gui::cell_int(10000000);
  row.cells[2] = sim::gui::cell_int(4);
  for (int i = 0; i < 3; ++i) {
    row.cells[static_cast<std::size_t>(3 + i)] = sim::gui::cell_float(p_m.v[i]);
    row.cells[static_cast<std::size_t>(6 + i)] = sim::gui::cell_float(v_m.v[i]);
  }
  const std::optional<Vec<3>> tp = truth_display_position(row.cells.data(), 10050000, true);
  REQUIRE(tp.has_value());
  CHECK(tp->v[0] == p.v[0]);
  CHECK(tp->v[1] == p.v[1]);
  row.cells[7] = sim::gui::kEmptyFloatCell;
  CHECK(!truth_display_position(row.cells.data(), 10050000, true).has_value());
}

TEST_CASE("EQ-13-024 from a snapshot track row", "[gui_display]") {
  sim::gui::TrackRow t;
  t.x_upd = tv_x();
  t.p_upd = tv_p();
  t.t_last_update_us = 10000000;
  const DisplayPrediction d = predict_display(t, 10750000, TrackPredict::CV);
  CHECK(d.p_d.v[0] == 49850.0);
  CHECK(d.p_d_pp.m[1][1] == 966.0);
  // Replay INIT track without posterior columns: NaN position, no ellipse, no plane point.
  t.x_upd.fill(std::nan(""));
  const DisplayPrediction n = predict_display(t, 10750000, TrackPredict::CV);
  CHECK(!ppi_plane(n.p_d, PpiRangeAxis::SLANT, 0.0).has_value());
  CHECK(!ppi_plane(n.p_d, PpiRangeAxis::GROUND, 0.0).has_value());
  CHECK(!slant_ellipse(n, kGamma95, 0.0).has_value());
  CHECK(!ground_ellipse(n, kGamma95).has_value());
  CHECK(!cscope_ellipse(n, kGamma95, 0.0).has_value());
}
