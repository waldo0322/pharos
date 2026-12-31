// SPDX-License-Identifier: MIT
// tests/harness/bindings/bind_geo.cpp. Bindings of the CH04 test vectors TV-GEO-001 .. TV-GEO-015, 017, 018,
// 020 .. 023 to the geo unit. Input and expected keys: the docstring of tools/python/ch04/tv_emit.py. A
// sim::geo::DomainError becomes the expected key "error" with its rule token.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <pharos/geo.hpp>
#include <pharos/types.hpp>

#include "bindings/bindings.hpp"
#include "core/geo/errors.hpp"
#include "core/geo/geo_internal.hpp"

namespace sim::test::tv {

namespace {

using sim::Mat;
using sim::Vec;
namespace geo = sim::geo;

Vec<3> vec3(const std::vector<double>& x) {
  if (x.size() != 3) throw TvError("a 3-vector input has " + std::to_string(x.size()) + " elements");
  return Vec<3>{{x[0], x[1], x[2]}};
}

std::vector<double> list(const Vec<3>& v) { return {v.v[0], v.v[1], v.v[2]}; }

template <int R, int C>
std::vector<std::vector<double>> rows(const Mat<R, C>& m) {
  std::vector<std::vector<double>> out(R, std::vector<double>(C));
  for (int i = 0; i < R; ++i)
    for (int j = 0; j < C; ++j) out[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = m.m[i][j];
  return out;
}

double rad(double deg) { return geo::deg_to_rad(deg); }
double deg(double r) { return geo::rad_to_deg(r); }

// A site at (lat, lon, h) in deg, deg, m with the given face azimuth and tilt in deg (EQ-04-012 conversions).
geo::Site site_at(double lat, double lon, double h, double face_az_deg = 0.0, double tilt_deg = 15.0) {
  return geo::make_site(geo::Lla{rad(lat), rad(lon), h}, rad(face_az_deg), rad(tilt_deg));
}

geo::GeoConfig config(const geo::Site& s, geo::LosVariant los = geo::LosVariant::Spherical, double dndh = -3.9e-8,
                      double td_s = 1000 / 1e6) {
  return geo::make_geo_config(s, geo::EarthVariant::CurvedSphere, los, dndh, td_s);
}

// max |Ja - Jn| / max |Ja| of tv_geo_frames.py (relerr), the central-difference checks of TV-GEO-006, 009.
template <class A, class N>
double rel_err(const A& ja, const N& jn) {
  double num = 0.0, den = 0.0;
  for (std::size_t i = 0; i < ja.size(); ++i)
    for (std::size_t j = 0; j < ja[i].size(); ++j) {
      num = std::max(num, std::fabs(ja[i][j] - jn[i][j]));
      den = std::max(den, std::fabs(ja[i][j]));
    }
  return num / den;
}

void geo_001(const CaseContext& cx, Actuals& out) {
  out.f64s("p_ecef_m", list(geo::lla_to_ecef(geo::Lla{rad(cx.in.f64("lat_deg")), rad(cx.in.f64("lon_deg")),
                                                     cx.in.f64("h_m")})));
}

void geo_002(const CaseContext& cx, Actuals& out) {
  try {
    const geo::Lla l = geo::ecef_to_lla(vec3(cx.in.f64s("p_ecef_m")));
    out.f64("lat_deg", deg(l.lat_rad));
    out.f64("lon_deg", deg(l.lon_rad));
    out.f64("h_m", l.h_m);
  } catch (const geo::DomainError& e) {
    out.str("error", e.rule);
  }
}

void geo_003(const CaseContext& cx, Actuals& out) {
  const geo::Site s = site_at(cx.in.f64("site_lat_deg"), cx.in.f64("site_lon_deg"), cx.in.f64("site_h_m"));
  if (cx.in.str("op") == "site_ecef") {
    out.f64s("p_ecef_m", list(s.p_ecef_m));
    return;
  }
  const Vec<3> p = geo::lla_to_ecef(geo::Lla{rad(cx.in.f64("lat_deg")), rad(cx.in.f64("lon_deg")), cx.in.f64("h_m")});
  out.f64s("p_enu_m", list(geo::ecef_to_enu(s, p)));
}

void geo_004(const CaseContext& cx, Actuals& out) {
  const geo::Site s = site_at(0.0, 0.0, 0.0, cx.in.f64("face_az_deg"));
  const bool round_trip = cx.in.str("op") == "RBE";
  try {
    const geo::Rbe r = geo::enu_to_rbe(s, vec3(cx.in.f64s("p_enu_m")));
    out.f64("range_m", r.range_m);
    out.f64("b_rad", r.b_rad);
    out.f64("e_rad", r.e_rad);
    if (round_trip) out.f64s("p_back_m", list(geo::rbe_to_enu(s, r)));
  } catch (const geo::DomainError& e) {
    out.str("error", e.rule);
  }
}

void geo_005(const CaseContext& cx, Actuals& out) {
  const Inputs& in = cx.in;
  const geo::Site s = site_at(0.0, 0.0, 0.0, 0.0, in.f64("tilt_deg"));
  const geo::Uvw w = geo::rbe_to_uvw(s, rad(in.f64("b_deg")), rad(in.f64("e_deg")));
  const auto [b, e] = geo::uv_to_be(s, w.u, w.v);
  out.f64("u", w.u);
  out.f64("v", w.v);
  out.f64("w", w.w);
  out.f64("b_back_rad", b);
  out.f64("e_back_rad", e);
}

void geo_006(const CaseContext& cx, Actuals& out) {
  const Vec<3> p = vec3(cx.in.f64s("p_enu_m"));
  try {
    const auto ja = rows(geo::jac_rbe_wrt_enu(p));
    const geo::Site s = site_at(0.0, 0.0, 0.0);
    std::vector<std::vector<double>> jn(3, std::vector<double>(3));
    for (int j = 0; j < 3; ++j) {  // central differences, step 1 m
      Vec<3> a = p, b = p;
      a.v[j] += 1.0;
      b.v[j] -= 1.0;
      const geo::Rbe ra = geo::enu_to_rbe(s, a), rb = geo::enu_to_rbe(s, b);
      const double d[3] = {ra.range_m - rb.range_m, ra.b_rad - rb.b_rad, ra.e_rad - rb.e_rad};
      for (int i = 0; i < 3; ++i) jn[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = d[i] / 2.0;
    }
    out.f64_matrix("jac", ja);
    out.boolean("central_diff_ok", rel_err(ja, jn) <= 1e-6);
  } catch (const geo::DomainError& e) {
    out.str("error", e.rule);
  }
}

void geo_007(const CaseContext& cx, Actuals& out) {
  const geo::Site s = site_at(0.0, 0.0, 0.0, cx.in.f64("face_az_deg"));
  out.f64_matrix("jac", rows(geo::jac_enu_wrt_rbe(
                            s, geo::Rbe{cx.in.f64("range_m"), rad(cx.in.f64("b_deg")), rad(cx.in.f64("e_deg"))})));
}

void geo_008(const CaseContext& cx, Actuals& out) {
  const Vec<3> p = vec3(cx.in.f64s("p_enu_m")), v = vec3(cx.in.f64s("v_enu_mps"));
  const double rdot = geo::range_rate(p, v);
  out.f64("range_rate", rdot);
  if (cx.in.str("op") == "ZENITH") return;
  const geo::Site s = site_at(0.0, 0.0, 0.0);
  constexpr double dt = 1e-3;  // position central difference, +-1 ms
  Vec<3> a = p, b = p;
  for (int i = 0; i < 3; ++i) {
    a.v[i] += v.v[i] * dt;
    b.v[i] -= v.v[i] * dt;
  }
  const double num = (geo::enu_to_rbe(s, a).range_m - geo::enu_to_rbe(s, b).range_m) / (2 * dt);
  out.boolean("central_diff_ok", std::fabs(rdot - num) <= 1e-8 * std::fabs(rdot));
}

void geo_009(const CaseContext& cx, Actuals& out) {
  const geo::Site s = site_at(0.0, 0.0, 0.0, cx.in.f64("face_az_deg"), cx.in.f64("tilt_deg"));
  const double u = cx.in.f64("u"), v = cx.in.f64("v");
  const auto ja = rows(geo::jac_be_wrt_uv(s, u, v));
  constexpr double h = 1e-5;  // central differences of uv_to_be
  std::vector<std::vector<double>> jn(2, std::vector<double>(2));
  const auto ub = [&](double uu, double vv) { return geo::uv_to_be(s, uu, vv); };
  const auto du_p = ub(u + h, v), du_m = ub(u - h, v), dv_p = ub(u, v + h), dv_m = ub(u, v - h);
  jn[0][0] = geo::wrap_pi(du_p.first - du_m.first) / (2 * h);
  jn[0][1] = geo::wrap_pi(dv_p.first - dv_m.first) / (2 * h);
  jn[1][0] = (du_p.second - du_m.second) / (2 * h);
  jn[1][1] = (dv_p.second - dv_m.second) / (2 * h);
  out.f64_matrix("jac", ja);
  out.boolean("central_diff_ok", rel_err(ja, jn) <= 1e-6);
}

void geo_010(const CaseContext& cx, Actuals& out) {
  const double lat = cx.in.f64("lat_deg");
  const geo::Site s = site_at(lat, cx.in.f64("lon_deg"), cx.in.f64("h_m"));
  const auto [m, n] = geo::curvature_radii(rad(lat));
  out.f64("m_m", m);
  out.f64("n_m", n);
  out.f64("rg_m", s.rg_m);
  out.f64s("c_enu_m", list(geo::ecef_to_enu(s, geo::sphere_center_ecef(s))));
}

void geo_011(const CaseContext& cx, Actuals& out) {
  const geo::Site s = site_at(0.0, 0.0, cx.in.f64("site_h_m"));
  const Vec<3> p = vec3(cx.in.f64s("p_enu_m"));
  const double dndh = cx.in.f64("dndh_perm");
  out.boolean("visible_spherical", geo::los_visible(config(s, geo::LosVariant::Spherical, dndh), p));
  out.boolean("visible_effective", geo::los_visible(config(s, geo::LosVariant::EffectiveEarth, dndh), p));
}

void geo_012(const CaseContext& cx, Actuals& out) {
  const double hs = cx.in.f64("site_h_m"), ht = cx.in.f64("h_t_m");
  const geo::Site s = site_at(0.0, 0.0, hs);
  const double rg = s.rg_m;
  const double ke = config(s, geo::LosVariant::EffectiveEarth, cx.in.f64("dndh_perm")).k_eff;
  out.f64("s_h_spherical_m", rg * (geo::horizon_angle_rad(hs, rg) + geo::horizon_angle_rad(ht, rg)));
  out.f64("s_h_effective_m",
          ke * rg * (geo::horizon_angle_rad(hs, ke * rg) + geo::horizon_angle_rad(ht, ke * rg)));
}

void geo_013(const CaseContext& cx, Actuals& out) {
  const geo::GeoConfig c = config(site_at(0.0, 0.0, 0.0, 0.0, cx.in.f64("tilt_deg")));
  out.boolean("inside", geo::fov_angle_inside(c, cx.in.f64("b_rad"), cx.in.f64("e_rad")));
}

void geo_014(const CaseContext& cx, Actuals& out) {
  const geo::GeoConfig c = config(site_at(0.0, 0.0, 0.0), geo::LosVariant::Spherical, -3.9e-8, cx.in.f64("t_d_s"));
  const auto [rmin, rmax] = geo::range_window_m(c, cx.in.f64("tau_e_s"));
  out.f64("r_min_m", rmin);
  out.f64("r_max_m", rmax);
}

// EQ-04-027 against the ellipsoid (4.2.5 table). The ellipsoid drop at azimuth a is the depth delta below the
// tangent-plane point (d sin a, d cos a, 0) where the ellipsoid height (EQ-04-004) is 0. 4.2.5 gives no method:
// bisection on [0, 5000] m, 200 steps, as tv_geo_earth.py ell_drop does. Height column: EQ-04-024 point at arc d
// and h_G, compared with its ellipsoid height.
void geo_015(const CaseContext& cx, Actuals& out) {
  const geo::Site s = site_at(cx.in.f64("lat_deg"), 0.0, 0.0);
  const double d = cx.in.f64("d_m");
  const std::int64_t step = cx.in.i64("az_step_deg"), h_step = cx.in.i64("h_az_step_deg");
  if (step <= 0 || h_step <= 0) throw TvError("azimuth steps must be positive");
  const double rg = s.rg_m;
  const double d_sph = rg - std::sqrt(rg * rg - d * d);
  double dmin = HUGE_VAL, dmax = -HUGE_VAL, dev = 0.0, north = 0.0, south = 0.0;
  for (std::int64_t az = 0; az < 360; az += step) {
    const double a = rad(static_cast<double>(az));
    double lo = 0.0, hi = 5000.0;
    for (int it = 0; it < 200; ++it) {
      const double mid = 0.5 * (lo + hi);
      if (geo::ecef_to_lla(geo::enu_to_ecef(s, Vec<3>{{d * std::sin(a), d * std::cos(a), -mid}})).h_m > 0.0) lo = mid;
      else hi = mid;
    }
    const double drop = 0.5 * (lo + hi);
    dmin = std::fmin(dmin, drop);
    dmax = std::fmax(dmax, drop);
    dev = std::fmax(dev, std::fabs(drop - d_sph));
    if (az == 0) north = drop;
    if (az == 180) south = drop;
  }
  double h_err = 0.0;
  const std::vector<double> heights = cx.in.f64s("heights_m");
  for (std::int64_t az = 0; az < 360; az += h_step)
    for (const double hg : heights) {
      const Vec<3> p = geo::sphere_to_enu(s, d, rad(static_cast<double>(az)), hg);
      h_err = std::fmax(h_err, std::fabs(geo::ecef_to_lla(geo::enu_to_ecef(s, p)).h_m - hg));
    }
  out.f64("sphere_drop_m", d_sph);
  out.f64("ell_drop_min_m", dmin);
  out.f64("ell_drop_max_m", dmax);
  out.f64("max_dev_m", dev);
  out.f64("spread_m", dmax - dmin);
  out.f64("max_h_err_m", h_err);
  if (cx.in.boolean("north_south")) {
    if (360 % step != 0 || 180 % step != 0) throw TvError("north and south need azimuths 0 and 180 on the grid");
    out.f64("drop_north_m", north);
    out.f64("drop_south_m", south);
  }
}

void geo_017(const CaseContext& cx, Actuals& out) { out.f64("wrapped_rad", geo::wrap_pi(cx.in.f64("x_rad"))); }

void geo_018(const CaseContext& cx, Actuals& out) { out.f64("x_rad", geo::deg_to_rad(cx.in.f64("x_deg"))); }

void geo_020(const CaseContext& cx, Actuals& out) {
  const geo::Site s = site_at(0.0, 0.0, 0.0);
  const double bt = rad(cx.in.f64("bt_deg")), et = rad(cx.in.f64("et_deg"));
  const double bh = rad(cx.in.f64("bh_deg")), eh = rad(cx.in.f64("eh_deg"));
  const geo::OffAxis o = geo::off_axis(s, bt, et, bh, eh);
  out.f64("d_b_deg", deg(o.d_b_rad));
  out.f64("d_e_deg", deg(o.d_e_rad));
  out.f64("gamma_deg", deg(geo::off_boresight_rad(geo::dir_enu(s, bt, et), geo::dir_enu(s, bh, eh))));
}

void geo_021(const CaseContext& cx, Actuals& out) {
  const double ht = cx.in.f64("h_t_m"), slant = cx.in.f64("slant_m");
  const geo::Site s = site_at(0.0, 0.0, 0.0);
  // The slant range is reached on the sphere by bisection of the arc on [70, 80] km, 100 steps (tv_geo_earth.py).
  double lo = 70000.0, hi = 80000.0, mid = 0.0;
  for (int i = 0; i < 100; ++i) {
    mid = 0.5 * (lo + hi);
    if (geo::enu_to_rbe(s, geo::sphere_to_enu(s, mid, 0.0, ht)).range_m < slant) lo = mid;
    else hi = mid;
  }
  // The flat value uses the 80 km slant range as the horizontal distance.
  out.f64("flat_e_deg", deg(std::atan2(ht, slant)));
  out.f64("arc_m", mid);
  out.f64("curved_e_deg", deg(geo::enu_to_rbe(s, geo::sphere_to_enu(s, mid, 0.0, ht)).e_rad));
}

void geo_022(const CaseContext& cx, Actuals& out) {
  const geo::Site s = site_at(cx.in.f64("lat_deg"), cx.in.f64("lon_deg"), cx.in.f64("h_m"));
  const geo::SphereCoords sc = geo::enu_to_sphere(s, vec3(cx.in.f64s("p_enu_m")));
  const Mat<3, 3> b = geo::local_basis(s, sc.u_hat);
  out.f64("h_g_m", sc.h_g_m);
  out.f64("psi_rad", sc.psi_rad);
  out.f64s("e_hat", std::span<const double>(b.m[0], 3));
  out.f64s("n_hat", std::span<const double>(b.m[1], 3));
}

void geo_023(const CaseContext& cx, Actuals& out) {
  const geo::Coverage cov = geo::coverage(config(site_at(0.0, 0.0, 0.0)), vec3(cx.in.f64s("p_enu_m")),
                                          cx.in.f64("tau_e_s"), cx.in.f64("margin_m"));
  out.boolean("inside", cov.inside);
  out.str("reason", geo::coverage_reason_token(cov.reason));
}

constexpr std::array<Binding, 21> kGeo = {{
    {"TV-GEO-001", Runner::kEngine, geo_001}, {"TV-GEO-002", Runner::kEngine, geo_002},
    {"TV-GEO-003", Runner::kEngine, geo_003}, {"TV-GEO-004", Runner::kEngine, geo_004},
    {"TV-GEO-005", Runner::kEngine, geo_005}, {"TV-GEO-006", Runner::kEngine, geo_006},
    {"TV-GEO-007", Runner::kEngine, geo_007}, {"TV-GEO-008", Runner::kEngine, geo_008},
    {"TV-GEO-009", Runner::kEngine, geo_009}, {"TV-GEO-010", Runner::kEngine, geo_010},
    {"TV-GEO-011", Runner::kEngine, geo_011}, {"TV-GEO-012", Runner::kEngine, geo_012},
    {"TV-GEO-013", Runner::kEngine, geo_013}, {"TV-GEO-014", Runner::kEngine, geo_014},
    {"TV-GEO-015", Runner::kEngine, geo_015}, {"TV-GEO-017", Runner::kEngine, geo_017},
    {"TV-GEO-018", Runner::kEngine, geo_018}, {"TV-GEO-020", Runner::kEngine, geo_020},
    {"TV-GEO-021", Runner::kEngine, geo_021}, {"TV-GEO-022", Runner::kEngine, geo_022},
    {"TV-GEO-023", Runner::kEngine, geo_023},
}};

}  // namespace

std::span<const Binding> geo_bindings() { return kGeo; }

}  // namespace sim::test::tv
