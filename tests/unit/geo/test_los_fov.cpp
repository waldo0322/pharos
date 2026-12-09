// SPDX-License-Identifier: MIT
// CH04 MDL-GEO-LOS-v1 and MDL-GEO-FOV-v1: line of sight, horizon, angular field of view, range window,
// coverage, second echo and the empty-window predicate. Test vectors TV-GEO-011 - 014, 023, 024, 026
// (CH04 4.7.2) and the unit part of REQ-GEO-015.
#include <cmath>
#include <cstring>
#include <vector>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <pharos/types.hpp>

#include "core/constants.hpp"
#include "geo_test_util.hpp"

using geotest::abs_close;
using geotest::d2r;
using geotest::vec;
using sim::Vec;
namespace geo = sim::geo;

namespace {

constexpr double kDndh = -3.9e-8;                                           // geo.los.dndh_perm default
constexpr double kTauUs[8] = {1.35, 2.25, 4.05, 5.85, 11.70, 23.40, 46.8, 93.6};  // Blair tab. 2.2
const double kTd = sim::to_seconds(1000);                                   // sec(radar.dwell_time_us)

double tau_s(int waveform) { return kTauUs[waveform - 1] / 1e6; }  // radar.waveform.tau_e_s (4.4.6)

geo::GeoConfig config(const geo::Site& s, geo::LosVariant los,
                      geo::EarthVariant earth = geo::EarthVariant::CurvedSphere) {
  return geo::make_geo_config(s, earth, los, kDndh, kTd);
}

}  // namespace

TEST_CASE("make_geo_config and EQ-04-028 k_e", "[geo][los]") {
  const geo::Site s = geotest::site_deg(0, 0, 0);
  const geo::GeoConfig sph = config(s, geo::LosVariant::Spherical);
  const geo::GeoConfig eff = config(s, geo::LosVariant::EffectiveEarth);
  CHECK(sph.k_eff == 1.0);
  CHECK(abs_close(eff.k_eff, 1.3296340083, 5e-11));
  CHECK(abs_close(eff.k_eff * s.rg_m, 8452154.06, 5e-3));
  CHECK(sph.b_max_rad == geo::deg_to_rad(60.0));
  CHECK(sph.eb_max_rad == geo::deg_to_rad(60.0));
  CHECK(sph.eps_rad == 1.0e-9);
  CHECK(sph.td_s == 0.001);
  // allowed dn/dh extremes (MDL-GEO-LOS-v1 [D]): k_e = 0.6114 at 1e-7, 21.51 at -1.5e-7, latitude 0
  CHECK(abs_close(geo::make_geo_config(s, geo::EarthVariant::CurvedSphere, geo::LosVariant::EffectiveEarth, 1.0e-7, kTd).k_eff, 0.6114, 5e-5));
  CHECK(abs_close(geo::make_geo_config(s, geo::EarthVariant::CurvedSphere, geo::LosVariant::EffectiveEarth, -1.5e-7, kTd).k_eff, 21.51, 5e-3));
  // every variant is stored as given (4.4.6); the non-default values show a field that is not set
  const geo::Site s37 = geotest::site_deg(37, 127, 50, 40, 10);
  const geo::GeoConfig fl = geo::make_geo_config(s37, geo::EarthVariant::Flat, geo::LosVariant::None, kDndh, 0.002);
  CHECK(fl.earth == geo::EarthVariant::Flat);
  CHECK(fl.los == geo::LosVariant::None);
  CHECK(fl.td_s == 0.002);
  CHECK(fl.k_eff == 1.0);
  CHECK(std::memcmp(&fl.site, &s37, sizeof s37) == 0);
  CHECK(eff.earth == geo::EarthVariant::CurvedSphere);
  CHECK(eff.los == geo::LosVariant::EffectiveEarth);
}

TEST_CASE("TV-GEO-011: line of sight EQ-04-030", "[geo][los][tv][TST-GEO-012]") {
  struct Row {
    double hs, hg, s, x, y, z;
    bool sph, eff;
  };
  const Row rows[] = {
      {0, 100, 35555.768, 17778.071, 30792.522, 0.560, true, true},
      {0, 100, 35755.768, 17878.071, 30965.727, -0.562, false, true},
      {0, 100, 41014.646, 20507.503, 35520.038, -32.318, false, true},
      {0, 100, 41214.646, 20607.503, 35693.242, -33.611, false, false},
      {0, 1000, 112646.788, 56329.306, 97565.220, 1.773, true, true},
      {0, 1000, 112846.788, 56429.306, 97738.425, -1.775, false, true},
      {0, 1000, 129910.160, 64960.776, 112515.365, -327.621, false, true},
      {0, 1000, 130110.160, 65060.771, 112688.561, -331.712, false, false},
      {10, 100, 46831.178, 23415.746, 40557.261, -82.508, true, true},
      {10, 100, 47031.178, 23515.744, 40730.464, -83.985, false, true},
      {10, 100, 54016.297, 27008.248, 46779.658, -139.503, false, true},
      {10, 100, 54216.297, 27108.246, 46952.860, -141.206, false, false},
      {10, 1000, 123922.198, 61966.921, 107329.856, -218.057, true, true},
      {10, 1000, 124122.198, 62066.918, 107503.055, -221.960, false, true},
      {10, 1000, 142911.810, 71461.126, 123774.301, -616.649, false, true},
      {10, 1000, 143111.810, 71561.116, 123947.489, -621.149, false, false},
  };
  for (const Row& r : rows) {
    INFO("h_s " << r.hs << " h_G " << r.hg << " s " << r.s);
    const geo::Site s = geotest::site_deg(0, 0, r.hs);
    CHECK(abs_close(s.rg_m, 6356752.314245, 1e-6));
    const geo::GeoConfig sph = config(s, geo::LosVariant::Spherical);
    const geo::GeoConfig eff = config(s, geo::LosVariant::EffectiveEarth);
    const geo::GeoConfig none = config(s, geo::LosVariant::None);
    // the point made by EQ-04-024 (azimuth 30 deg) ...
    const Vec<3> p = geo::sphere_to_enu(s, r.s, d2r(30.0), r.hg);
    CHECK(abs_close(p.v[0], r.x, 5e-4));
    CHECK(abs_close(p.v[1], r.y, 5e-4));
    CHECK(abs_close(p.v[2], r.z, 5e-4));
    CHECK(geo::los_visible(sph, p) == r.sph);
    CHECK(geo::los_visible(eff, p) == r.eff);
    CHECK(geo::los_visible(none, p));
    // ... and the table ENU rounded to mm give the same decisions (4.7.2 [D])
    const Vec<3> q = vec(r.x, r.y, r.z);
    CHECK(geo::los_visible(sph, q) == r.sph);
    CHECK(geo::los_visible(eff, q) == r.eff);
  }
  // the row 10 x value in binary64 (record: 23515.74439, mpmath 23515.7443893)
  const Vec<3> p10 = geo::sphere_to_enu(geotest::site_deg(0, 0, 10), 47031.178, d2r(30.0), 100.0);
  CHECK(abs_close(p10.v[0], 23515.7443893, 5e-8));
  // below the sphere: false without evaluating the horizon angle
  CHECK_FALSE(geo::los_visible(config(geotest::site_deg(0, 0, 0), geo::LosVariant::Spherical), vec(0.0, 1000.0, -1.0)));
}

TEST_CASE("TV-GEO-012: horizon distances EQ-04-029", "[geo][los][tv][TST-GEO-012]") {
  struct Row {
    double hs, ht, sh_sph, sh_eff, dh_sph, dh_eff;
  };
  const Row rows[] = {
      {0, 100, 35655.768, 41114.646, 35656.142007, 41114.970654},
      {0, 1000, 112746.788, 130010.160, 112758.612214, 130020.414239},
      {0, 3000, 195257.573, 225162.006, 195319.005438, 225215.284466},
      {0, 10000, 356326.540, 410945.961, 356700.219070, 411270.083023},
      {10, 100, 46931.178, 54116.297, -1, -1},
      {10, 1000, 124022.198, 143011.810, -1, -1},
      {10, 3000, 206532.984, 238163.656, -1, -1},
      {10, 10000, 367601.950, 423947.611, -1, -1},
  };
  const geo::Site s = geotest::site_deg(0, 0, 0);
  const double rg = s.rg_m;
  const double ke = config(s, geo::LosVariant::EffectiveEarth).k_eff;
  const double re = ke * rg;
  for (const Row& r : rows) {
    INFO("h_s " << r.hs << " h_t " << r.ht);
    const double sh_s = rg * (geo::horizon_angle_rad(r.hs, rg) + geo::horizon_angle_rad(r.ht, rg));
    const double sh_e = re * (geo::horizon_angle_rad(r.hs, re) + geo::horizon_angle_rad(r.ht, re));
    CHECK(abs_close(sh_s, r.sh_sph, 1e-3));
    CHECK(abs_close(sh_e, r.sh_eff, 1e-3));
    if (r.dh_sph >= 0.0) {  // d_h = sqrt(h (2 rho + h)), the MATLAB horizonrange quantity
      CHECK(abs_close(std::sqrt(r.ht * (2.0 * rg + r.ht)), r.dh_sph, 1e-6));
      CHECK(abs_close(std::sqrt(r.ht * (2.0 * re + r.ht)), r.dh_eff, 1e-6));
    }
  }
  CHECK(geo::horizon_angle_rad(0.0, rg) == 0.0);
  // 4.3.1 [INFO]: horizon arcs at h_s = 0 for 790, 1000, 1260, 3000 m
  const double hs_[4] = {790.0, 1000.0, 1260.0, 3000.0};
  const double sph_km[4] = {100.2, 112.7, 126.6, 195.3};
  const double eff_km[4] = {115.6, 130.0, 145.9, 225.2};
  for (int i = 0; i < 4; ++i) {
    CHECK(abs_close(rg * geo::horizon_angle_rad(hs_[i], rg) / 1e3, sph_km[i], 0.05));
    CHECK(abs_close(re * geo::horizon_angle_rad(hs_[i], re) / 1e3, eff_km[i], 0.05));
  }
}

TEST_CASE("TV-GEO-013: angular field of view EQ-04-036", "[geo][fov][tv][TST-GEO-014]") {
  const geo::GeoConfig c = config(geotest::site_deg(0, 0, 0), geo::LosVariant::Spherical);
  const double dl = 1e-6;
  const double b60 = d2r(60.0), e75 = d2r(75.0), em45 = d2r(-45.0), e15 = d2r(15.0);
  CHECK(geo::fov_angle_inside(c, b60 - dl, e15));
  CHECK(geo::fov_angle_inside(c, b60, e15));
  CHECK_FALSE(geo::fov_angle_inside(c, b60 + dl, e15));
  CHECK(geo::fov_angle_inside(c, -b60 + dl, e15));
  CHECK(geo::fov_angle_inside(c, -b60, e15));
  CHECK_FALSE(geo::fov_angle_inside(c, -b60 - dl, e15));
  CHECK(geo::fov_angle_inside(c, 0.0, e75 - dl));
  CHECK(geo::fov_angle_inside(c, 0.0, e75));
  CHECK_FALSE(geo::fov_angle_inside(c, 0.0, e75 + dl));
  CHECK(geo::fov_angle_inside(c, 0.0, em45 + dl));
  CHECK(geo::fov_angle_inside(c, 0.0, em45));
  CHECK_FALSE(geo::fov_angle_inside(c, 0.0, em45 - dl));
  // why eps exists (4.5.1 [D]): 75 K - 15 K is above 60 K in binary64
  CHECK(e75 - e15 == 1.0471975511965979);
  CHECK(b60 == 1.0471975511965976);
  CHECK(e75 - e15 > b60);
}

TEST_CASE("TV-GEO-014, REQ-GEO-015 (1): range window EQ-04-037", "[geo][fov][tv][TST-GEO-015]") {
  const double rmin_tab[8] = {202.3599, 337.2665, 607.0797, 876.8929, 1753.7859, 3507.5718, 7015.1435, 14030.2870};
  const double rmax_tab[8] = {149693.8691, 149558.9625, 149289.1493, 149019.3361,
                              148142.4431, 146388.6572, 142881.0855, 135865.9420};
  const geo::Site s = geotest::site_deg(0, 0, 0);
  const geo::GeoConfig enf = config(s, geo::LosVariant::None, geo::EarthVariant::Flat);
  for (int w = 1; w <= 8; ++w) {
    INFO("waveform " << w);
    const auto [rmin, rmax] = geo::range_window_m(enf, tau_s(w));
    CHECK(abs_close(rmin, rmin_tab[w - 1], 1e-4));
    CHECK(abs_close(rmax, rmax_tab[w - 1], 1e-4));
    // B = 0, E = 15 deg, LOS NONE: out, in, in, out
    const double r_in[4] = {rmin - 1e-3, rmin + 1e-3, rmax - 1e-3, rmax + 1e-3};
    const bool want[4] = {false, true, true, false};
    for (int k = 0; k < 4; ++k) {
      const Vec<3> p = geo::rbe_to_enu(s, geo::Rbe{r_in[k], 0.0, d2r(15.0)});
      const geo::Coverage ce = geo::coverage(enf, p, tau_s(w), 0.0);
      CHECK(ce.inside == want[k]);
      CHECK(ce.reason == (want[k] ? geo::CoverageReason::None : geo::CoverageReason::RangeWindow));
    }
  }
  // the c = 3e8 values of 4.5.2 [INFO] differ by 0.07%
  CHECK(abs_close(3e8 * tau_s(8) / 2.0, 14040.0, 1e-6));
}

TEST_CASE("TV-GEO-023: coverage result and reason order EQ-04-038", "[geo][fov][tv]") {
  const geo::Site s = geotest::site_deg(0, 0, 0);
  const geo::GeoConfig c = config(s, geo::LosVariant::Spherical);
  const double tau = 93.6 / 1e6;
  struct Row {
    double r, b, e;
    bool inside;
    geo::CoverageReason reason;
    double hg;  // NaN when the table gives none
  };
  const double nan = std::nan("");
  const Row rows[] = {
      {100e3, 70, 5, false, geo::CoverageReason::FovAngle, nan},
      {140e3, 0, -1, false, geo::CoverageReason::RangeWindow, -901.733},
      {100e3, 0, -1, false, geo::CoverageReason::EarthBlock, -958.748},
      {100e3, 0, 1, true, geo::CoverageReason::None, nan},
      {10e3, 0, 5, false, geo::CoverageReason::RangeWindow, nan},
  };
  for (const Row& r : rows) {
    INFO("(r, B, E) = " << r.r << ", " << r.b << ", " << r.e);
    const Vec<3> p = geo::rbe_to_enu(s, geo::Rbe{r.r, d2r(r.b), d2r(r.e)});
    const geo::Coverage cv = geo::coverage(c, p, tau, 0.0);
    CHECK(cv.inside == r.inside);
    CHECK(cv.reason == r.reason);
    if (!std::isnan(r.hg)) CHECK(abs_close(geo::enu_to_sphere(s, p).h_g_m, r.hg, 5e-4));
  }
  // reason order angle -> range -> earth (4.5.3) where two tests fail: the angle comes first
  struct Pair {
    double r, b, e;
    geo::CoverageReason reason;
  };
  const Pair pairs[] = {
      {140e3, 70, 5, geo::CoverageReason::FovAngle},     // angle and range outside
      {100e3, 70, -1, geo::CoverageReason::FovAngle},    // angle and earth outside
  };
  for (const Pair& r : pairs) {
    INFO("(r, B, E) = " << r.r << ", " << r.b << ", " << r.e);
    const geo::Coverage cv = geo::coverage(c, geo::rbe_to_enu(s, geo::Rbe{r.r, d2r(r.b), d2r(r.e)}), tau, 0.0);
    CHECK_FALSE(cv.inside);
    CHECK(cv.reason == r.reason);
  }
  // margin m_r (EQ-04-037, 4.5.3): the window is [R_min + m_r, R_max - m_r]; B = 0, E = 5 deg
  // (R_min + 775 = 14 805.2870 m, R_max - 775 = 135 090.9420 m)
  struct Margin {
    double m, r;
    bool inside;
  };
  const Margin margins[] = {
      {775.0, 14800.0, false}, {775.0, 14810.0, true}, {775.0, 135090.0, true}, {775.0, 135095.0, false},
      {60917.83, 14810.0, false}, {60917.83, 74948.0, false}, {60917.83, 135090.0, false},  // empty window
  };
  for (const Margin& r : margins) {
    INFO("m_r " << r.m << ", r " << r.r);
    const geo::Coverage cv = geo::coverage(c, geo::rbe_to_enu(s, geo::Rbe{r.r, 0.0, d2r(5.0)}), tau, r.m);
    CHECK(cv.inside == r.inside);
    CHECK(cv.reason == (r.inside ? geo::CoverageReason::None : geo::CoverageReason::RangeWindow));
  }
  // r = 0.5 m: (false, RANGE_WINDOW), not E-NUM
  const geo::Coverage c0 = geo::coverage(c, vec(0.3, 0.4, 0.0), tau, 0.0);
  CHECK_FALSE(c0.inside);
  CHECK(c0.reason == geo::CoverageReason::RangeWindow);
  // codes and tokens (4.4.6; CH12 cov_reason / out_reason)
  CHECK(static_cast<int>(geo::CoverageReason::None) == 0);
  CHECK(static_cast<int>(geo::CoverageReason::FovAngle) == 1);
  CHECK(static_cast<int>(geo::CoverageReason::RangeWindow) == 2);
  CHECK(static_cast<int>(geo::CoverageReason::EarthBlock) == 3);
  CHECK(std::strcmp(geo::coverage_reason_token(geo::CoverageReason::None), "NONE") == 0);
  CHECK(std::strcmp(geo::coverage_reason_token(geo::CoverageReason::FovAngle), "FOV_ANGLE") == 0);
  CHECK(std::strcmp(geo::coverage_reason_token(geo::CoverageReason::RangeWindow), "RANGE_WINDOW") == 0);
  CHECK(std::strcmp(geo::coverage_reason_token(geo::CoverageReason::EarthBlock), "EARTH_BLOCK") == 0);
  // a value outside the enumeration gives "" (never nullptr), so a std::string_view of it is valid
  for (const int code : {4, 255}) {
    const char* tok = geo::coverage_reason_token(static_cast<geo::CoverageReason>(code));
    REQUIRE(tok != nullptr);
    CHECK(tok[0] == '\0');
  }
}

TEST_CASE("CH04 4.5.5 [INFO]: the -45 deg elevation limit with a raised site", "[geo][fov]") {
  // h_s = 1000 m, waveform 1, r = 1000 m, B = 0, E = -60 deg: h_G = 133.99 m, LOS true, (false, FOV_ANGLE)
  const geo::Site s1 = geotest::site_deg(0, 0, 1000.0);
  const geo::GeoConfig c1 = config(s1, geo::LosVariant::Spherical);
  const Vec<3> p1 = geo::rbe_to_enu(s1, geo::Rbe{1000.0, 0.0, d2r(-60.0)});
  CHECK(abs_close(geo::enu_to_sphere(s1, p1).h_g_m, 133.9943, 5e-5));
  CHECK(geo::los_visible(c1, p1));
  const geo::Coverage cv1 = geo::coverage(c1, p1, tau_s(1), 0.0);
  CHECK_FALSE(cv1.inside);
  CHECK(cv1.reason == geo::CoverageReason::FovAngle);
  // r = R_min + 0.01 m, B = 0, E = -44.999 deg: (true, NONE) at h_s = 143.2 m, (false, EARTH_BLOCK) at 143.0 m
  for (double hs : {143.2, 143.0}) {
    const geo::Site s = geotest::site_deg(0, 0, hs);
    const geo::GeoConfig c = config(s, geo::LosVariant::Spherical);
    const double r = geo::range_window_m(c, tau_s(1)).first + 0.01;
    const geo::Coverage cv = geo::coverage(c, geo::rbe_to_enu(s, geo::Rbe{r, 0.0, d2r(-44.999)}), tau_s(1), 0.0);
    CHECK(cv.inside == (hs > 143.1));
    CHECK(cv.reason == (hs > 143.1 ? geo::CoverageReason::None : geo::CoverageReason::EarthBlock));
  }
}
