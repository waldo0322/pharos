// SPDX-License-Identifier: MIT
// CH04 MDL-GEO-FRAMES-v1: constants, LLA/ECEF/ENU/BE/FACE/UV, Blair figure axes and off-axis angles.
// Test vectors TV-GEO-001 - 005, 017, 018 and 020 (CH04 4.7.2) and the unit parts of REQ-GEO-001,
// REQ-GEO-003 and REQ-GEO-004. The bit records of these functions are in test_records.cpp.
#include <cmath>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/constants.hpp"
#include "core/geo/detail.hpp"
#include "core/rng/key.hpp"
#include "geo_measure.hpp"
#include "geo_test_util.hpp"
#include <pharos/rng.hpp>

using geotest::abs_close;
using geotest::bits;
using geotest::d2r;
using geotest::r2d;
using geotest::vec;
using sim::Vec;
namespace geo = sim::geo;
namespace wgs84 = sim::constants::wgs84;

TEST_CASE("EQ-04-001, EQ-04-012: derived constants", "[geo][frames]") {
  // [D] values of EQ-04-001 (tv_geo_frames.py) and the K_d2r literal of EQ-04-012, bit for bit.
  CHECK(bits(wgs84::e2) == bits(0.0066943799901413165));
  CHECK(bits(wgs84::b_m) == bits(6356752.314245179));
  CHECK(bits(sim::constants::K_D2R) == bits(0.017453292519943295));
  // the same bits when evaluated at run time from the INF-CONST-v1 values
  volatile double inv_f = wgs84::inv_f;
  volatile double a = wgs84::a_m;
  volatile double pi = sim::constants::PI;
  const double f = 1.0 / inv_f;
  CHECK(bits(f) == bits(wgs84::f));
  CHECK(bits(f * (2.0 - f)) == bits(wgs84::e2));
  CHECK(bits(a * (1.0 - f)) == bits(wgs84::b_m));
  CHECK(bits(pi / 180.0) == bits(sim::constants::K_D2R));
  // deg_to_rad and rad_to_deg use that one constant (EQ-04-012)
  CHECK(bits(geo::deg_to_rad(1.0)) == bits(sim::constants::K_D2R));
  CHECK(geo::rad_to_deg(sim::constants::K_D2R) == 1.0);
  // pole radius a / sqrt(1 - e2) = M = N at +-pi/2 (EQ-04-002 check value)
  const auto [mp, np] = geo::curvature_radii(sim::constants::PI / 2.0);
  const double pole = wgs84::a_m / std::sqrt(1.0 - wgs84::e2);
  CHECK(std::fabs(mp - pole) <= 1e-8);
  CHECK(std::fabs(np - pole) <= 1e-8);
}

TEST_CASE("TV-GEO-017: azimuth wrap EQ-04-011, bit exact", "[geo][frames][tv][TST-GEO-005]") {
  const double pi = sim::constants::PI;
  CHECK(bits(geo::wrap_pi(pi)) == bits(3.141592653589793));
  CHECK(bits(geo::wrap_pi(-pi)) == bits(3.141592653589793));
  CHECK(bits(geo::wrap_pi(3.0 * pi)) == bits(3.141592653589793));
  CHECK(bits(geo::wrap_pi(-190.0 * sim::constants::K_D2R)) == bits(2.96705972839036));
  // other inputs are unchanged inside (-pi, pi]
  CHECK(bits(geo::wrap_pi(1.0)) == bits(1.0));
  CHECK(bits(geo::wrap_pi(-0.0)) == bits(-0.0));
  CHECK(bits(geo::wrap_pi(std::nextafter(-pi, 0.0))) == bits(std::nextafter(-pi, 0.0)));
}

TEST_CASE("TV-GEO-018: deg -> rad EQ-04-012, bit exact", "[geo][frames][tv][TST-GEO-007]") {
  CHECK(bits(geo::deg_to_rad(60.0)) == bits(1.0471975511965976));
  CHECK(bits(geo::deg_to_rad(75.0)) == bits(1.3089969389957472));
  CHECK(bits(geo::deg_to_rad(15.0)) == bits(0.2617993877991494));
  CHECK(bits(geo::deg_to_rad(-45.0)) == bits(-0.7853981633974483));
  CHECK(bits(geo::deg_to_rad(0.9)) == bits(0.015707963267948967));
  // display path only: the deg -> rad -> deg round trip is not exact in binary64 (one ulp below 60
  // here), one reason why REQ-GEO-007 forbids rad -> deg -> rad round trips during a run
  CHECK(geo::rad_to_deg(geo::deg_to_rad(60.0)) == std::nextafter(60.0, 0.0));
}

TEST_CASE("TV-GEO-001: LLA -> ECEF EQ-04-003", "[geo][frames][tv][TST-GEO-002]") {
  struct Row {
    double lat, lon, h, x, y, z;
  };
  const Row rows[] = {
      {0, 0, 0, 6378137.000000, 0.000000, 0.000000},
      {90, 0, 0, 0.000000, 0.000000, 6356752.314245},
      {37, 127, 100, -3069300.539111, 4073099.386424, 3817453.341850},
      {-33.5, -70.25, 2500, 1799796.577647, -5012848.672391, -3501714.130486},
      {60, 10, 30000, 3163305.500689, 557776.107995, 5526457.896052},
      {45, 179.999, -100, -4517520.167483, 78.845601, 4487277.698188},
      {0, 90, 1000000, 0.000000, 7378137.000000, 0.000000},
  };
  for (const Row& r : rows) {
    INFO("lat " << r.lat << " lon " << r.lon << " h " << r.h);
    const Vec<3> p = geo::lla_to_ecef(geo::Lla{d2r(r.lat), d2r(r.lon), r.h});
    CHECK(abs_close(p.v[0], r.x, 1e-6));
    CHECK(abs_close(p.v[1], r.y, 1e-6));
    CHECK(abs_close(p.v[2], r.z, 1e-6));
  }
}

TEST_CASE("TV-GEO-002: ECEF -> LLA EQ-04-004 (Vermeille)", "[geo][frames][tv][TST-GEO-003]") {
  struct Row {
    double x, y, z, lat_deg, lon_deg, h;
  };
  const Row rows[] = {
      {6378137.0, 0.0, 0.0, 0.000000000000, 0.000000000000, 0.000000},
      {0.0, 0.0, 6356752.314245179, 90.000000000000, 0.000000000000, 0.000000},
      {4000000.0, 3000000.0, 3500000.0, 35.180989932165, 36.869897645844, -267801.449619},
      {-2500000.5, -4500000.25, -3700000.75, -35.890237689950, -119.054607612497, -31269.156875},
      {1000.0, 0.0, 6357000.0, 89.991047312541, 0.000000000000, 247.763882},
      {7000000.0, -500000.0, 100000.0, 0.821371977966, -4.085616779975, 640414.218579},
  };
  for (const Row& r : rows) {
    INFO("ECEF " << r.x << ", " << r.y << ", " << r.z);
    const geo::Lla l = geo::ecef_to_lla(vec(r.x, r.y, r.z));
    CHECK(abs_close(r2d(l.lat_rad), r.lat_deg, 1e-9));
    CHECK(abs_close(r2d(l.lon_rad), r.lon_deg, 1e-9));
    CHECK(abs_close(l.h_m, r.h, 1e-6));
  }
  // extra judgement (2): (1000, 0, 0) m is inside the r_V <= 0 core
  CHECK(geotest::domain_rule([] { (void)geo::ecef_to_lla(vec(1000.0, 0.0, 0.0)); }) == "GEO_ECEF_CORE");
  // longitude wrap: atan2(-0.0, x < 0) = -pi becomes +pi (4.1.3)
  const geo::Lla w = geo::ecef_to_lla(vec(-7000000.0, -0.0, 0.0));
  CHECK(bits(w.lon_rad) == bits(sim::constants::PI));
  // X = Y = 0 gives lambda = +0.0 whatever the signs of the zeros (4.1.3 pseudocode); wrap(atan2(Y, X))
  // alone would give pi for X = -0 and -0.0 for X = +0, Y = -0
  for (const double x : {0.0, -0.0})
    for (const double y : {0.0, -0.0}) {
      INFO("X " << (std::signbit(x) ? "-0" : "+0") << ", Y " << (std::signbit(y) ? "-0" : "+0"));
      CHECK(bits(geo::ecef_to_lla(vec(x, y, 6.4e6)).lon_rad) == bits(0.0));
    }
}

TEST_CASE("TV-GEO-002 extra (1), REQ-GEO-003 (2): 2e5-point LLA-ECEF-LLA round trip", "[geo][frames][tv][TST-GEO-003]") {
  const geotest::RoundTrip rt = geotest::lla_round_trip();
  // [D] first point of the CH04 4.1.3 sample stream
  CHECK(bits(rt.phi0) == bits(0.5425945320813668));
  CHECK(bits(rt.lam0) == bits(-2.882759864982971));
  CHECK(rt.k0 == 1);
  CHECK(bits(rt.h0) == bits(35362.817443347696));
  CHECK(rt.draws == 800000);
  INFO("max |dh| " << rt.max_dh << ", a|dphi| " << rt.max_dlat << ", a cos(phi)|dlam| " << rt.max_dlon);
  // REQ-GEO-003 (2): 1e-6 m. The measured maxima are records (test_records.cpp).
  CHECK(rt.max_dh <= 1e-6);
  CHECK(rt.max_dlat <= 1e-6);
  CHECK(rt.max_dlon <= 1e-6);
}

TEST_CASE("TV-GEO-003, REQ-GEO-004: ECEF <-> ENU EQ-04-005 - 007", "[geo][frames][tv][TST-GEO-004]") {
  const geo::Site s37 = geotest::site_deg(37.0, 127.0, 50.0);
  // the site itself
  CHECK(abs_close(s37.p_ecef_m.v[0], -3069276.507568, 1e-6));
  CHECK(abs_close(s37.p_ecef_m.v[1], 4073067.495490, 1e-6));
  CHECK(abs_close(s37.p_ecef_m.v[2], 3817423.251099, 1e-6));
  struct Row {
    const geo::Site* site;
    double lat, lon, h, e, n, u;
  };
  const geo::Site s0 = geotest::site_deg(0.0, 0.0, 0.0);
  const Row rows[] = {
      {&s37, 37.5, 127.8, 9000.0, 70837.749286, 55866.629196, 8312.565284},
      {&s37, 37.0, 127.0, 0.0, 0.000000, 0.000000, -50.000000},  // REQ-GEO-004 (2): foot point
      {&s0, 0.0, 1.0, 0.0, 111313.839237, 0.000000, -971.421158},
      {&s0, 1.0, 0.0, 0.0, 0.000000, 110568.774825, -964.919572},
  };
  for (const Row& r : rows) {
    INFO("LLA " << r.lat << ", " << r.lon << ", " << r.h);
    const Vec<3> pe = geo::lla_to_ecef(geo::Lla{d2r(r.lat), d2r(r.lon), r.h});
    const Vec<3> p = geo::ecef_to_enu(*r.site, pe);
    CHECK(abs_close(p.v[0], r.e, 1e-6));
    CHECK(abs_close(p.v[1], r.n, 1e-6));
    CHECK(abs_close(p.v[2], r.u, 1e-6));
    // REQ-GEO-004 (3): ENU -> ECEF -> ENU round trip, and the ECEF -> ENU -> ECEF one (about 1e-9 m)
    const Vec<3> pe2 = geo::enu_to_ecef(*r.site, p);
    const Vec<3> p2 = geo::ecef_to_enu(*r.site, pe2);
    for (int i = 0; i < 3; ++i) {
      CHECK(abs_close(pe2.v[i], pe.v[i], 1e-6));
      CHECK(abs_close(p2.v[i], p.v[i], 1e-6));
    }
  }
  // velocity rotation has no translation: rot_enu_to_ecef(rot_ecef_to_enu(v)) = v within rounding
  const Vec<3> v = vec(-200.0, 35.0, 12.5);
  const Vec<3> v2 = geo::rot_enu_to_ecef(s37, geo::rot_ecef_to_enu(s37, v));
  for (int i = 0; i < 3; ++i) CHECK(abs_close(v2.v[i], v.v[i], 1e-12));
  // each direction on its own (R_EN v and R_EN^T v, EQ-04-006, EQ-04-007); the round trip above also
  // holds when the two are exchanged. Values by an independent evaluation of EQ-04-005, 1e-9 m/s.
  const Vec<3> to_enu = geo::rot_ecef_to_enu(s37, v);
  const Vec<3> to_ecef = geo::rot_enu_to_ecef(s37, v);
  const double want_enu[3] = {138.663576199, -79.275400222, 125.972511110};
  const double want_ecef[3] = {166.395562683, 111.513658425, 35.474930641};
  for (int i = 0; i < 3; ++i) {
    CHECK(abs_close(to_enu.v[i], want_enu[i], 1e-9));
    CHECK(abs_close(to_ecef.v[i], want_ecef[i], 1e-9));
  }
  // the position transforms use the same rotations: ecef_to_enu(P_s + v) = R_EN v
  const Vec<3> pe = geo::ecef_to_enu(s37, vec(s37.p_ecef_m.v[0] + v.v[0], s37.p_ecef_m.v[1] + v.v[1],
                                               s37.p_ecef_m.v[2] + v.v[2]));
  for (int i = 0; i < 3; ++i) CHECK(abs_close(pe.v[i], want_enu[i], 1e-6));
}

TEST_CASE("REQ-GEO-001: R_EN and R_FE are right-handed rotations", "[geo][frames][TST-GEO-001]") {
  // grid of REQ-GEO-001: lat -85..85, lon -175..180, face azimuth -175..180 deg, 5 deg steps
  double worst_det = 0.0, worst_cross = 0.0;
  auto check_rot = [&](const sim::Mat<3, 3>& m) {
    const Vec<3> r0{{m.m[0][0], m.m[0][1], m.m[0][2]}};
    const Vec<3> r1{{m.m[1][0], m.m[1][1], m.m[1][2]}};
    const Vec<3> r2{{m.m[2][0], m.m[2][1], m.m[2][2]}};
    const Vec<3> c = geo::detail::cross(r0, r1);
    const double det = geo::detail::dot(c, r2);
    worst_det = std::fmax(worst_det, std::fabs(det - 1.0));
    for (int i = 0; i < 3; ++i) worst_cross = std::fmax(worst_cross, std::fabs(c.v[i] - r2.v[i]));
  };
  for (int lat = -85; lat <= 85; lat += 5)
    for (int lon = -175; lon <= 180; lon += 5) check_rot(geotest::site_deg(lat, lon, 0.0).r_en);
  for (int az = -175; az <= 180; az += 5) check_rot(geotest::site_deg(0.0, 0.0, 0.0, az, 15.0).r_fe);
  INFO("max |det - 1| " << worst_det << ", max |r0 x r1 - r2| " << worst_cross);
  CHECK(worst_det <= 1e-14);
  CHECK(worst_cross <= 1e-14);
  // alpha_f = 0, e_b = 0: FACE equals ENU (4.1.6)
  const geo::Site flat_face = geotest::site_deg(0.0, 0.0, 0.0, 0.0, 0.0);
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) CHECK(flat_face.r_fe.m[i][j] == (i == j ? 1.0 : 0.0));
}

TEST_CASE("TV-GEO-004: ENU <-> BE EQ-04-009 - 011", "[geo][frames][tv][TST-GEO-005]") {
  struct Row {
    double x, y, z, af_deg, r, b, e;
  };
  const Row rows[] = {
      {30000, 80000, 5000, 0, 85586.213843, 0.358770670270572, 0.058453906224537},
      {-60000, 50000, 12000, 0, 79018.985061, -0.876058050598193, 0.152452092646566},
      {30000, 80000, 5000, 30, 85586.213843, -0.164828105327727, 0.058453906224537},
      {10, -100000, 2000, 170, 100019.998500, 0.174432925199766, 0.019997333873191},
      {0, 100000, 0, 0, 100000.000000, 0, 0},
  };
  for (const Row& r : rows) {
    INFO("ENU " << r.x << ", " << r.y << ", " << r.z << " alpha_f " << r.af_deg);
    const geo::Site s = geotest::site_deg(0.0, 0.0, 0.0, r.af_deg);
    const Vec<3> p = vec(r.x, r.y, r.z);
    const geo::Rbe m = geo::enu_to_rbe(s, p);
    CHECK(abs_close(m.range_m, r.r, 1e-6));
    CHECK(abs_close(m.b_rad, r.b, 1e-12));
    CHECK(abs_close(m.e_rad, r.e, 1e-12));
    const Vec<3> q = geo::rbe_to_enu(s, m);
    for (int i = 0; i < 3; ++i) CHECK(abs_close(q.v[i], p.v[i], 1e-6));
  }
  // extra judgement: the zenith rule with every sign of the zeros (bit exact), alpha_f = 0
  const geo::Site s0 = geotest::site_deg(0.0, 0.0, 0.0);
  const double zs[4][2] = {{0.0, 0.0}, {-0.0, -0.0}, {0.0, -0.0}, {-0.0, 0.0}};
  for (const auto& z : zs) {
    const geo::Rbe m = geo::enu_to_rbe(s0, vec(z[0], z[1], 5000.0));
    CHECK(m.range_m == 5000.0);
    CHECK(m.b_rad == 0.0);
    CHECK(bits(m.e_rad) == bits(1.5707963267948966));
  }
  // without the rule atan2 would give -pi for (-0, -0) and pi for (+0, -0) (4.1.5 [D])
  CHECK(std::atan2(-0.0, -0.0) == -sim::constants::PI);
  CHECK(std::atan2(0.0, -0.0) == sim::constants::PI);
  CHECK(geotest::domain_rule([&] { (void)geo::enu_to_rbe(s0, vec(0.3, 0.4, 0.0)); }) == "GEO_R_MIN");
  // dir_enu = EQ-04-008 with alpha = b + alpha_f: the unit vector of rbe_to_enu at r = 1
  const geo::Site s30 = geotest::site_deg(0.0, 0.0, 0.0, 30.0);
  const Vec<3> d = geo::dir_enu(s30, d2r(20.0), d2r(3.0));
  const Vec<3> q = geo::rbe_to_enu(s30, geo::Rbe{1.0, d2r(20.0), d2r(3.0)});
  for (int i = 0; i < 3; ++i) CHECK(bits(d.v[i]) == bits(q.v[i]));
}

TEST_CASE("TV-GEO-005: BE <-> UV, FACE EQ-04-013 - 017, e_b = 15 deg", "[geo][frames][tv]") {
  struct Row {
    double b, e, u, v, w, th0;
  };
  const Row rows[] = {
      {60, 15, 0.836516303738, 0.125000000000, 0.533493649054, 57.758188},
      {0, 15, 0.000000000000, 0.000000000000, 1.000000000000, 0.000000},
      {0, 0, 0.000000000000, -0.258819045103, 0.965925826289, 15.000000},
      {60, 0, 0.866025403784, -0.129409522551, 0.482962913145, 61.120906},
      {-60, 75, -0.224143868042, 0.899519052838, 0.375000000000, 67.975687},
      {60, -45, 0.612372435696, -0.774519052838, 0.158493649054, 80.880527},
      {30, 40, 0.383022221559, 0.449180988442, 0.807174341400, 36.179231},
  };
  const geo::Site s = geotest::site_deg(0.0, 0.0, 0.0);
  for (const Row& r : rows) {
    INFO("B " << r.b << " E " << r.e);
    const geo::Uvw d = geo::rbe_to_uvw(s, d2r(r.b), d2r(r.e));
    CHECK(abs_close(d.u, r.u, 1e-12));
    CHECK(abs_close(d.v, r.v, 1e-12));
    CHECK(abs_close(d.w, r.w, 1e-12));
    CHECK(abs_close(r2d(geo::off_normal_rad(d)), r.th0, 1e-6));
    const auto [b2, e2] = geo::uv_to_be(s, d.u, d.v);  // round trip
    CHECK(abs_close(b2, d2r(r.b), 1e-12));
    CHECK(abs_close(e2, d2r(r.e), 1e-12));
    // EQ-04-015 is EQ-04-014 applied to dir_enu: the two agree to rounding
    const geo::Uvw d3 = geo::enu_to_uvw(s, geo::rbe_to_enu(s, geo::Rbe{1.0e5, d2r(r.b), d2r(r.e)}));
    CHECK(abs_close(d3.u, d.u, 1e-12));
    CHECK(abs_close(d3.v, d.v, 1e-12));
    CHECK(abs_close(d3.w, d.w, 1e-12));
  }
  // 4.1.8 [D]: E = 15, B = 60: sin B = 0.8660 but u = 0.8365; sin(E - e_b) = 0 but v = 0.1250
  CHECK(abs_close(std::sin(d2r(60.0)), 0.8660, 5e-5));
  // FACE check, alpha_f = 40 deg, (r, B, E) = (100 km, 20 deg, 30 deg)
  const geo::Site s40 = geotest::site_deg(0.0, 0.0, 0.0, 40.0);
  const Vec<3> p = geo::rbe_to_enu(s40, geo::Rbe{100000.0, d2r(20.0), d2r(30.0)});
  CHECK(abs_close(p.v[0], 75000.000000, 1e-6));
  CHECK(abs_close(p.v[1], 43301.270189, 1e-6));
  CHECK(abs_close(p.v[2], 50000.000000, 1e-6));
  const Vec<3> pf = geo::detail::mul(s40.r_fe, p);
  CHECK(abs_close(pf.v[0], 29619.813273, 1e-6));
  CHECK(abs_close(pf.v[1], 91547.772034, 1e-6));
  CHECK(abs_close(pf.v[2], 27233.657435, 1e-6));
  const geo::Uvw d = geo::enu_to_uvw(s40, p);
  CHECK(abs_close(d.u, 0.296198132726, 1e-12));
  CHECK(abs_close(d.v, 0.272336574351, 1e-12));
  CHECK(abs_close(d.w, 0.915477720341, 1e-12));
  // alpha_f cancels in EQ-04-015
  const geo::Uvw d40 = geo::rbe_to_uvw(s40, d2r(20.0), d2r(30.0));
  CHECK(abs_close(d40.u, d.u, 1e-12));
  CHECK(abs_close(d40.v, d.v, 1e-12));
  CHECK(abs_close(d40.w, d.w, 1e-12));
  // EQ-04-016 wraps B: behind the zenith (cos E cos B < 0) with u = -0.0, atan2 gives -pi and B = +pi_d
  const auto [b_back, e_back] = geo::uv_to_be(s, -0.0, 0.99);
  CHECK(bits(b_back) == bits(sim::constants::PI));
  CHECK(abs_close(r2d(e_back), 180.0 - 15.0 - r2d(std::asin(0.99)), 1e-9));  // E = 180 - e_b - asin(v)
}

TEST_CASE("TV-GEO-020: off-boresight angles EQ-04-018", "[geo][frames][tv]") {
  const geo::Site s = geotest::site_deg(0.0, 0.0, 0.0);
  const geo::OffAxis o = geo::off_axis(s, d2r(1.0), d2r(3.5), d2r(0.2), d2r(3.0));
  CHECK(abs_close(r2d(o.d_b_rad), 0.8, 1e-9));
  CHECK(abs_close(r2d(o.d_e_rad), 0.5, 1e-9));
  const double gamma = geo::off_boresight_rad(geo::dir_enu(s, d2r(1.0), d2r(3.5)), geo::dir_enu(s, d2r(0.2), d2r(3.0)));
  CHECK(abs_close(r2d(gamma), 0.9423050848, 1e-9));
  // delta_b is wrapped
  const geo::OffAxis w = geo::off_axis(s, d2r(179.0), 0.0, d2r(-179.0), 0.0);
  CHECK(abs_close(r2d(w.d_b_rad), -2.0, 1e-9));
  // the same direction gives exactly 0
  const Vec<3> d = geo::dir_enu(s, 0.3, 0.1);
  CHECK(geo::off_boresight_rad(d, d) == 0.0);
}

TEST_CASE("TV-GEO-020 extra: opposite directions give pi, never NaN (EQ-04-018)", "[geo][frames][tv]") {
  // A unit vector whose rounded norm ((x x + y y) + z z)^(1/2) is 1 + 2^-52. For d_b = -d_t the half norm
  // of d_t - d_b is that norm exactly, so the asin argument exceeds 1 and the clamp is reached. Exact
  // operations only, so these bits hold in every floating-point environment.
  const Vec<3> d = vec(-0x1.2ce2f21886d7ep-8, -0x1.b294a451eeac4p-1, 0x1.0eb309d75b4e6p-1);
  const Vec<3> nd = vec(-d.v[0], -d.v[1], -d.v[2]);
  REQUIRE(geo::detail::norm(d) > 1.0);
  CHECK(bits(geo::off_boresight_rad(d, nd)) == bits(2.0 * std::asin(1.0)));
  CHECK(bits(geo::off_boresight_rad(nd, d)) == bits(2.0 * std::asin(1.0)));
  CHECK(bits(2.0 * std::asin(1.0)) == bits(sim::constants::PI));
  // random directions from dir_enu, each against its negation and against the direction at
  // (wrap(b + pi), -e): gamma is never NaN and within 1e-6 rad of pi (asin near 1 turns a few ulp of
  // its argument into some 1e-8 rad)
  const geo::Site s = geotest::site_deg(0.0, 0.0, 0.0);
  sim::rng::Stream st(sim::rng::derive_key(20261023, 0, sim::rng::Purpose::Test, 4018, 0));
  const double pi = sim::constants::PI;
  int clamped = 0, not_pi = 0;
  for (int i = 0; i < 200000; ++i) {
    const double b = st.uniform(-pi, pi);
    const double e = st.uniform(-pi / 2.0, pi / 2.0);
    const Vec<3> t = geo::dir_enu(s, b, e);
    const Vec<3> nt = vec(-t.v[0], -t.v[1], -t.v[2]);
    const Vec<3> o = geo::dir_enu(s, geo::wrap_pi(b + pi), -e);
    if (geo::detail::norm(t) > 1.0) ++clamped;
    const double g1 = geo::off_boresight_rad(t, nt);
    const double g2 = geo::off_boresight_rad(t, o);
    if (!(std::fabs(g1 - pi) <= 1e-6) || !(std::fabs(g2 - pi) <= 1e-6)) ++not_pi;  // NaN counts here
  }
  INFO("directions with norm above 1: " << clamped << " of 200000");
  CHECK(not_pi == 0);
}
