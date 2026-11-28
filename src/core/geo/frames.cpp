// SPDX-License-Identifier: MIT
// src/core/geo/frames.cpp (sim_base). MDL-GEO-FRAMES-v1: EQ-04-001 - EQ-04-019, EQ-04-031 - EQ-04-035
// (CH04 4.1, 4.4). Every expression keeps the operation order written in
// CH04: left to right, parentheses first, products accumulated by ascending column (4.1.1).
// Domain checks negate the inequality of the domain (4.4.5), so a NaN argument that reaches a check gets that
// check's rule token (a NaN position gives GEO_R_MIN).
#include <cmath>
#include <utility>

#include <pharos/geo.hpp>

#include "core/constants.hpp"
#include "core/geo/detail.hpp"
#include "core/geo/errors.hpp"
#include "core/geo/geo_internal.hpp"

namespace sim::geo {

using constants::wgs84::a_m;  // EQ-04-001 inputs and derived constants (core/constants.hpp)
using constants::wgs84::e2;

// ---------------------------------------------------------------------------------------------
// Angles (EQ-04-011, EQ-04-012)
// ---------------------------------------------------------------------------------------------

// EQ-04-011: remainder is exact, so the bits do not depend on the machine. 2 pi_d is the exact double
// of pi_d (TWO_PI).
// SPEC-GAP: CH03 3.10.13 covers finite inputs only; +-inf and NaN give NaN here, with no rule raised.
double wrap_pi(double x) {
  const double y = std::remainder(x, constants::TWO_PI);
  return (y == -constants::PI) ? constants::PI : y;
}

double deg_to_rad(double x_deg) { return x_deg * constants::K_D2R; }

double rad_to_deg(double x_rad) { return x_rad / constants::K_D2R; }

// ---------------------------------------------------------------------------------------------
// Ellipsoid, LLA <-> ECEF (EQ-04-001 - EQ-04-004)
// ---------------------------------------------------------------------------------------------

// EQ-04-002: chi2 = 1 - e2 s s, chi = sqrt(chi2), N = a / chi, M = a (1 - e2) / (chi2 chi).
std::pair<double, double> curvature_radii(double lat_rad) {
  const double s = std::sin(lat_rad);
  const double chi2 = 1.0 - e2 * s * s;
  const double chi = std::sqrt(chi2);
  const double n = a_m / chi;
  const double m = (a_m * (1.0 - e2)) / (chi2 * chi);
  return {m, n};
}

// EQ-04-003
Vec<3> lla_to_ecef(const Lla& lla) {
  if (!(lla.h_m >= detail::kLlaHMin && lla.h_m <= detail::kLlaHMax)) throw DomainError(kRuleLlaHeight);
  const double s = std::sin(lla.lat_rad);
  const double c = std::cos(lla.lat_rad);
  const double chi2 = 1.0 - e2 * s * s;
  const double n = a_m / std::sqrt(chi2);
  const double h = lla.h_m;
  return Vec<3>{{((n + h) * c) * std::cos(lla.lon_rad), ((n + h) * c) * std::sin(lla.lon_rad),
                 (n * (1.0 - e2) + h) * s}};
}

// EQ-04-004, Vermeille closed form; the pseudocode of CH04 4.1.3 is normative (INF-NUM-v1 N8).
Lla ecef_to_lla(const Vec<3>& p_ecef_m) {
  const double x = p_ecef_m.v[0];
  const double y = p_ecef_m.v[1];
  const double z = p_ecef_m.v[2];
  const double a2 = a_m * a_m;
  const double e4 = e2 * e2;
  const double s2 = x * x + y * y;
  const double pv = s2 / a2;
  const double qv = ((1.0 - e2) * z * z) / a2;
  const double rv = (pv + qv - e4) / 6.0;
  if (!(rv > 0.0)) throw DomainError(kRuleEcefCore);  // within about 43 km of the Earth centre
  const double sv = (e4 * pv * qv) / (4.0 * rv * rv * rv);
  const double tv = std::cbrt(1.0 + sv + std::sqrt(sv * (2.0 + sv)));
  const double uv = rv * (1.0 + tv + 1.0 / tv);
  const double vv = std::sqrt(uv * uv + e4 * qv);
  const double wv = (e2 * (uv + vv - qv)) / (2.0 * vv);
  const double kv = std::sqrt(uv + vv + wv * wv) - wv;
  const double rho = std::sqrt(s2);
  const double d = (kv * rho) / (kv + e2);
  const double big_s = std::sqrt(d * d + z * z);
  Lla out{};
  out.lat_rad = 2.0 * std::atan2(z, d + big_s);
  out.lon_rad = (x == 0.0 && y == 0.0) ? 0.0 : wrap_pi(std::atan2(y, x));  // wrap: atan2(-0.0, x < 0) = -pi
  out.h_m = ((kv + e2 - 1.0) / kv) * big_s;
  return out;
}

// ---------------------------------------------------------------------------------------------
// Site, ECEF <-> ENU (EQ-04-005 - EQ-04-007), FACE basis (EQ-04-013), R_G (EQ-04-021)
// ---------------------------------------------------------------------------------------------

Site make_site(const Lla& lla, double face_az_rad, double tilt_rad) {
  Site s{};
  s.lla = lla;
  s.p_ecef_m = lla_to_ecef(lla);
  const double sp = std::sin(lla.lat_rad);
  const double cp = std::cos(lla.lat_rad);
  const double sl = std::sin(lla.lon_rad);
  const double cl = std::cos(lla.lon_rad);
  s.r_en = Mat<3, 3>{{{-sl, cl, 0.0}, {-sp * cl, -sp * sl, cp}, {cp * cl, cp * sl, sp}}};  // EQ-04-005
  const double sa = std::sin(face_az_rad);
  const double ca = std::cos(face_az_rad);
  const double se = std::sin(tilt_rad);
  const double ce = std::cos(tilt_rad);
  s.r_fe = Mat<3, 3>{{{ca, -sa, 0.0}, {ce * sa, ce * ca, se}, {-se * sa, -se * ca, ce}}};  // EQ-04-013
  s.face_az_rad = face_az_rad;
  s.tilt_rad = tilt_rad;
  const auto [m, n] = curvature_radii(lla.lat_rad);
  s.rg_m = std::sqrt(m * n);  // EQ-04-021
  return s;
}

// EQ-04-006: the difference P - P_s first, component by component, then the rotation.
Vec<3> ecef_to_enu(const Site& site, const Vec<3>& p_ecef_m) {
  const Vec<3> d{{p_ecef_m.v[0] - site.p_ecef_m.v[0], p_ecef_m.v[1] - site.p_ecef_m.v[1],
                  p_ecef_m.v[2] - site.p_ecef_m.v[2]}};
  return detail::mul(site.r_en, d);
}

// EQ-04-007: P = P_s + R_EN^T p.
Vec<3> enu_to_ecef(const Site& site, const Vec<3>& p_enu_m) {
  const Vec<3> q = detail::mul_t(site.r_en, p_enu_m);
  return Vec<3>{{site.p_ecef_m.v[0] + q.v[0], site.p_ecef_m.v[1] + q.v[1], site.p_ecef_m.v[2] + q.v[2]}};
}

Vec<3> rot_ecef_to_enu(const Site& site, const Vec<3>& v) { return detail::mul(site.r_en, v); }

Vec<3> rot_enu_to_ecef(const Site& site, const Vec<3>& v) { return detail::mul_t(site.r_en, v); }

// ---------------------------------------------------------------------------------------------
// ENU <-> BE (EQ-04-008 - EQ-04-010)
// ---------------------------------------------------------------------------------------------

// EQ-04-008 with alpha = b + alpha_f made first (EQ-04-018 note).
Vec<3> dir_enu(const Site& site, double b_rad, double e_rad) {
  const double alpha = b_rad + site.face_az_rad;
  const double ce = std::cos(e_rad);
  return Vec<3>{{ce * std::sin(alpha), ce * std::cos(alpha), std::sin(e_rad)}};
}

// EQ-04-009 with the zenith rule (s2 == 0 -> alpha = 0, whatever the signs of the zeros).
Rbe enu_to_rbe(const Site& site, const Vec<3>& p_enu_m) {
  const double x = p_enu_m.v[0];
  const double y = p_enu_m.v[1];
  const double z = p_enu_m.v[2];
  const double s2 = x * x + y * y;
  const double rho = std::sqrt(s2);
  const double r = std::sqrt(s2 + z * z);
  if (!(r >= detail::kRMinM)) throw DomainError(kRuleRMin);
  const double alpha = (s2 == 0.0) ? 0.0 : std::atan2(x, y);  // first argument: east
  return Rbe{r, wrap_pi(alpha - site.face_az_rad), std::atan2(z, rho)};
}

// EQ-04-010
Vec<3> rbe_to_enu(const Site& site, const Rbe& rbe) {
  const double alpha = rbe.b_rad + site.face_az_rad;
  const double rc = rbe.range_m * std::cos(rbe.e_rad);
  return Vec<3>{{rc * std::sin(alpha), rc * std::cos(alpha), rbe.range_m * std::sin(rbe.e_rad)}};
}

// ---------------------------------------------------------------------------------------------
// FACE and UV (EQ-04-013 - EQ-04-017)
// ---------------------------------------------------------------------------------------------

// EQ-04-014: p_f = R_FE p; r is the EQ-04-009 r from the ENU components, not |p_f|.
Uvw enu_to_uvw(const Site& site, const Vec<3>& p_enu_m) {
  const double x = p_enu_m.v[0];
  const double y = p_enu_m.v[1];
  const double z = p_enu_m.v[2];
  const double s2 = x * x + y * y;
  const double r = std::sqrt(s2 + z * z);
  if (!(r >= detail::kRMinM)) throw DomainError(kRuleRMin);
  const Vec<3> pf = detail::mul(site.r_fe, p_enu_m);
  return Uvw{pf.v[0] / r, pf.v[2] / r, pf.v[1] / r};
}

// sin e_b and cos e_b are the elements r_fe[1][2] and r_fe[2][2] (EQ-04-013): the same bits as
// std::sin(tilt_rad) and std::cos(tilt_rad), without evaluating them again.
// EQ-04-015
Uvw rbe_to_uvw(const Site& site, double b_rad, double e_rad) {
  const double st = site.r_fe.m[1][2];
  const double ct = site.r_fe.m[2][2];
  const double ce = std::cos(e_rad);
  const double se = std::sin(e_rad);
  const double cb = std::cos(b_rad);
  const double sb = std::sin(b_rad);
  return Uvw{ce * sb, se * ct - ce * cb * st, se * st + ce * cb * ct};
}

// EQ-04-016
std::pair<double, double> uv_to_be(const Site& site, double u, double v) {
  const double arg = (1.0 - u * u) - v * v;
  if (!(arg >= detail::kUvArgMin)) throw DomainError(kRuleUvEdge);
  const double w = std::sqrt(arg);
  const double st = site.r_fe.m[1][2];
  const double ct = site.r_fe.m[2][2];
  const double c_h = w * ct - v * st;  // cos E cos B
  const double s_e = v * ct + w * st;  // sin E
  return {wrap_pi(std::atan2(u, c_h)), std::atan2(s_e, std::sqrt(u * u + c_h * c_h))};
}

// EQ-04-017
double off_normal_rad(const Uvw& d) { return std::atan2(std::sqrt(d.u * d.u + d.v * d.v), d.w); }

// EQ-04-018: gamma = 2 asin(|d_t - d_b| / 2), |.| = sqrt((dx dx + dy dy) + dz dz). For two opposite unit
// vectors the rounded half norm q can exceed 1 by an ulp; q is then taken as 1, so gamma is 2 asin(1).
double off_boresight_rad(const Vec<3>& d_t, const Vec<3>& d_b) {
  const Vec<3> dd{{d_t.v[0] - d_b.v[0], d_t.v[1] - d_b.v[1], d_t.v[2] - d_b.v[2]}};
  const double q = 0.5 * detail::norm(dd);
  return 2.0 * std::asin(q > 1.0 ? 1.0 : q);
}

// EQ-04-018 delta terms (4.4.6).
OffAxis off_axis(const Site&, double b_t_rad, double e_t_rad, double b_hat_rad, double e_hat_rad) {
  return OffAxis{wrap_pi(b_t_rad - b_hat_rad), e_t_rad - e_hat_rad};
}

// ---------------------------------------------------------------------------------------------
// Jacobians and rates (EQ-04-031 - EQ-04-035)
// ---------------------------------------------------------------------------------------------

namespace {

struct RangeParts {
  double rho2, rho, r2, r;
};

// rho2 = x x + y y, rho = sqrt(rho2), r2 = rho2 + z z, r = sqrt(r2) (4.4.2, 4.4.3).
RangeParts range_parts(const Vec<3>& p) noexcept {
  RangeParts k{};
  k.rho2 = p.v[0] * p.v[0] + p.v[1] * p.v[1];
  k.rho = std::sqrt(k.rho2);
  k.r2 = k.rho2 + p.v[2] * p.v[2];
  k.r = std::sqrt(k.r2);
  return k;
}

// Domain of EQ-04-031 and EQ-04-033 (4.4.5): r first, then the zenith threshold.
void check_r_and_zenith(const RangeParts& k) {
  if (!(k.r >= detail::kRMinM)) throw DomainError(kRuleRMin);
  if (!(k.rho >= detail::kCosEMinLin * k.r)) throw DomainError(kRuleZenith);
}

}  // namespace

// EQ-04-031
Mat<3, 3> jac_rbe_wrt_enu(const Vec<3>& p_enu_m) {
  const RangeParts k = range_parts(p_enu_m);
  check_r_and_zenith(k);
  const double x = p_enu_m.v[0];
  const double y = p_enu_m.v[1];
  const double z = p_enu_m.v[2];
  const double r2rho = k.r2 * k.rho;
  return Mat<3, 3>{{{x / k.r, y / k.r, z / k.r},
                    {y / k.rho2, -x / k.rho2, 0.0},
                    {-(x * z) / r2rho, -(y * z) / r2rho, k.rho / k.r2}}};
}

// EQ-04-032, alpha = B + alpha_f. No domain rule is given for this inverse Jacobian.
Mat<3, 3> jac_enu_wrt_rbe(const Site& site, const Rbe& rbe) {
  const double alpha = rbe.b_rad + site.face_az_rad;
  const double sa = std::sin(alpha);
  const double ca = std::cos(alpha);
  const double se = std::sin(rbe.e_rad);
  const double ce = std::cos(rbe.e_rad);
  const double r = rbe.range_m;
  return Mat<3, 3>{{{ce * sa, r * ce * ca, -r * se * sa},
                    {ce * ca, -r * ce * sa, -r * se * ca},
                    {se, 0.0, r * ce}}};
}

// EQ-04-033 in the order of 4.4.3; defined at the zenith.
double range_rate(const Vec<3>& p, const Vec<3>& v) {
  const RangeParts k = range_parts(p);
  if (!(k.r >= detail::kRMinM)) throw DomainError(kRuleRMin);
  const double sv = p.v[0] * v.v[0] + p.v[1] * v.v[1];
  return (sv + p.v[2] * v.v[2]) / k.r;
}

// EQ-04-035 (experimental, 4.4.4). d = R_FE^T (u, w, v), d_u d = R_FE^T (1, -u/w, 0), d_v d = R_FE^T (0, -v/w, 1);
// grad B = (d_N, -d_E, 0) / h2, grad E = (0, 0, 1) / sqrt(h2), h2 = d_E d_E + d_N d_N, in the operation order of
// 4.4.4. Domain: arg >= 1e-12 (GEO_UV_EDGE), sqrt(h2) >= 1e-6 (GEO_ZENITH; d at the local zenith).
Mat<2, 2> jac_be_wrt_uv(const Site& site, double u, double v) {
  const double arg = (1.0 - u * u) - v * v;
  if (!(arg >= detail::kUvArgMin)) throw DomainError(kRuleUvEdge);
  const double w = std::sqrt(arg);
  const Vec<3> d = detail::mul_t(site.r_fe, Vec<3>{{u, w, v}});
  const Vec<3> d_du = detail::mul_t(site.r_fe, Vec<3>{{1.0, -u / w, 0.0}});
  const Vec<3> d_dv = detail::mul_t(site.r_fe, Vec<3>{{0.0, -v / w, 1.0}});
  const double de = d.v[0];
  const double dn = d.v[1];
  const double h2 = de * de + dn * dn;
  const double ch = std::sqrt(h2);
  if (!(ch >= detail::kCosEMinLin)) throw DomainError(kRuleZenith);
  const Vec<3> g_b{{dn / h2, -de / h2, 0.0}};
  const Vec<3> g_e{{0.0, 0.0, 1.0 / ch}};
  return Mat<2, 2>{{{detail::dot(g_b, d_du), detail::dot(g_b, d_dv)},
                    {detail::dot(g_e, d_du), detail::dot(g_e, d_dv)}}};
}

}  // namespace sim::geo
