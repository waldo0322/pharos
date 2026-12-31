// SPDX-License-Identifier: MIT
// CH04 MDL-GEO-EARTH-v1: curvature radii, Gauss sphere, sphere coordinates, local basis and the sphere
// approximation error. Test vectors TV-GEO-010, 015, 021, 022 (CH04 4.7.2).
#include <cmath>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/constants.hpp"
#include "core/geo/detail.hpp"
#include "geo_test_util.hpp"

using geotest::abs_close;
using geotest::d2r;
using geotest::r2d;
using geotest::vec;
using sim::Mat;
using sim::Vec;
namespace geo = sim::geo;

TEST_CASE("TV-GEO-010: curvature radii and Gauss sphere centre EQ-04-002, 021, 022", "[geo][earth][tv]") {
  struct Row {
    double lat, lon, h, m, n, rg, cx, cy, cz, cu;  // cu: up component of c_G^ENU = (0, 0, cu)
  };
  const Row rows[] = {
      {0, 0, 0, 6335439.327293, 6378137.000000, 6356752.314245, 21384.685755, 0, 0, -6356752.314245},
      {37, 127, 50, 6358550.520257, 6385883.238653, 6372202.224462, -6575.517452, 8726.006384, -17493.868896,
       -6372252.224462},
      {60, 0, 0, 6383453.857229, 6394209.173848, 6388829.252275, 2689.960786, 0, -32411.298973, -6388829.252275},
  };
  for (const Row& r : rows) {
    INFO("site " << r.lat << ", " << r.lon << ", " << r.h);
    const auto [m, n] = geo::curvature_radii(d2r(r.lat));
    CHECK(abs_close(m, r.m, 1e-6));
    CHECK(abs_close(n, r.n, 1e-6));
    const geo::Site s = geotest::site_deg(r.lat, r.lon, r.h);
    CHECK(abs_close(s.rg_m, r.rg, 1e-6));
    const Vec<3> c = geo::sphere_center_ecef(s);
    CHECK(abs_close(c.v[0], r.cx, 1e-6));
    CHECK(abs_close(c.v[1], r.cy, 1e-6));
    CHECK(abs_close(c.v[2], r.cz, 1e-6));
    // c_G^ENU = (0, 0, -(R_G + h_s)): the table value, and the ECEF centre seen from the site agrees
    const Vec<3> ce = geo::ecef_to_enu(s, c);
    CHECK(abs_close(ce.v[0], 0.0, 1e-6));
    CHECK(abs_close(ce.v[1], 0.0, 1e-6));
    CHECK(abs_close(ce.v[2], r.cu, 1e-6));
    CHECK(abs_close(ce.v[2], -(s.rg_m + r.h), 1e-6));
    // the sphere is tangent to the ellipsoid at the foot point: h_G of P0 is 0 (EQ-04-022)
    const geo::SphereCoords foot = geo::enu_to_sphere(s, vec(0.0, 0.0, -r.h));
    CHECK(abs_close(foot.h_g_m, 0.0, 1e-9));
  }
  // identity: R_G = b at phi = 0
  CHECK(abs_close(geotest::site_deg(0, 0, 0).rg_m, sim::constants::wgs84::b_m, 1e-6));
}

TEST_CASE("TV-GEO-022: sphere coordinates and local basis EQ-04-023, EQ-04-025", "[geo][earth][tv]") {
  struct Row {
    double lat, lon, h;
    double p[3];
    double hg, psi;
    double e[3], n[3];
  };
  const Row rows[] = {
      {37, 127, 50, {80000, 60000, 3000}, 3834.234460, 1.568436767132e-02,
       {0.999874813235, 0.009522339023, -0.012636570690}, {-0.009640080899, 0.999910382255, -0.009289580142}},
      {60, 0, 0, {0, 135000, 0}, 1426.158483, 2.112748789939e-02, {1, 0, 0}, {0, 0.999776822929, -0.021125916152}},
      {60, 0, 0, {-100000, -50000, 10000}, 10976.666639, 1.747069958568e-02,
       {0.999524837043, -0.026694102359, 0.015411847183}, {0.026569619897, 0.999613118182, 0.008226132598}},
  };
  for (const Row& r : rows) {
    INFO("site " << r.lat << ", " << r.lon << ", " << r.h << "  ENU " << r.p[0] << ", " << r.p[1] << ", " << r.p[2]);
    const geo::Site s = geotest::site_deg(r.lat, r.lon, r.h);
    const geo::SphereCoords sc = geo::enu_to_sphere(s, vec(r.p[0], r.p[1], r.p[2]));
    CHECK(abs_close(sc.h_g_m, r.hg, 1e-6));
    CHECK(abs_close(sc.psi_rad, r.psi, 1e-12));
    const Mat<3, 3> b = geo::local_basis(s, sc.u_hat);
    for (int i = 0; i < 3; ++i) {
      CHECK(abs_close(b.m[0][i], r.e[i], 1e-12));
      CHECK(abs_close(b.m[1][i], r.n[i], 1e-12));
      CHECK(b.m[2][i] == sc.u_hat.v[i]);
    }
    // right-handed: e x n = u
    const Vec<3> e{{b.m[0][0], b.m[0][1], b.m[0][2]}};
    const Vec<3> n{{b.m[1][0], b.m[1][1], b.m[1][2]}};
    const Vec<3> u = geo::detail::cross(e, n);
    for (int i = 0; i < 3; ++i) CHECK(abs_close(u.v[i], sc.u_hat.v[i], 1e-15));
  }
  // directly above the site the basis is the ENU axes (EQ-04-025 [D])
  const geo::Site s = geotest::site_deg(37, 127, 50);
  const geo::SphereCoords up = geo::enu_to_sphere(s, vec(0.0, 0.0, 5000.0));
  CHECK(up.psi_rad == 0.0);
  const Mat<3, 3> b = geo::local_basis(s, up.u_hat);
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) CHECK(abs_close(b.m[i][j], i == j ? 1.0 : 0.0, 1e-15));
}

TEST_CASE("EQ-04-023, EQ-04-024: sphere placement round trip (REQ-GEO-009 unit part)", "[geo][earth]") {
  // a constant-height great circle from the standard site: every point has h_G = 2000 m within 1e-6 m
  const geo::Site s = geotest::site_deg(0, 0, 0);
  double worst = 0.0;
  for (int i = 0; i <= 3600; ++i) {
    const double arc = 50.0 * i;  // 0 .. 180 km
    const Vec<3> p = geo::sphere_to_enu(s, arc, d2r(37.0), 2000.0);
    const geo::SphereCoords sc = geo::enu_to_sphere(s, p);
    worst = std::fmax(worst, std::fabs(sc.h_g_m - 2000.0));
    CHECK(abs_close(sc.psi_rad * s.rg_m, arc, 1e-6));  // s = R_G psi
  }
  INFO("max |h_G - 2000| " << worst);
  CHECK(worst <= 1e-6);
}

TEST_CASE("TV-GEO-021: Blair target 1 geometry (information)", "[geo][earth][tv]") {
  // The flat value uses the 80 km slant range as the horizontal distance.
  CHECK(abs_close(r2d(std::atan2(1260.0, 80000.0)), 0.902334, 1e-6));
  // curved: the arc distance whose slant range is 80 km, by bisection as in tv_geo_earth.py
  const geo::Site s = geotest::site_deg(0, 0, 0);
  double lo = 70000.0, hi = 80000.0, mid = 0.0;
  for (int it = 0; it < 100; ++it) {
    mid = 0.5 * (lo + hi);
    if (geo::enu_to_rbe(s, geo::sphere_to_enu(s, mid, 0.0, 1260.0)).range_m < 80000.0)
      lo = mid;
    else
      hi = mid;
  }
  const geo::Rbe m = geo::enu_to_rbe(s, geo::sphere_to_enu(s, mid, 0.0, 1260.0));
  INFO("arc " << mid << " m, E " << r2d(m.e_rad) << " deg");
  CHECK(abs_close(mid, 79982.678, 5e-4));
  CHECK(abs_close(r2d(m.e_rad), 0.541971, 1e-6));
}

TEST_CASE("TV-GEO-015: curvature drop and Gauss sphere error EQ-04-023, EQ-04-027", "[geo][earth][tv]") {
  struct Row {
    double lat, sph, ell_min, ell_max, max_diff, spread, max_h;
  };
  // 4.2.5 table; tolerance 1e-2 m on the maxima over azimuths 0 - 355 deg in 5 deg steps
  const Row rows[] = {
      {0, 1433.677, 1428.869, 1438.500, 4.823, 9.631, 4.821},
      {37, 1430.200, 1427.136, 1433.369, 3.169, 6.234, 3.168},
      {60, 1426.477, 1425.277, 1427.767, 1.290, 2.490, 1.290},
  };
  const double ell = 135e3;
  for (const Row& r : rows) {
    INFO("site latitude " << r.lat);
    const geo::Site s = geotest::site_deg(r.lat, 0.0, 0.0);
    const double rg = s.rg_m;
    const double d_sph = rg - std::sqrt(rg * rg - ell * ell);  // EQ-04-027
    CHECK(abs_close(d_sph, r.sph, 1e-2));
    double dmin = 1e30, dmax = -1e30, worst = 0.0, d_north = 0.0, d_south = 0.0;
    for (int az = 0; az < 360; az += 5) {
      const double a = d2r(static_cast<double>(az));
      // ellipsoid drop: depth below the tangent plane point (l sin a, l cos a, 0) where h = 0
      double lo = 0.0, hi = 5000.0;
      for (int it = 0; it < 200; ++it) {
        const double mid = 0.5 * (lo + hi);
        const Vec<3> pe = geo::enu_to_ecef(s, vec(ell * std::sin(a), ell * std::cos(a), -mid));
        if (geo::ecef_to_lla(pe).h_m > 0.0)
          lo = mid;
        else
          hi = mid;
      }
      const double d = 0.5 * (lo + hi);
      dmin = std::fmin(dmin, d);
      dmax = std::fmax(dmax, d);
      worst = std::fmax(worst, std::fabs(d - d_sph));
      if (az == 0) d_north = d;
      if (az == 180) d_south = d;
    }
    CHECK(abs_close(dmin, r.ell_min, 1e-2));
    CHECK(abs_close(dmax, r.ell_max, 1e-2));
    CHECK(abs_close(worst, r.max_diff, 1e-2));
    CHECK(abs_close(dmax - dmin, r.spread, 1e-2));
    if (r.lat == 37.0) {  // [D] north 1433.173 m, south 1433.369 m
      CHECK(abs_close(d_north, 1433.173, 1e-2));
      CHECK(abs_close(d_south, 1433.369, 1e-2));
    }
    // height column: EQ-04-024 point at arc 135 km and h_G, ellipsoid height by EQ-04-004
    double hmax = 0.0;
    for (int az = 0; az < 360; az += 5)
      for (double hg : {0.0, 1.0e4, 3.0e4, 1.0e5}) {
        const Vec<3> p = geo::sphere_to_enu(s, ell, d2r(static_cast<double>(az)), hg);
        const double h = geo::ecef_to_lla(geo::enu_to_ecef(s, p)).h_m;
        hmax = std::fmax(hmax, std::fabs(h - hg));
      }
    INFO("max |h - h_G| " << hmax);
    CHECK(abs_close(hmax, r.max_h, 1e-2));
  }
  // EQ-04-027: Delta E = l / (2 R_G) = 0.6084 deg at 135 km, latitude 0
  CHECK(abs_close(r2d(ell / (2.0 * geotest::site_deg(0, 0, 0).rg_m)), 0.6084, 5e-5));
}

TEST_CASE("EQ-04-025 domain at the latitude limit (4.2.3 [D])", "[geo][earth]") {
  // At latitude 85 deg the smallest sampled |k x u| on the 200 km circle is about 0.05598.
  const geo::Site s = geotest::site_deg(85.0, 0.0, 0.0);
  double worst = 1.0;
  for (int i = 0; i < 3600; ++i) {
    const Vec<3> p = geo::sphere_to_enu(s, 200e3, d2r(0.1 * i), 0.0);
    const geo::SphereCoords sc = geo::enu_to_sphere(s, p);
    const Vec<3> k{{s.r_en.m[0][2], s.r_en.m[1][2], s.r_en.m[2][2]}};
    worst = std::fmin(worst, geo::detail::norm(geo::detail::cross(k, sc.u_hat)));
    (void)geo::local_basis(s, sc.u_hat);  // inside the domain
  }
  INFO("min |k x u| " << worst);
  CHECK(abs_close(worst, 0.0560, 5e-5));
}

TEST_CASE("TV-GEO-022 extra: the local-basis threshold |k x u| >= 1e-3 (EQ-04-025 domain)", "[geo][earth][tv]") {
  // site latitude 85 deg, u = cos a k + sin a (1, 0, 0): |k x u| = sin a, as (1, 0, 0) is normal to k
  const geo::Site s = geotest::site_deg(85.0, 0.0, 0.0);
  const Vec<3> k{{s.r_en.m[0][2], s.r_en.m[1][2], s.r_en.m[2][2]}};
  auto u_hat = [&](double sin_a) {
    const double cos_a = std::sqrt(1.0 - sin_a * sin_a);
    return vec(cos_a * k.v[0] + sin_a, cos_a * k.v[1], cos_a * k.v[2]);
  };
  CHECK(geotest::domain_rule([&] { (void)geo::local_basis(s, u_hat(1.001e-3)); }).empty());
  CHECK(geotest::domain_rule([&] { (void)geo::local_basis(s, u_hat(0.999e-3)); }) == "GEO_BASIS_POLE");
  // just inside: e = k x (1, 0, 0) = (0, sin phi_s, -cos phi_s), and the basis is right-handed
  const Mat<3, 3> b = geo::local_basis(s, u_hat(1.001e-3));
  CHECK(abs_close(b.m[0][0], 0.0, 1e-12));
  CHECK(abs_close(b.m[0][1], k.v[2], 1e-12));
  CHECK(abs_close(b.m[0][2], -k.v[1], 1e-12));
  const Vec<3> e{{b.m[0][0], b.m[0][1], b.m[0][2]}};
  const Vec<3> n{{b.m[1][0], b.m[1][1], b.m[1][2]}};
  const Vec<3> u = geo::detail::cross(e, n);
  for (int i = 0; i < 3; ++i) CHECK(abs_close(u.v[i], b.m[2][i], 1e-12));
}
