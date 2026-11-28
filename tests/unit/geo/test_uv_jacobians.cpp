// SPDX-License-Identifier: MIT
// CH04 4.4: measurement Jacobian, inverse Jacobian, range rate and the UV Jacobian.
// Test vectors TV-GEO-006 - 009 (CH04 4.7.2). The measured central-difference errors are
// records (test_records.cpp).
#include <cmath>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "geo_measure.hpp"
#include "geo_test_util.hpp"

using geotest::bits;
using geotest::d2r;
using geotest::rel_close;
using geotest::vec;
using sim::Mat;
using sim::Vec;
namespace geo = sim::geo;

namespace {

// Element-wise relative difference of a numerical derivative to an analytic one; for an analytic 0
// the numerical value must be below abs_zero.
bool cd_close(double num, double ana, double rel, double abs_zero) {
  if (ana == 0.0) return std::fabs(num) <= abs_zero;
  return std::fabs(num - ana) <= rel * std::fabs(ana);
}

}  // namespace

TEST_CASE("TV-GEO-006: measurement Jacobian EQ-04-031", "[geo][jacobian][tv]") {
  struct Row {
    double p[3];
    double j[3][3];
  };
  const Row rows[] = {
      {{30000, 80000, 5000},
       {{3.505237427022e-01, 9.347299805392e-01, 5.842062378370e-02},
        {1.095890410959e-05, -4.109589041096e-06, 0},
        {-2.396747041559e-07, -6.391325444157e-07, 1.166416893559e-05}}},
      {{-60000, 50000, 12000},
       {{-7.593111953288e-01, 6.327593294407e-01, 1.518622390658e-01},
        {8.196721311475e-06, 9.836065573770e-06, 0},
        {1.476402202942e-06, -1.230335169118e-06, 1.250840755270e-05}}},
      {{5000, 20000, 70000},
       {{6.851887098275e-02, 2.740754839310e-01, 9.592641937585e-01},
        {4.705882352941e-05, -1.176470588235e-05, 0},
        {-3.188261737567e-06, -1.275304695027e-05, 3.871460681331e-06}}},
  };
  const geo::Site s = geotest::site_deg(0.0, 0.0, 0.0);
  for (const Row& r : rows) {
    INFO("ENU " << r.p[0] << ", " << r.p[1] << ", " << r.p[2]);
    const Vec<3> p = vec(r.p[0], r.p[1], r.p[2]);
    const Mat<3, 3> h = geo::jac_rbe_wrt_enu(p);
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) CHECK(rel_close(h.m[i][j], r.j[i][j], 1e-10));
    // central differences, step 1 m
    const Mat<3, 3> num = geotest::cd_jac_rbe_wrt_enu(s, p);
    INFO("max element-wise relative difference to central differences " << geotest::worst_rel(num, h));
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) CHECK(cd_close(num.m[i][j], h.m[i][j], 1e-6, 1e-15));
  }
  // extra judgement: zenith
  CHECK(geotest::domain_rule([] { (void)geo::jac_rbe_wrt_enu(vec(0.0, 0.0, 5000.0)); }) == "GEO_ZENITH");
}

TEST_CASE("TV-GEO-007: inverse Jacobian EQ-04-032", "[geo][jacobian][tv]") {
  struct Row {
    double r, b, e, af;
    double j[3][3];
  };
  const Row rows[] = {
      {90000, 20, 3, 0,
       {{3.415514166060e-01, 8.445643242370e+04, -1.610995612977e+03},
        {9.384048047077e-01, -3.073962749454e+04, -4.426174069494e+03},
        {5.233595624294e-02, 0, 8.987665812791e+04}}},
      {50000, -55, 60, 30,
       {{-2.113091308703e-01, 2.265769467592e+04, 1.829990753853e+04},
        {4.531538935183e-01, 1.056545654352e+04, -3.924427836107e+04},
        {8.660254037844e-01, 0, 2.500000000000e+04}}},
  };
  for (const Row& r : rows) {
    INFO("(r, B, E, alpha_f) = " << r.r << ", " << r.b << ", " << r.e << ", " << r.af);
    const geo::Site s = geotest::site_deg(0.0, 0.0, 0.0, r.af);
    const geo::Rbe m{r.r, d2r(r.b), d2r(r.e)};
    const Mat<3, 3> j = geo::jac_enu_wrt_rbe(s, m);
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b < 3; ++b) CHECK(rel_close(j.m[a][b], r.j[a][b], 1e-10));
    // J_rBE H_p = I at the same point (inverse pair)
    const Mat<3, 3> h = geo::jac_rbe_wrt_enu(geo::rbe_to_enu(s, m));
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b < 3; ++b) {
        const double prod = (j.m[a][0] * h.m[0][b] + j.m[a][1] * h.m[1][b]) + j.m[a][2] * h.m[2][b];
        CHECK(std::fabs(prod - (a == b ? 1.0 : 0.0)) <= 1e-12);
      }
  }
}

TEST_CASE("TV-GEO-008: range rate EQ-04-033", "[geo][rates][tv]") {
  const Vec<3> p = vec(30000.0, 80000.0, 5000.0);
  const Vec<3> v = vec(-200.0, -250.0, 10.0);
  const double rdot = geo::range_rate(p, v);
  CHECK(rel_close(rdot, -303.203037437396, 1e-12));
  // position central difference (+-1 ms) within relative 1e-8
  const geo::Site s = geotest::site_deg(0.0, 0.0, 0.0);
  const double dt = 1e-3;
  const geo::Rbe a = geo::enu_to_rbe(s, vec(p.v[0] + v.v[0] * dt, p.v[1] + v.v[1] * dt, p.v[2] + v.v[2] * dt));
  const geo::Rbe b = geo::enu_to_rbe(s, vec(p.v[0] - v.v[0] * dt, p.v[1] - v.v[1] * dt, p.v[2] - v.v[2] * dt));
  CHECK(rel_close((a.range_m - b.range_m) / (2.0 * dt), rdot, 1e-8));
  // zenith: range_rate = -100 m/s exactly
  CHECK(geo::range_rate(vec(0.0, 0.0, 5000.0), vec(10.0, 0.0, -100.0)) == -100.0);
}

TEST_CASE("TV-GEO-009: UV -> BE Jacobian EQ-04-035, e_b = 15 deg", "[geo][jacobian][tv]") {
  struct Row {
    double u, v, af;
    double j[2][2];
  };
  const Row rows[] = {
      {0.3, 0.1, 0.0, {{1.112310714483, 0.1225339154234}, {-0.08710215068781, 0.9989264477054}}},
      {-0.6, 0.5, 25.0, {{1.763277099398, -1.059556108605}, {0.3252550872562, 0.9923884976018}}},
  };
  for (const Row& r : rows) {
    INFO("(u, v, alpha_f) = " << r.u << ", " << r.v << ", " << r.af);
    const geo::Site s = geotest::site_deg(0.0, 0.0, 0.0, r.af);
    const Mat<2, 2> j = geo::jac_be_wrt_uv(s, r.u, r.v);
    for (int a = 0; a < 2; ++a)
      for (int b = 0; b < 2; ++b) CHECK(rel_close(j.m[a][b], r.j[a][b], 1e-10));
    // central differences of EQ-04-016, step 1e-5, within relative 1e-6
    const Mat<2, 2> num = geotest::cd_jac_be_wrt_uv(s, r.u, r.v);
    INFO("central difference relative " << geotest::worst_rel(num, j));
    for (int a = 0; a < 2; ++a)
      for (int b = 0; b < 2; ++b) CHECK(rel_close(num.m[a][b], j.m[a][b], 1e-6));
  }
  CHECK(geotest::domain_rule([] { (void)geo::jac_be_wrt_uv(geotest::site_deg(0, 0, 0), 0.8, 0.6); }) ==
        "GEO_UV_EDGE");
}
