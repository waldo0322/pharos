// SPDX-License-Identifier: MIT
// Measurements shared by the test vectors and the records (test_records.cpp): the CH04 4.1.3 round trip
// of TV-GEO-002 and the central differences of TV-GEO-006, 009 and 025.
#pragma once

#include <cmath>
#include <cstdint>

#include <pharos/geo.hpp>
#include <pharos/rng.hpp>

#include "core/constants.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/rng/key.hpp"

namespace geotest {

// TV-GEO-002 extra (1), REQ-GEO-003 (2): LLA -> ECEF -> LLA for 2e5 points drawn by the CH04 4.1.3
// sample rule (one INF-RNG-v1 stream, key derive_key(20261023, 0, TEST, 4003, 0)).
struct RoundTrip {
  double phi0, lam0, h0;  // the first point
  std::int64_t k0;
  std::uint64_t draws;
  double max_dh, max_dlat, max_dlon;  // m: max |dh|, a |dphi|, a cos(phi) |dlambda|
};

inline RoundTrip lla_round_trip() {
  namespace geo = sim::geo;
  sim::rng::Stream st(sim::rng::derive_key(20261023, 0, sim::rng::Purpose::Test, 4003, 0));
  const double pi = sim::constants::PI;
  const double a = sim::constants::wgs84::a_m;
  const double lo[3] = {-1.0e4, 0.0, 5.0e4};
  const double hi[3] = {0.0, 5.0e4, 1.5e6};
  RoundTrip rt{};
  for (int n = 0; n < 200000; ++n) {
    const double phi = st.uniform(-pi / 2.0, pi / 2.0);
    const double lam = st.uniform(-pi, pi);
    const std::int64_t k = st.uniform_int(0, 2);
    const double h = st.uniform(lo[k], hi[k]);
    if (n == 0) {
      rt.phi0 = phi;
      rt.lam0 = lam;
      rt.k0 = k;
      rt.h0 = h;
    }
    const geo::Lla back = geo::ecef_to_lla(geo::lla_to_ecef(geo::Lla{phi, lam, h}));
    rt.max_dh = std::fmax(rt.max_dh, std::fabs(back.h_m - h));
    rt.max_dlat = std::fmax(rt.max_dlat, std::fabs(back.lat_rad - phi) * a);
    rt.max_dlon = std::fmax(rt.max_dlon, std::fabs(geo::wrap_pi(back.lon_rad - lam)) * a * std::cos(phi));
  }
  rt.draws = st.draws();
  return rt;
}

// Relative difference of a numerical derivative to an analytic one; 0 for an analytic 0.
inline double cd_rel(double num, double ana) { return ana == 0.0 ? 0.0 : std::fabs(num - ana) / std::fabs(ana); }

template <int R, int C>
double worst_rel(const sim::Mat<R, C>& num, const sim::Mat<R, C>& ana) {
  double worst = 0.0;
  for (int i = 0; i < R; ++i)
    for (int j = 0; j < C; ++j) worst = std::fmax(worst, cd_rel(num.m[i][j], ana.m[i][j]));
  return worst;
}

// TV-GEO-006: central differences of enu_to_rbe, step 1 m; element (i, j) is d(r, B, E)_i / dp_j.
inline sim::Mat<3, 3> cd_jac_rbe_wrt_enu(const sim::geo::Site& s, const sim::Vec<3>& p) {
  sim::Mat<3, 3> n{};
  for (int j = 0; j < 3; ++j) {
    sim::Vec<3> pp = p, pm = p;
    pp.v[j] += 1.0;
    pm.v[j] -= 1.0;
    const sim::geo::Rbe a = sim::geo::enu_to_rbe(s, pp);
    const sim::geo::Rbe b = sim::geo::enu_to_rbe(s, pm);
    n.m[0][j] = (a.range_m - b.range_m) / 2.0;
    n.m[1][j] = (a.b_rad - b.b_rad) / 2.0;
    n.m[2][j] = (a.e_rad - b.e_rad) / 2.0;
  }
  return n;
}

// TV-GEO-009: central differences of uv_to_be, step 1e-5; element (a, b) is d(B, E)_a / d(u, v)_b.
inline sim::Mat<2, 2> cd_jac_be_wrt_uv(const sim::geo::Site& s, double u, double v) {
  const double hstep = 1e-5;
  sim::Mat<2, 2> n{};
  for (int b = 0; b < 2; ++b) {
    const double du = (b == 0) ? hstep : 0.0;
    const double dv = (b == 1) ? hstep : 0.0;
    const auto [bp, ep] = sim::geo::uv_to_be(s, u + du, v + dv);
    const auto [bm, em] = sim::geo::uv_to_be(s, u - du, v - dv);
    n.m[0][b] = (bp - bm) / (2.0 * hstep);
    n.m[1][b] = (ep - em) / (2.0 * hstep);
  }
  return n;
}

}  // namespace geotest
