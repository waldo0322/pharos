// SPDX-License-Identifier: MIT
// CH04 4.4.5 and 4.7.1: the domain table, the DomainError mechanism (4.4.6) and its rule tokens, and the
// [D] facts about the domain edges.
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <type_traits>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/constants.hpp"
#include "core/rng/key.hpp"
#include "geo_test_util.hpp"
#include <pharos/rng.hpp>

using geotest::d2r;
using geotest::domain_rule;
using geotest::vec;
using sim::Vec;
namespace geo = sim::geo;

TEST_CASE("DomainError: std::exception with a rule token", "[geo][domain]") {
  STATIC_REQUIRE(std::is_base_of_v<std::exception, geo::DomainError>);
  try {
    (void)geo::ecef_to_lla(vec(1000.0, 0.0, 0.0));
    FAIL("no exception");
  } catch (const std::exception& e) {
    CHECK(std::strcmp(e.what(), "GEO_ECEF_CORE") == 0);
  }
}

TEST_CASE("Domain table 4.4.5 / 4.7.1: every rule token", "[geo][domain]") {
  const geo::Site s = geotest::site_deg(0, 0, 0);
  // LLA -> ECEF: h in [-1e5, 1e8] m
  CHECK(domain_rule([] { (void)geo::lla_to_ecef(geo::Lla{0.0, 0.0, -1.0e5}); }).empty());
  CHECK(domain_rule([] { (void)geo::lla_to_ecef(geo::Lla{0.0, 0.0, 1.0e8}); }).empty());
  CHECK(domain_rule([] { (void)geo::lla_to_ecef(geo::Lla{0.0, 0.0, std::nextafter(-1.0e5, -1e6)}); }) == "GEO_LLA_HEIGHT");
  CHECK(domain_rule([] { (void)geo::lla_to_ecef(geo::Lla{0.0, 0.0, std::nextafter(1.0e8, 1e9)}); }) == "GEO_LLA_HEIGHT");
  CHECK(domain_rule([] { (void)geo::make_site(geo::Lla{0.0, 0.0, 2.0e8}, 0.0, 0.0); }) == "GEO_LLA_HEIGHT");
  // ECEF -> LLA: r_V > 0, a core of about 42.70 km (equator) and 42.84 km (pole) (4.1.3 [D])
  CHECK(domain_rule([] { (void)geo::ecef_to_lla(vec(42.6e3, 0.0, 0.0)); }) == "GEO_ECEF_CORE");
  CHECK(domain_rule([] { (void)geo::ecef_to_lla(vec(42.8e3, 0.0, 0.0)); }).empty());
  CHECK(domain_rule([] { (void)geo::ecef_to_lla(vec(0.0, 0.0, 42.8e3)); }) == "GEO_ECEF_CORE");
  CHECK(domain_rule([] { (void)geo::ecef_to_lla(vec(0.0, 0.0, 42.9e3)); }).empty());
  namespace wgs84 = sim::constants::wgs84;
  CHECK(std::fabs(wgs84::a_m * wgs84::e2 - 42697.67) < 0.01);
  CHECK(std::fabs(wgs84::a_m * wgs84::e2 / std::sqrt(1.0 - wgs84::e2) - 42841.31) < 0.01);
  // ENU -> BE and EQ-04-014: r >= 1 m
  CHECK(domain_rule([&] { (void)geo::enu_to_rbe(s, vec(1.0, 0.0, 0.0)); }).empty());
  CHECK(domain_rule([&] { (void)geo::enu_to_rbe(s, vec(0.0, std::nextafter(1.0, 0.0), 0.0)); }) == "GEO_R_MIN");
  CHECK(domain_rule([&] { (void)geo::enu_to_uvw(s, vec(0.3, 0.4, 0.0)); }) == "GEO_R_MIN");
  // Jacobian and rates: r >= 1 m first, then rho >= 1e-6 r
  CHECK(domain_rule([] { (void)geo::jac_rbe_wrt_enu(vec(0.3, 0.4, 0.0)); }) == "GEO_R_MIN");
  CHECK(domain_rule([] { (void)geo::jac_rbe_wrt_enu(vec(0.0, 0.0, 0.5)); }) == "GEO_R_MIN");
  CHECK(domain_rule([] { (void)geo::jac_rbe_wrt_enu(vec(0.0, 0.004, 5000.0)); }) == "GEO_ZENITH");
  CHECK(domain_rule([] { (void)geo::jac_rbe_wrt_enu(vec(0.0, 0.006, 5000.0)); }).empty());
  CHECK(domain_rule([] { (void)geo::range_rate(vec(0.3, 0.4, 0.0), vec(1.0, 1.0, 1.0)); }) == "GEO_R_MIN");
  CHECK(domain_rule([] { (void)geo::range_rate(vec(0.0, 0.0, 5000.0), vec(1.0, 1.0, 1.0)); }).empty());
  // UV -> BE and the UV Jacobian: (1 - u^2) - v^2 >= 1e-12
  CHECK(domain_rule([&] { (void)geo::uv_to_be(s, 1.0, 0.0); }) == "GEO_UV_EDGE");
  CHECK(domain_rule([&] { (void)geo::uv_to_be(s, 0.0, -1.0); }) == "GEO_UV_EDGE");
  CHECK(domain_rule([&] { (void)geo::uv_to_be(s, 0.6, 0.6); }).empty());
  CHECK(domain_rule([&] { (void)geo::jac_be_wrt_uv(s, 1.0, 0.0); }) == "GEO_UV_EDGE");
  // local basis: |k x u| >= 1e-3
  const geo::Site s85 = geotest::site_deg(85.0, 0.0, 0.0);
  const Vec<3> k{{s85.r_en.m[0][2], s85.r_en.m[1][2], s85.r_en.m[2][2]}};
  CHECK(domain_rule([&] { (void)geo::local_basis(s85, k); }) == "GEO_BASIS_POLE");
  // horizon angle: h >= 0
  CHECK(domain_rule([] { (void)geo::horizon_angle_rad(-1e-9, 6.4e6); }) == "GEO_HORIZON_H");
  CHECK(domain_rule([] { (void)geo::horizon_angle_rad(0.0, 6.4e6); }).empty());
  // coverage never raises for r < 1 m (4.5.3)
  const geo::GeoConfig c = geo::make_geo_config(s, geo::EarthVariant::CurvedSphere, geo::LosVariant::Spherical, -3.9e-8, 0.001);
  CHECK(domain_rule([&] { (void)geo::coverage(c, vec(0.0, 0.0, 0.0), 93.6e-6, 0.0); }).empty());
}

TEST_CASE("UV zenith of the tilted face: EQ-04-016 fine, EQ-04-035 GEO_ZENITH (4.4.5)", "[geo][domain]") {
  // the ENU zenith in UV is (0, cos e_b), inside the UV domain
  const geo::Site s = geotest::site_deg(0, 0, 0);
  const geo::Uvw z = geo::rbe_to_uvw(s, 0.0, sim::constants::PI / 2.0);
  CHECK(std::fabs(z.u) < 1e-16);
  CHECK(std::fabs(z.v - std::cos(d2r(15.0))) < 1e-15);
  const auto [b, e] = geo::uv_to_be(s, z.u, z.v);
  CHECK(std::fabs(e - sim::constants::PI / 2.0) < 1e-7);
  (void)b;
  CHECK(domain_rule([&] { (void)geo::jac_be_wrt_uv(s, z.u, z.v); }) == "GEO_ZENITH");
}

TEST_CASE("NaN inputs reach a domain rule (4.4.5)", "[geo][domain]") {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const geo::Site s = geotest::site_deg(0, 0, 0);
  CHECK(domain_rule([&] { (void)geo::enu_to_rbe(s, vec(nan, 0.0, 0.0)); }) == "GEO_R_MIN");
  CHECK(domain_rule([&] { (void)geo::ecef_to_lla(vec(nan, 0.0, 0.0)); }) == "GEO_ECEF_CORE");
  CHECK(domain_rule([&] { (void)geo::lla_to_ecef(geo::Lla{0.0, 0.0, nan}); }) == "GEO_LLA_HEIGHT");
  CHECK(domain_rule([&] { (void)geo::uv_to_be(s, nan, 0.0); }) == "GEO_UV_EDGE");
  CHECK(domain_rule([&] { (void)geo::horizon_angle_rad(nan, 6.4e6); }) == "GEO_HORIZON_H");
  CHECK(std::isnan(geo::wrap_pi(nan)));
  CHECK(std::isnan(geo::wrap_pi(std::numeric_limits<double>::infinity())));
  // coverage: the r < 1 m test is false for NaN, so EQ-04-009 raises GEO_R_MIN
  const geo::GeoConfig enf = geo::make_geo_config(s, geo::EarthVariant::CurvedSphere, geo::LosVariant::Spherical,
                                                  -3.9e-8, 0.001);
  CHECK(domain_rule([&] { (void)geo::coverage(enf, vec(nan, 0.0, 0.0), 93.6e-6, 0.0); }) == "GEO_R_MIN");
  CHECK(domain_rule([&] { (void)geo::coverage(enf, vec(0.0, nan, 0.0), 93.6e-6, 0.0); }) == "GEO_R_MIN");
  // EQ-04-018 with a NaN direction stays NaN (the clamp of q > 1 does not hide it)
  CHECK(std::isnan(geo::off_boresight_rad(vec(nan, 0.0, 0.0), vec(1.0, 0.0, 0.0))));
}

TEST_CASE("EQ-04-016 [D]: pulling (u, v) to radius sqrt(1 - 2e-12) always passes the domain check", "[geo][domain]") {
  // 4.1.6: the caller rule s = sqrt((1 - 2e-12) / (u u + v v)), u = u s, v = v s gives 0 failures,
  // while radius sqrt(1 - 1e-12) fails for a share of directions.
  const geo::Site s = geotest::site_deg(0, 0, 0);
  sim::rng::Stream st(sim::rng::derive_key(1, 0, sim::rng::Purpose::Test, 4999, 0));
  const double pi = sim::constants::PI;
  int fail_2e12 = 0, fail_1e12 = 0;
  const int n = 200000;
  for (int i = 0; i < n; ++i) {
    const double th = st.uniform(-pi, pi);
    const double rad = st.uniform(1.0, 1.2);
    const double u0 = rad * std::cos(th);
    const double v0 = rad * std::sin(th);
    const double sc2 = std::sqrt((1.0 - 2e-12) / (u0 * u0 + v0 * v0));
    const double u2 = u0 * sc2, v2 = v0 * sc2;
    if (!domain_rule([&] { (void)geo::uv_to_be(s, u2, v2); }).empty()) ++fail_2e12;
    const double sc1 = std::sqrt((1.0 - 1e-12) / (u0 * u0 + v0 * v0));
    const double u1 = u0 * sc1, v1 = v0 * sc1;
    if (!domain_rule([&] { (void)geo::uv_to_be(s, u1, v1); }).empty()) ++fail_1e12;
  }
  INFO("failures: radius^2 1-2e-12: " << fail_2e12 << ", 1-1e-12: " << fail_1e12 << " of " << n);
  CHECK(fail_2e12 == 0);
  CHECK(fail_1e12 > n / 10);  // spec: 24 - 61 % depending on the start radius
}
