// SPDX-License-Identifier: MIT
// Records of the geo unit: values that this toolset (MSVC 19.44, static UCRT) gives in the product's
// floating-point environment, the C run-time's FMA3 paths off as tests/support/pilot_test_main.cpp sets
// them (CH03 3.7.2). They are not pass criteria (the spec tolerances of the test vectors are). A record
// that differs is printed as a warning starting with "RECORD DIFFERS"; the hidden tag keeps these cases
// out of the default run, and the ctest entry pu_geo_records (cmake/units/geo.cmake) runs them and is
// reported as skipped when one differs. Details: pu_geo_tests "[record]".
#include <charconv>
#include <cmath>
#include <string>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/geo/detail.hpp"
#include "geo_measure.hpp"
#include "geo_test_util.hpp"

using geotest::bits;
using geotest::d2r;
using geotest::vec;
using sim::Mat;
using sim::Vec;
namespace geo = sim::geo;

namespace {

std::string repr(double x) {  // shortest round-trip form, as Python's repr
  char buf[32];
  const auto res = std::to_chars(buf, buf + sizeof buf, x);
  return std::string(buf, res.ptr);
}

void record_bits(const char* what, double measured, double recorded) {
  if (bits(measured) != bits(recorded))
    WARN("RECORD DIFFERS: " << what << ": measured " << repr(measured) << ", recorded " << repr(recorded));
}

void record_at_most(const char* what, double measured, double bound) {
  if (!(measured <= bound))
    WARN("RECORD DIFFERS: " << what << ": measured " << repr(measured) << ", recorded bound " << repr(bound));
}

}  // namespace

TEST_CASE("Records: bits of the tv_geo_frames.py and tv_geo_extra.py repr output", "[geo][.record]") {
  // The repr values of the CH04 source scripts. They hold in the product environment and also on the CRT's
  // default FMA3 path that the generation runs used.
  const geo::Site s37 = geotest::site_deg(37.0, 127.0, 50.0);
  record_bits("TV-GEO-003 site ECEF x", s37.p_ecef_m.v[0], -3069276.507568302);
  record_bits("TV-GEO-003 site ECEF y", s37.p_ecef_m.v[1], 4073067.4954896914);
  record_bits("TV-GEO-003 site ECEF z", s37.p_ecef_m.v[2], 3817423.251099322);
  const Vec<3> foot = geo::ecef_to_enu(s37, geo::lla_to_ecef(geo::Lla{d2r(37.0), d2r(127.0), 0.0}));
  record_bits("TV-GEO-003 foot point e", foot.v[0], 2.810196519931196e-10);
  record_bits("TV-GEO-003 foot point n", foot.v[1], 2.632738471675111e-10);
  record_bits("TV-GEO-003 foot point u", foot.v[2], -50.00000000035846);
  const geo::Site s0 = geotest::site_deg(0.0, 0.0, 0.0);
  const Vec<3> e1 = geo::ecef_to_enu(s0, geo::lla_to_ecef(geo::Lla{0.0, d2r(1.0), 0.0}));
  record_bits("TV-GEO-003 (0, 1, 0) e", e1.v[0], 111313.83923667614);
  record_bits("TV-GEO-003 (0, 1, 0) u", e1.v[2], -971.4211582997814);
  const Vec<3> n1 = geo::ecef_to_enu(s0, geo::lla_to_ecef(geo::Lla{d2r(1.0), 0.0, 0.0}));
  record_bits("TV-GEO-003 (1, 0, 0) n", n1.v[1], 110568.77482456664);
  record_bits("TV-GEO-003 (1, 0, 0) u", n1.v[2], -964.9195715896785);
  record_bits("TV-GEO-008 rdot", geo::range_rate(vec(30000.0, 80000.0, 5000.0), vec(-200.0, -250.0, 10.0)),
              -303.2030374373958);
  const geo::Site s40 = geotest::site_deg(0.0, 0.0, 0.0, 40.0);
  const Vec<3> p = geo::rbe_to_enu(s40, geo::Rbe{100000.0, d2r(20.0), d2r(30.0)});
  record_bits("TV-GEO-005 FACE check ENU n", p.v[1], 43301.27018922194);
  record_bits("TV-GEO-005 FACE check ENU u", p.v[2], 49999.99999999999);
  const Vec<3> pf = geo::detail::mul(s40.r_fe, p);
  record_bits("TV-GEO-005 FACE check x_f", pf.v[0], 29619.813272602383);
  record_bits("TV-GEO-005 FACE check y_f", pf.v[1], 91547.7720340782);
  record_bits("TV-GEO-005 FACE check z_f", pf.v[2], 27233.657435104375);
  const geo::Uvw d = geo::rbe_to_uvw(s40, d2r(20.0), d2r(30.0));
  record_bits("TV-GEO-005 FACE check u", d.u, 0.29619813272602386);
  record_bits("TV-GEO-005 FACE check v", d.v, 0.27233657435104375);
  record_bits("TV-GEO-005 FACE check w", d.w, 0.9154777203407822);
  record_bits("tv_geo_extra.py psi at 135 km", 135e3 / s0.rg_m, 0.02123725973992591);
}

TEST_CASE("Records: TV-GEO-002 extra (1) round-trip maxima", "[geo][.record]") {
  // Spec reference values 4.0e-9, 2.8e-9, 1.4e-9 m; tv_geo_checks.py prints 4.038e-9, 2.832e-9 and
  // 1.405e-9 m on the CRT's default FMA3 path. In the product environment the longitude maximum is
  // 1.409e-9 m.
  const geotest::RoundTrip rt = geotest::lla_round_trip();
  record_bits("TV-GEO-002 max |dh|", rt.max_dh, 4.038156475871801e-09);
  record_bits("TV-GEO-002 max a |dphi|", rt.max_dlat, 2.832461820645449e-09);
  record_bits("TV-GEO-002 max a cos(phi) |dlambda|", rt.max_dlon, 1.409360053402645e-09);
}

TEST_CASE("Records: central-difference errors of TV-GEO-006 and 009", "[geo][.record]") {
  // Bounds are the [D] values of CH04 4.4 with two significant digits, half a unit up.
  const geo::Site s = geotest::site_deg(0.0, 0.0, 0.0);
  const Vec<3> p6[3] = {vec(30000, 80000, 5000), vec(-60000, 50000, 12000), vec(5000, 20000, 70000)};
  const double b6[3] = {1.65e-10, 1.05e-10, 2.25e-9};  // EQ-04-031 [D]: 1.6e-10, 1.0e-10, 2.2e-9
  const char* n6[3] = {"TV-GEO-006 point 1", "TV-GEO-006 point 2", "TV-GEO-006 point 3"};
  for (int k = 0; k < 3; ++k)
    record_at_most(n6[k], geotest::worst_rel(geotest::cd_jac_rbe_wrt_enu(s, p6[k]), geo::jac_rbe_wrt_enu(p6[k])),
                   b6[k]);
  // 4.4.4 [D]: at most 1e-9 for both rows
  const geo::Site s25 = geotest::site_deg(0.0, 0.0, 0.0, 25.0);
  record_at_most("TV-GEO-009 row 1",
                 geotest::worst_rel(geotest::cd_jac_be_wrt_uv(s, 0.3, 0.1), geo::jac_be_wrt_uv(s, 0.3, 0.1)), 1e-9);
  record_at_most("TV-GEO-009 row 2",
                 geotest::worst_rel(geotest::cd_jac_be_wrt_uv(s25, -0.6, 0.5), geo::jac_be_wrt_uv(s25, -0.6, 0.5)), 1e-9);
}
