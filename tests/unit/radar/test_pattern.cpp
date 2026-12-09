// SPDX-License-Identifier: MIT
// CH06 6.4, 6.4a: TV-RAD-007 - TV-RAD-013, TV-RAD-038, REQ-RAD-008.
#include <bit>
#include <cmath>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "core/num/bw_table.hpp"
#include "radar_test_util.hpp"
#include "world/radar/link.hpp"
#include "world/radar/pattern.hpp"
#include "world/radar/scanloss.hpp"
#include "world/radar/waveform.hpp"
#include "pdcalc_oracle.hpp"

using namespace sim::world::radar;
using radartest::db;
using radartest::deg;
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

PatternValue at(const AntennaPattern& p, double bt_deg, double et_deg, double bp_deg, double ep_deg) {
  return p.eval(p.axis_args(deg(bt_deg), deg(et_deg)), p.axis_args(deg(bp_deg), deg(ep_deg)));
}

}  // namespace

TEST_CASE("TV-RAD-007 Sigma, Delta_e, Delta_b and S0 (BLAIR-PI, PUBLISHED)", "[radar][pattern][TV-RAD-007]") {
  struct Row { double bt, et, bp, ep, s, de, dbv; };
  const Row rows[4] = {
      {0.5, 14.7, 0.0, 15.0, 0.9262107540, -0.2186641587, 0.3672917410},
      {40.4, 35.2, 40.0, 35.0, 0.9484535006, 0.1418627938, 0.2338964431},
      {-60.5, 15.6, -60.0, 15.0, 0.8634057822, 0.4131222156, -0.1850457818},
      {2.5, 15.0, 0.0, 15.0, 0.0688334043, 0.0, 0.3209137361},
  };
  CHECK(rel(blair_pi().s0(), 1.0072858429) <= 1e-9);
  CHECK(rel(blair_pi().sigma0(), 1.0146247693) <= 1e-9);
  for (const Row& r : rows) {
    INFO("target (" << r.bt << ", " << r.et << ") pointing (" << r.bp << ", " << r.ep << ")");
    const PatternValue v = at(blair_pi(), r.bt, r.et, r.bp, r.ep);
    CHECK(rel(v.sigma, r.s) <= 1e-9);
    CHECK(rel(v.delta_b, r.dbv) <= 1e-9);
    if (r.de == 0.0) {
      CHECK(std::fabs(v.delta_e) <= 1e-15);
    } else {
      CHECK(rel(v.delta_e, r.de) <= 1e-9);
    }
  }
  // 6.4.3: the constant that makes Sigma_0 = 1 is 1.440419, and UNIT-BORESIGHT gives Sigma_0 = 1.
  CHECK(std::fabs(1.43 * blair_pi().s0() - 1.440419) <= 5e-7);
  const AntennaPattern unit(PatternVariant::BLAIR_PI, AngleArg::BE_SEPARABLE, PatternNorm::UNIT_BORESIGHT, geo().site);
  CHECK(unit.sigma0() == 1.0);
  CHECK(at(unit, 0.0, 15.0, 0.0, 15.0).sigma == 1.0);
  // EQ-06-022 does not change ratios, beamwidths or losses.
  const PatternValue a = at(blair_pi(), 0.5, 14.7, 0.0, 15.0);
  const PatternValue b = at(unit, 0.5, 14.7, 0.0, 15.0);
  CHECK(rel(a.delta_b / a.sigma, b.delta_b / b.sigma) <= 1e-14);
  CHECK(std::fabs(blair_pi().pointing_loss_db(a) - unit.pointing_loss_db(b)) <= 1e-12);
  CHECK(unit.two_way()[0] == blair_pi().two_way()[0]);
}

TEST_CASE("TV-RAD-008 beamwidths (BLAIR-PI)", "[radar][pattern][TV-RAD-008]") {
  const double xp[4] = {0.0, 30.0, 45.0, 60.0};
  const double ow[4] = {2.224139, 2.568310, 3.145934, 4.452748};
  const double tw[4] = {1.593696, 1.840247, 2.253855, 3.187699};
  const double kap = pattern_kappa(PatternVariant::BLAIR_PI);
  for (int q = 0; q < 4; ++q) {
    INFO("x_p = " << xp[q] << " deg");
    const BeamwidthResult b1 = beamwidth_rad(deg(xp[q]), kap, 2);
    const BeamwidthResult b2 = beamwidth_rad(deg(xp[q]), kap, 4);
    REQUIRE(b1.ok);
    REQUIRE(b2.ok);
    CHECK_FALSE(b1.numbound);
    CHECK(std::fabs(to_deg(b1.width) - ow[q]) <= 1e-5);
    CHECK(std::fabs(to_deg(b2.width) - tw[q]) <= 1e-5);
    // The table node equals the direct computation (nodes i * H; 30, 45, 60 deg are nodes 300, 450, 600).
    const std::size_t node = static_cast<std::size_t>(xp[q] * 10.0 + 0.5);
    CHECK(std::fabs(to_deg(blair_pi().one_way()[node]) - ow[q]) <= 1e-5);
    CHECK(std::fabs(to_deg(blair_pi().two_way()[node]) - tw[q]) <= 1e-5);
  }
}

TEST_CASE("TV-RAD-009 two-way pointing loss at broadside", "[radar][pattern][TV-RAD-009]") {
  const double off[5] = {0.2, 0.4, 0.8, 1.2, 1.6};
  const double lp_pi[5] = {0.1851, 0.7439, 3.0348, 7.0771, 13.3337};
  const double lp_g[5] = {0.1896, 0.7585, 3.0342, 6.8269, 12.1366};  // experimental GAUSS
  const AntennaPattern ga(PatternVariant::GAUSS, AngleArg::BE_SEPARABLE, PatternNorm::PUBLISHED, geo().site);
  for (int q = 0; q < 5; ++q) {
    INFO("bearing error " << off[q] << " deg");
    const PatternValue a = at(blair_pi(), off[q], 15.0, 0.0, 15.0);
    const PatternValue g = at(ga, off[q], 15.0, 0.0, 15.0);
    CHECK(std::fabs(blair_pi().pointing_loss_db(a) - lp_pi[q]) <= 1e-3);
    CHECK(std::fabs(ga.pointing_loss_db(g) - lp_g[q]) <= 1e-3);
    // EQ-06-087 agrees with the EQ-06-023 log form where the exponent does not underflow (6.4.6 [D]).
    CHECK(std::fabs(ga.pointing_loss_db(g) - (-40.0 * std::log10(g.sigma / g.sigma_bs))) <= 1e-9);
    // GAUSS: no difference channel; Sigma_bs is the BLAIR-PI value.
    CHECK(g.delta_e == 0.0);
    CHECK(g.delta_b == 0.0);
    CHECK(g.sigma_bs == a.sigma_bs);
  }
}

TEST_CASE("TV-RAD-010 one-way steering gain at 60 deg", "[radar][pattern][TV-RAD-010]") {
  const PatternValue a = at(blair_pi(), 60.0, 15.0, 60.0, 15.0);
  CHECK(std::fabs(0.5 * blair_pi().scan_gain_db(a) - (-0.3835)) <= 1e-4);  // one-way = G_sc / 2
  // two-way scan gain of one axis at 60 deg, -0.767 dB, both axes -1.534 dB (6.4a).
  CHECK(std::fabs(blair_pi().scan_gain_db(a) - (-0.767)) <= 1e-3);
  const PatternValue c = at(blair_pi(), 60.0, 75.0, 60.0, 75.0);
  CHECK(std::fabs(blair_pi().scan_gain_db(c) - (-1.534)) <= 1e-3);
  CHECK(blair_pi().pointing_loss_db(c) == 0.0);  // target at the beam centre
}

TEST_CASE("TV-RAD-011 monopulse slope (secant over +-theta_1w/2, origin)", "[radar][pattern][TV-RAD-011][TST-RAD-011]") {
  const double xp[4] = {0.0, 20.0, 40.0, 60.0};
  const double sec[4] = {47.9307, 45.0396, 36.7148, 23.9618};
  const double kap = pattern_kappa(PatternVariant::BLAIR_PI);
  auto eta = [&](double xt, double x) {
    const AxisSumDiff sd = axis_sum_diff(xt, x, kap);
    return sd.d / sd.s;
  };
  for (int q = 0; q < 4; ++q) {
    const double x = deg(xp[q]);
    const double bw = beamwidth_rad(x, kap, 2).width;
    const double slope = (eta(x + 0.5 * bw, x) - eta(x - 0.5 * bw, x)) / bw;
    INFO("x_p = " << xp[q] << " slope " << slope);
    CHECK(std::fabs(slope - sec[q]) <= 1e-3);
    CHECK(std::fabs(slope / (48.0 * std::cos(x)) - 1.0) <= 2e-3);  // within 0.2 % of 48 cos x_p
  }
  const double h = 1e-7;
  const double s0 = (eta(h, 0.0) - eta(-h, 0.0)) / (2.0 * h);
  CHECK(std::fabs(s0 - 44.8957) <= 1e-3);
}

TEST_CASE("TV-RAD-012 first sidelobe, sidelobe SNR and Pd", "[radar][pattern][TV-RAD-012][REQ-RAD-008]") {
  const double kap = pattern_kappa(PatternVariant::BLAIR_PI);
  // Golden-section maximisation of |S_b(d, 0)| on [2.5, 4.5] deg (as ch06_misc4.py).
  double a = deg(2.5);
  double b = deg(4.5);
  const double gr = (std::sqrt(5.0) - 1.0) / 2.0;
  for (int it = 0; it < 200; ++it) {
    const double c1 = b - gr * (b - a);
    const double c2 = a + gr * (b - a);
    if (std::fabs(axis_sum_diff(c1, 0.0, kap).s) > std::fabs(axis_sum_diff(c2, 0.0, kap).s)) b = c2; else a = c1;
  }
  const double dsl = 0.5 * (a + b);
  CHECK(std::fabs(to_deg(dsl) - 3.5105) <= 5e-5);
  const PatternValue v = blair_pi().eval(AxisPoint{dsl, 0.0}, AxisPoint{0.0, 0.0});
  CHECK(std::fabs(20.0 * std::log10(std::fabs(v.sigma) / blair_pi().sigma0()) - (-21.0716)) <= 1e-3);
  const double lp = blair_pi().pointing_loss_db(v);
  CHECK(std::fabs(lp - 42.1433) <= 1e-3);                                  // REQ-RAD-008: 42.14 dB within 0.01 dB
  CHECK(std::fabs(40.0 * std::log10(std::fabs(v.sigma)) - (-41.8911)) <= 1e-3);  // PUBLISHED Sigma^4
  const double eta = -std::log(1e-6);
  const double om = omega0(LinkVariant::PUBLISHED);
  struct Row { double rcs, snr_unit, pd_unit, snr_pub, pd_pub; };
  const Row rows[2] = {{4.0, 2.1052, 0.002156, 2.3574, 0.002641}, {40.0, 12.1052, 0.516281, 12.3574, 0.543084}};
  for (const Row& r : rows) {
    const double sbar = link_snr(om, waveform(8).tau_e_s, r.rcs, 30000.0, RadarReference{});
    const double x_unit = sbar * std::pow(10.0, -lp / 10.0);
    const double x_pub = sbar * (v.sigma * v.sigma * v.sigma * v.sigma);
    CHECK(std::fabs(db(x_unit) - r.snr_unit) <= 1e-3);
    CHECK(std::fabs(db(x_pub) - r.snr_pub) <= 1e-3);
    CHECK(std::fabs(radar_oracle::p3_sw3(x_unit, eta) - r.pd_unit) <= 1e-6);
    CHECK(std::fabs(radar_oracle::p3_sw3(x_pub, eta) - r.pd_pub) <= 1e-6);
  }
  // Mean link SNR of 4 m^2 at 30 km (6.6a): 44.25 dB.
  CHECK(std::fabs(db(link_snr(om, waveform(8).tau_e_s, 4.0, 30000.0, RadarReference{})) - 44.2485) <= 1e-3);
}

TEST_CASE("TV-RAD-013 PROJECTED scan loss cos(theta_0)", "[radar][scanloss][TV-RAD-013]") {
  const double eb = deg(15.0);
  CHECK(std::fabs(cos_off_normal(deg(60.0), deg(15.0), eb) - 0.533494) <= 1e-6);
  CHECK(std::fabs(cos_off_normal(deg(30.0), deg(45.0), eb) - 0.774519) <= 1e-6);
  CHECK(std::fabs(cos_off_normal(deg(0.0), deg(75.0), eb) - 0.500000) <= 1e-6);
  CHECK(std::fabs(cos_off_normal(deg(-60.0), deg(-45.0), eb) - 0.158494) <= 1e-6);
  CHECK(std::fabs(cos_off_normal(deg(60.0), deg(-45.0), eb) - 0.158494) <= 1e-6);
  // Minimum over the FOV grid (|b| <= 60, |e - e_b| <= 60) is at the corners (+-60, -45).
  double mn = 2.0;
  for (int ib = -60; ib <= 60; ++ib)
    for (int ie = -45; ie <= 75; ++ie) mn = std::fmin(mn, cos_off_normal(deg(ib), deg(ie), eb));
  CHECK(std::fabs(mn - 0.158494) <= 1e-6);
  // 10 log10 cos at 30, 45, 60 deg (the phased.URA oracle column is not run: MATLAB output).
  CHECK(std::fabs(db(std::cos(deg(30.0))) - (-0.6247)) <= 1e-4);
  CHECK(std::fabs(db(std::cos(deg(45.0))) - (-1.5051)) <= 1e-4);
  CHECK(std::fabs(db(std::cos(deg(60.0))) - (-3.0103)) <= 1e-4);
  CHECK(scan_factor(ScanLossVariant::BLAIR, deg(60.0), deg(15.0), eb) == 1.0);
  // EQ-06-028 equals the third component of CH04 EQ-04-015 (to rounding).
  const sim::geo::Uvw d = sim::geo::rbe_to_uvw(geo().site, deg(30.0), deg(45.0));
  CHECK(std::fabs(d.w - cos_off_normal(deg(30.0), deg(45.0), eb)) <= 1e-15);
}

TEST_CASE("TV-RAD-038 bw_table_read on the BLAIR-PI two-way table", "[radar][pattern][TV-RAD-038]") {
  const BeamwidthTable& t = blair_pi().two_way();
  const double x60 = sim::num::kBwTableX60;
  CHECK(std::bit_cast<std::uint64_t>(x60) == std::bit_cast<std::uint64_t>(sim::geo::deg_to_rad(60.0)));
  CHECK(std::fabs(to_deg(sim::num::bw_table_read(t, sim::geo::deg_to_rad(0.0))) - 1.593696) <= 1e-5);
  CHECK(std::fabs(to_deg(sim::num::bw_table_read(t, sim::geo::deg_to_rad(30.0))) - 1.840247) <= 1e-5);
  for (const double x : {x60, x60 + 1e-9, -(x60 + 1e-9), std::nextafter(x60, 0.0)}) {
    const double v = sim::num::bw_table_read(t, x);
    CHECK(std::fabs(to_deg(v) - 3.187699) <= 1e-5);
  }
  CHECK(std::bit_cast<std::uint64_t>(sim::num::bw_table_read(t, x60)) == std::bit_cast<std::uint64_t>(t[600]));
  CHECK(std::bit_cast<std::uint64_t>(sim::num::bw_table_read(t, x60 + 1e-9)) == std::bit_cast<std::uint64_t>(t[600]));
  CHECK(std::bit_cast<std::uint64_t>(sim::num::bw_table_read(t, -(x60 + 1e-9))) == std::bit_cast<std::uint64_t>(t[600]));
  // Midpoints between nodes against the direct bisection: max 1.48e-7 rad at 59.95 deg.
  const double kap = pattern_kappa(PatternVariant::BLAIR_PI);
  double mx = 0.0;
  int at_i = -1;
  for (int i = 0; i < 600; ++i) {
    const double x = (i + 0.5) * sim::num::kBwTableStep;
    const double e = std::fabs(sim::num::bw_table_read(t, x) - beamwidth_rad(x, kap, 4).width);
    if (e > mx) {
      mx = e;
      at_i = i;
    }
  }
  CHECK(mx <= 1.48e-7 + 5e-10);
  CHECK(at_i == 599);
}
