// SPDX-License-Identifier: MIT
// CH06 6.6a, 6.8, 6.9: TV-RAD-022, TV-RAD-024, the 6.8.3 UV-EXACT example, REQ-RAD-013, -019, -020.
#include <array>
#include <cmath>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo.hpp>

#include "radar_test_util.hpp"
#include "world/radar/look_combine.hpp"
#include "world/radar/monopulse.hpp"
#include "world/radar/multitarget.hpp"
#include "world/radar/pattern.hpp"

using namespace sim::world::radar;
using radartest::deg;
using radartest::lin;
using radartest::rel;
using radartest::to_deg;

namespace {

const sim::geo::GeoConfig& geo() {
  static const sim::geo::GeoConfig g = radartest::make_geo();
  return g;
}
const AntennaPattern& blair_pi() {
  static const AntennaPattern p(PatternVariant::BLAIR_PI, AngleArg::BE_SEPARABLE, PatternNorm::PUBLISHED, geo().site);
  return p;
}

double mrad(double x) { return x * 1e3; }

}  // namespace

TEST_CASE("TV-RAD-022 angle standard deviation estimate (EQ-06-051, EQ-06-084)", "[radar][monopulse][TV-RAD-022][TST-RAD-011]") {
  const double km0 = 48.0;
  const double snr[4] = {13, 15, 20, 25};
  const double v0[4] = {3.3806, 2.6611, 1.4805, 0.8297};
  for (int q = 0; q < 4; ++q)
    CHECK(std::fabs(mrad(sigma_estimate(km0, lin(snr[q]), 0.0, 1.0, SigmaModel::BLAIR_249, kRatioMax)) - v0[q]) <= 1e-4);
  const double km60 = mono_slope(deg(60.0), kKm0PerRad);
  CHECK(std::fabs(km60 - 24.0) <= 1e-12);
  CHECK(std::fabs(mrad(sigma_estimate(km60, lin(15.0), 0.0, 1.0, SigmaModel::BLAIR_249, kRatioMax)) - 5.3221) <= 1e-4);
  CHECK(std::fabs(mrad(sigma_estimate(km60, lin(20.0), 0.0, 1.0, SigmaModel::BLAIR_249, kRatioMax)) - 2.9610) <= 1e-4);
  CHECK(std::fabs(mrad(sigma_estimate(km0, lin(20.0), 1.0, 1.0, SigmaModel::BLAIR_249, kRatioMax)) - 1.4824) <= 1e-4);
  CHECK(std::fabs(mrad(sigma_estimate(km0, lin(20.0), 2.0, 1.0, SigmaModel::BLAIR_249, kRatioMax)) - 1.4879) <= 1e-4);
  // EQ-06-084 extra rows.
  CHECK(std::fabs(mrad(sigma_estimate(km0, lin(20.0), 1.0, 1.0, SigmaModel::OFFAXIS, kRatioMax)) - 2.0989909) <= 1e-4);
  CHECK(std::fabs(mrad(sigma_estimate(km0, lin(20.0), 2.0, 1.0, SigmaModel::OFFAXIS, kRatioMax)) - 3.3237581) <= 1e-4);
  CHECK(std::fabs(mrad(sigma_estimate(km0, lin(20.0), 3.0, 1.0, SigmaModel::OFFAXIS, kRatioMax)) - 3.3237581) <= 1e-4);
  CHECK(std::fabs(mrad(sigma_estimate(km0, 60.0, 0.0, 3.0, SigmaModel::BLAIR_249, kRatioMax)) - 1.9493598) <= 1e-4);
  CHECK(std::fabs(mrad(sigma_estimate(km0, 60.0, 0.5, 3.0, SigmaModel::BLAIR_249, kRatioMax)) - 1.9524033) <= 1e-4);
  CHECK(std::fabs(mrad(sigma_estimate(km0, 60.0, 0.0, 3.0, SigmaModel::OFFAXIS, kRatioMax)) - 1.9493598) <= 1e-4);
  CHECK(std::fabs(mrad(sigma_estimate(km0, 60.0, 0.5, 3.0, SigmaModel::OFFAXIS, kRatioMax)) - 2.1904562) <= 1e-4);
  // r = 3 is clipped to r_max = 2 (EQ-06-052), negative ratios symmetrically.
  CHECK(sigma_estimate(km0, 100.0, 3.0, 1.0, SigmaModel::BLAIR_249, kRatioMax) ==
        sigma_estimate(km0, 100.0, 2.0, 1.0, SigmaModel::BLAIR_249, kRatioMax));
  CHECK(sigma_estimate(km0, 100.0, -3.0, 1.0, SigmaModel::BLAIR_249, kRatioMax) ==
        sigma_estimate(km0, 100.0, 2.0, 1.0, SigmaModel::BLAIR_249, kRatioMax));
}

TEST_CASE("TV-RAD-024 two targets in one bin, noise 0 (REQ-RAD-013)", "[radar][multitgt][TV-RAD-024]") {
  const AxisPoint xp = blair_pi().axis_args(deg(0.0), deg(15.0));
  struct T { double b, e, g, phi; sim::world::TargetId id; };
  const T ts[2] = {{0.20, 14.90, std::sqrt(2.0 * 100.0), 0.3, 1}, {-0.40, 15.25, std::sqrt(2.0 * lin(17.0)), 2.1, 2}};
  std::array<Contribution, 2> c{};
  for (int q = 0; q < 2; ++q) {
    const AxisPoint xt = blair_pi().axis_args(deg(ts[q].b), deg(ts[q].e));
    const PatternValue pv = blair_pi().eval(xt, xp);
    const Cplx a{ts[q].g * std::cos(ts[q].phi), ts[q].g * std::sin(ts[q].phi)};
    const Cplx as = scale(a, pv.sigma);
    c[static_cast<std::size_t>(q)] = Contribution{ts[q].id, 0, scale(as, pv.sigma), scale(as, pv.delta_e),
                                                  scale(as, pv.delta_b), xt, 1e5,
                                                  std::fabs(ts[q].g * pv.sigma * pv.sigma)};  // |alpha Sigma^2|
  }
  const BinSums s = bin_sums(c);
  CHECK(rel(s.s.re, 8.923323) <= 1e-6);
  CHECK(rel(s.s.im, 12.088385) <= 1e-6);
  CHECK(rel(s.de.re, -1.969381) <= 1e-6);
  CHECK(rel(s.de.im, 1.223561) <= 1e-6);
  CHECK(rel(s.db.re, 3.585569) <= 1e-6);
  CHECK(rel(s.db.im, -1.837095) <= 1e-6);
  const double r = 0.5 * norm2(s.s);
  CHECK(rel(r, 112.877374) <= 1e-6);
  CHECK(std::fabs(radartest::db(r) - 20.5261) <= 5e-5);
  CHECK(rel(mono_ratio(s.s, s.de), -0.012326) <= 1e-4);  // 6-decimal table values
  CHECK(rel(mono_ratio(s.s, s.db), 0.043355) <= 1e-4);
  CHECK(provenance_dwell(c) == 1);  // EQ-06-040: target A, MERGED (two contributors)
  // Ties go to the smaller TargetId.
  std::array<Contribution, 2> tie{c[1], c[1]};
  tie[0].n = 9;
  tie[1].n = 4;
  CHECK(provenance_dwell(tie) == 4);
  // The comparison is phase-free: the same magnitude with another phase is still a tie (EQ-06-040).
  tie[0].ass = Cplx{tie[0].ass.im, -tie[0].ass.re};
  CHECK(provenance_dwell(tie) == 4);
  std::swap(tie[0].n, tie[1].n);
  CHECK(provenance_dwell(tie) == 4);
}

TEST_CASE("REQ-RAD-020 W-MONODOMAIN and the clipped ratio, 2.5 deg off-axis, noise 0", "[radar][monopulse][REQ-RAD-020][TST-RAD-011]") {
  const AxisPoint xp = blair_pi().axis_args(0.0, deg(15.0));
  const AxisPoint xt = blair_pi().axis_args(deg(2.5), deg(15.0));
  const PatternValue pv = blair_pi().eval(xt, xp);
  const double g = 1e4;  // strong target, noise 0
  const Cplx s{g * pv.sigma * pv.sigma, 0.0};
  const Cplx de{g * pv.sigma * pv.delta_e, 0.0};
  const Cplx db{g * pv.sigma * pv.delta_b, 0.0};
  const double r = 0.5 * norm2(s);
  const MonoMeas m = measure_dwell_signal(blair_pi(), xp, s, de, db, r, SigmaModel::BLAIR_249, MonoParams{});
  CHECK(std::fabs(m.r_b - 4.662) <= 5e-4);
  CHECK(m.warn);
  const double km = mono_slope(xp.b, kKm0PerRad);
  CHECK(m.angles.sigma_b_rad == sigma_estimate(km, r, 2.0, 1.0, SigmaModel::BLAIR_249, kRatioMax));
  CHECK(m.angles.b_rad == xp.b + (1.0 + 1.0 / (2.0 * r)) * m.r_b / km);  // unclipped eta-hat
  CHECK(m.angles.e_rad == xp.e + (1.0 + 1.0 / (2.0 * r)) * m.r_e / mono_slope(xp.e, kKm0PerRad) + deg(15.0));
  CHECK(m.angles.rho_be == 0.0);
  // At the beam centre no warning.
  const PatternValue p0 = blair_pi().eval(xp, xp);
  const Cplx s0{g * p0.sigma * p0.sigma, 0.0};
  const MonoMeas m0 = measure_dwell_signal(blair_pi(), xp, s0, Cplx{g * p0.sigma * p0.delta_e, 0.0},
                                           Cplx{g * p0.sigma * p0.delta_b, 0.0}, 0.5 * norm2(s0), SigmaModel::BLAIR_249,
                                           MonoParams{});
  CHECK_FALSE(m0.warn);
  CHECK(std::fabs(m0.angles.b_rad) <= 1e-15);
}

TEST_CASE("NCI EQ-06-059: both forms agree; k = 1 reduces to EQ-06-047/048/051", "[radar][lookcomb][REQ-RAD-022]") {
  const AxisPoint xp = blair_pi().axis_args(0.0, deg(15.0));
  std::array<NciDwell, 3> d{};
  d[0] = NciDwell{{3.1, -2.2}, {0.4, 0.1}, {-0.3, 0.6}, 0.0};
  d[1] = NciDwell{{-1.7, 4.4}, {0.2, -0.5}, {0.9, 0.2}, 0.0};
  d[2] = NciDwell{{2.6, 2.9}, {-0.1, 0.3}, {0.4, -0.7}, 0.0};
  double z = 0.0;
  double num = 0.0;
  for (NciDwell& x : d) {
    x.r = 0.5 * norm2(x.s);
    z = z + x.r;
  }
  for (const NciDwell& x : d) num = num + x.r * mono_ratio(x.s, x.db);
  CHECK(std::fabs(nci_mean_ratio_b(d) - num / z) <= 4.5e-16);
  const MonoMeas m1 = measure_nci_signal(blair_pi(), xp, std::span<const NciDwell>(d.data(), 1), d[0].r,
                                         SigmaModel::BLAIR_249, MonoParams{});
  const MonoMeas s1 = measure_dwell_signal(blair_pi(), xp, d[0].s, d[0].de, d[0].db, d[0].r, SigmaModel::BLAIR_249,
                                           MonoParams{});
  CHECK(m1.angles.b_rad == s1.angles.b_rad);
  CHECK(m1.angles.sigma_e_rad == s1.angles.sigma_e_rad);
  // k = 3: sigma-hat is varsigma(Z, r-bar; 3) of EQ-06-084 (the integrated-SNR rule of EQ-06-060).
  const MonoMeas m3 = measure_nci_signal(blair_pi(), xp, d, z, SigmaModel::BLAIR_249, MonoParams{});
  CHECK(m3.angles.sigma_b_rad ==
        sigma_estimate(mono_slope(xp.b, kKm0PerRad), z, nci_mean_ratio_b(d), 3.0, SigmaModel::BLAIR_249, kRatioMax));
  CHECK(m3.angles.sigma_e_rad ==
        sigma_estimate(mono_slope(xp.e, kKm0PerRad), z, nci_mean_ratio_e(d), 3.0, SigmaModel::BLAIR_249, kRatioMax));
}

TEST_CASE("6.8.3 UV-EXACT example: axis factors to BE and covariance", "[radar][monopulse][UV-EXACT]") {
  const AntennaPattern uvp(PatternVariant::BLAIR_PI, AngleArg::UV_EXACT, PatternNorm::PUBLISHED, geo().site);
  const AxisPoint ax = uvp.axis_args(deg(40.5), deg(35.3));
  CHECK(std::fabs(to_deg(ax.b) - 32.008088) <= 1e-6);
  CHECK(std::fabs(to_deg(ax.e) - 23.424829) <= 1e-6);
  const AngleOut a = axis_to_be(uvp, ax, 1.5e-3, 2.0e-3);
  CHECK(std::fabs(to_deg(a.b_rad) - 40.5) <= 1e-9);
  CHECK(std::fabs(to_deg(a.e_rad) - 35.3) <= 1e-9);
  CHECK(std::fabs(mrad(a.sigma_b_rad) - 2.189138) <= 1e-6);
  CHECK(std::fabs(mrad(a.sigma_e_rad) - 1.884826) <= 1e-6);
  CHECK(std::fabs(a.rho_be - 0.378870) <= 1e-6);
  CHECK_FALSE(a.shrunk);
  // 6.4.7 example: B = 60, E = 15 gives u = 0.836516, v = 0.125.
  const sim::geo::Uvw d = sim::geo::rbe_to_uvw(geo().site, deg(60.0), deg(15.0));
  CHECK(std::fabs(d.u - 0.836516) <= 1e-6);
  CHECK(std::fabs(d.v - 0.125000) <= 1e-6);
  // A measured point outside the unit disc is shrunk and flagged.
  const AngleOut s = axis_to_be(uvp, AxisPoint{deg(80.0), deg(40.0)}, 1e-3, 1e-3);
  CHECK(s.shrunk);
  CHECK(std::isfinite(s.b_rad));
  // After the shrink, J (EQ-04-035) and diag(cos theta_u, cos theta_v) are both taken at the shrunk (u, v) (6.8.3).
  const double u0 = std::sin(deg(80.0));
  const double v0 = std::sin(deg(40.0));
  const double f = std::sqrt(1.0 - 2e-12) / std::sqrt(u0 * u0 + v0 * v0);
  const double us = u0 * f;
  const double vs = v0 * f;
  const sim::Mat<2, 2> jg = sim::geo::jac_be_wrt_uv(geo().site, us, vs);
  const double var = 1e-3 * 1e-3;
  auto sigma_b = [&](double cu, double cv) {
    const double j00 = jg.m[0][0] * cu;
    const double j01 = jg.m[0][1] * cv;
    return std::sqrt(j00 * var * j00 + j01 * var * j01);
  };
  CHECK(rel(s.sigma_b_rad, sigma_b(std::cos(std::asin(us)), std::cos(std::asin(vs)))) <= 1e-12);
  CHECK(rel(s.sigma_b_rad, sigma_b(std::cos(deg(80.0)), std::cos(deg(40.0)))) > 0.1);  // not the unshrunk angles
}
