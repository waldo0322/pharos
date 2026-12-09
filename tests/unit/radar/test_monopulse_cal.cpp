// SPDX-License-Identifier: MIT
// CH06 6.8, MDL-RAD-MONOPULSE-v1:BLAIR-CAL (ADR-9029): the calibrated conversion of eta-hat_a by the inverse
// of the implemented error function eta_a(x; x_p) = D_a / S_a. Reference values of tools/python/ch06/mono_cal_ref.py
// (tv_rad_cal_data.hpp), round trips, exactness at zero offset, monotonicity and continuity across |eta-hat| = 2, the
// reported sigma (EQ-06-084 with the local slope), independence from the first iterate, the pattern derivative, the
// noise-free and noisy bias at 0.5 deg, the NCI, UV-EXACT and false-alarm paths through the sensor, the unchanged
// BLAIR-SIGNAL fields, the E-NUM path and the combination rule with the GAUSS pattern.
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/errors.hpp"
#include "radar_test_util.hpp"
#include "tv_rad_cal_data.hpp"
#include "world/radar/config_check.hpp"
#include "world/radar/look_combine.hpp"
#include "world/radar/monopulse.hpp"
#include "world/radar/pattern.hpp"
#include "world/radar/radar_sensor.hpp"

using namespace sim::world::radar;
using radartest::deg;
using radartest::Harness;
using radartest::LookSpec;
using radartest::PointTarget;
using radartest::rel;
using sim::core::Combine;
using sim::core::LookReturn;
using sim::world::TruthSidecar;
using sim::world::target::RcsFluctVariant;

namespace {

const sim::geo::GeoConfig& geo() {
  static const sim::geo::GeoConfig g = radartest::make_geo();
  return g;
}
const AntennaPattern& blair_pi() {
  static const AntennaPattern p(PatternVariant::BLAIR_PI, AngleArg::BE_SEPARABLE, PatternNorm::PUBLISHED, geo().site);
  return p;
}

// Noise-free samples of one target: s = g Sigma^2, d_a = g Sigma Delta_a (EQ-06-030, EQ-06-031 with phase 0).
struct Samples {
  Cplx s;
  Cplx de;
  Cplx db;
  double r;
};
Samples noise_free(const AntennaPattern& p, const AxisPoint& xt, const AxisPoint& xp, double g) {
  const PatternValue pv = p.eval(xt, xp);
  const Cplx s{g * pv.sigma * pv.sigma, 0.0};
  const Cplx de{g * pv.sigma * pv.delta_e, 0.0};
  const Cplx db{g * pv.sigma * pv.delta_b, 0.0};
  return Samples{s, de, db, 0.5 * norm2(s)};
}

// Symmetric difference quotient of eta_a with step h (truncation h^2 eta''' / 6, rounding about 1e-16 / h).
double slope_dq(const AntennaPattern& p, double x, double x_p, double h = 1e-6) {
  return (cal_eta(p, x + h, x_p).eta - cal_eta(p, x - h, x_p).eta) / (2.0 * h);
}

// The pointing arguments of the grid: 0, 20, 40, 60 deg, the field-of-view edge 60 deg + 1e-9 rad (CH04 EQ-04-036)
// on both sides, -40 deg and the largest UV-EXACT v argument of the field of view (tv_rad_cal_data.hpp).
std::vector<double> grid_pointings() {
  return {0.0, deg(20.0), deg(40.0), deg(60.0), deg(60.0) + 1e-9, -(deg(60.0) + 1e-9), deg(-40.0),
          tvcal::kPointings[7].xp};
}

}  // namespace

TEST_CASE("BLAIR-CAL error function, edges and conversions against the 40-digit reference", "[radar][monopulse][BLAIR-CAL][TST-RAD-011]") {
  double max_dx = 0.0;
  double max_rel_k = 0.0;
  for (const tvcal::Pointing& p : tvcal::kPointings) {
    INFO("x_p = " << p.xp);
    const CalSlope c0 = cal_eta_slope(blair_pi(), p.xp, p.xp);
    CHECK(std::fabs(c0.eta - p.eta0) <= 1e-14);
    CHECK(rel(c0.slope, p.slope0) <= 1e-10);
    CHECK(cal_eta(blair_pi(), p.xp, p.xp).eta == c0.eta);
    const CalPoint lo = cal_axis(blair_pi(), p.xp, -2.0);
    const CalPoint hi = cal_axis(blair_pi(), p.xp, 2.0);
    REQUIRE(lo.ok);
    REQUIRE(hi.ok);
    CHECK(std::fabs(lo.x - p.x_lo) <= 1e-12);
    CHECK(std::fabs(hi.x - p.x_hi) <= 1e-12);
    CHECK(rel(lo.slope, p.slope_lo) <= 1e-10);
    CHECK(rel(hi.slope, p.slope_hi) <= 1e-10);
  }
  for (const tvcal::Conversion& c : tvcal::kConversions) {
    INFO("x_p = " << c.xp << ", eta_hat = " << c.eta_hat);
    const CalPoint r = cal_axis(blair_pi(), c.xp, c.eta_hat);
    REQUIRE(r.ok);
    CHECK(std::fabs(r.x - c.xm) <= 1e-12);
    CHECK(rel(r.slope, c.kappa) <= 1e-10);
    max_dx = std::fmax(max_dx, std::fabs(r.x - c.xm));
    max_rel_k = std::fmax(max_rel_k, rel(r.slope, c.kappa));
  }
  UNSCOPED_INFO("largest |x_m - reference| " << max_dx << " rad, largest relative slope difference " << max_rel_k);
  CHECK(max_dx <= 1e-12);
}

TEST_CASE("BLAIR-CAL round trip x -> eta_a(x; x_p) -> x_m over the calibrated interval", "[radar][monopulse][BLAIR-CAL][TST-RAD-011]") {
  double worst = 0.0;
  for (const double xp : grid_pointings()) {
    const CalPoint lo = cal_axis(blair_pi(), xp, -2.0);
    const CalPoint hi = cal_axis(blair_pi(), xp, 2.0);
    REQUIRE(lo.ok);
    REQUIRE(hi.ok);
    REQUIRE(lo.x < xp);
    REQUIRE(hi.x > xp);
    for (int q = 0; q <= 200; ++q) {
      const double x = lo.x + (hi.x - lo.x) * (static_cast<double>(q) / 200.0);
      const double eta = cal_eta(blair_pi(), x, xp).eta;
      INFO("x_p = " << xp << ", x - x_p = " << x - xp << ", eta = " << eta);
      if (q > 0 && q < 200) CHECK(std::fabs(eta) < 2.0);
      const CalPoint back = cal_axis(blair_pi(), xp, eta);
      REQUIRE(back.ok);
      CHECK(std::fabs(back.x - x) <= 1e-10);
      CHECK(rel(back.slope, cal_eta_slope(blair_pi(), x, xp).slope) <= 1e-9);
      worst = std::fmax(worst, std::fabs(back.x - x));
    }
    // Just inside the edges.
    for (const double x : {lo.x + 1e-9 * (hi.x - lo.x), hi.x - 1e-9 * (hi.x - lo.x)}) {
      const CalPoint back = cal_axis(blair_pi(), xp, cal_eta(blair_pi(), x, xp).eta);
      REQUIRE(back.ok);
      CHECK(std::fabs(back.x - x) <= 1e-10);
    }
  }
  UNSCOPED_INFO("largest round-trip error " << worst << " rad");
  CHECK(worst <= 1e-12);
}

TEST_CASE("BLAIR-CAL is exact at zero offset off broadside; BLAIR-SIGNAL is not", "[radar][monopulse][BLAIR-CAL][TST-RAD-011]") {
  for (const double xp_deg : {20.0, 40.0, 60.0}) {
    const double xp = deg(xp_deg);
    INFO("x_p = " << xp_deg << " deg");
    const double e0 = cal_eta(blair_pi(), xp, xp).eta;  // the noise-free ratio of a target at x_p
    REQUIRE(e0 > 1e-3);
    const CalPoint r = cal_axis(blair_pi(), xp, e0);
    REQUIRE(r.ok);
    CHECK(r.x == xp);
    CHECK(std::fabs(e0 / mono_slope(xp, kKm0PerRad)) > 4e-5);  // the EQ-06-049 offset of the same ratio
  }
  // Through the samples: pointing (40 deg, 45 deg), axis arguments (40 deg, 30 deg), target on the beam axis.
  const AxisPoint xp = blair_pi().axis_args(deg(40.0), deg(45.0));
  const Samples sm = noise_free(blair_pi(), xp, xp, 1e6);
  const MonoMeas c = measure_dwell_cal(blair_pi(), xp, sm.s, sm.de, sm.db, sm.r, SigmaModel::BLAIR_249, MonoParams{});
  const MonoMeas s = measure_dwell_signal(blair_pi(), xp, sm.s, sm.de, sm.db, sm.r, SigmaModel::BLAIR_249, MonoParams{});
  REQUIRE(c.cal_ok);
  CHECK(std::fabs(c.angles.b_rad - deg(40.0)) <= 1e-12);
  CHECK(std::fabs(c.angles.e_rad - deg(45.0)) <= 1e-12);
  CHECK(std::fabs(s.angles.b_rad - deg(40.0)) > 1e-4);
  CHECK(std::fabs(s.angles.e_rad - deg(45.0)) > 5e-5);
  // The ratio fields and the W-MONODOMAIN test are those of BLAIR-SIGNAL (EQ-06-047, EQ-06-048, EQ-06-052).
  CHECK(c.r_b == s.r_b);
  CHECK(c.r_e == s.r_e);
  CHECK(c.eta_b == s.eta_b);
  CHECK(c.eta_e == s.eta_e);
  CHECK(c.warn == s.warn);
}

TEST_CASE("BLAIR-CAL conversion is strictly increasing and continuous across |eta_hat| = 2", "[radar][monopulse][BLAIR-CAL]") {
  const double d = 1e-9;
  const std::array<double, 13> etas = {1.0, 1.5, 1.9, 1.99, 1.999, 2.0 - 1e-6, 2.0 - d, 2.0, 2.0 + d, 2.0 + 1e-6,
                                       2.001, 2.5, 10.0};
  for (const double xp : grid_pointings()) {
    for (const double sg : {1.0, -1.0}) {
      INFO("x_p = " << xp << ", side " << sg);
      double prev = sg > 0.0 ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
      for (const double e : etas) {
        const CalPoint r = cal_axis(blair_pi(), xp, sg * e);
        REQUIRE(r.ok);
        CHECK(sg * r.x > sg * prev);
        prev = r.x;
      }
      const CalPoint below = cal_axis(blair_pi(), xp, sg * (2.0 - d));
      const CalPoint at = cal_axis(blair_pi(), xp, sg * 2.0);
      const CalPoint above = cal_axis(blair_pi(), xp, sg * (2.0 + d));
      // x_m(2 + d) = x_edge + d / kappa_edge; x_m(2 - d) is the root, d / kappa below the edge to first order.
      CHECK(std::fabs((above.x - at.x) - sg * d / at.slope) <= 1e-15);
      CHECK(std::fabs((at.x - below.x) - sg * d / at.slope) <= 1e-13);
      CHECK(above.slope == at.slope);   // the edge slope outside the interval
      CHECK(rel(below.slope, at.slope) <= 1e-6);
      // Far outside: the straight continuation of the edge.
      const CalPoint far = cal_axis(blair_pi(), xp, sg * 10.0);
      CHECK(rel(far.x - at.x, sg * 8.0 / at.slope) <= 1e-12);
    }
  }
}

TEST_CASE("BLAIR-CAL reported sigma: EQ-06-084 with the local slope at x_m (edge slope outside)", "[radar][monopulse][BLAIR-CAL]") {
  const AxisPoint xp = blair_pi().axis_args(deg(20.0), deg(30.0));  // axis arguments (20 deg, 15 deg)
  struct Case { double bt_deg, et_deg; };
  const Case cases[] = {{20.3, 30.2}, {21.0, 29.4}, {19.2, 31.0}, {22.6, 30.0}};  // the last: |eta_b| > 2
  for (const SigmaModel model : {SigmaModel::BLAIR_249, SigmaModel::OFFAXIS}) {
    for (const Case& k : cases) {
      INFO("target (" << k.bt_deg << ", " << k.et_deg << ") model " << static_cast<int>(model));
      const AxisPoint xt = blair_pi().axis_args(deg(k.bt_deg), deg(k.et_deg));
      Samples sm = noise_free(blair_pi(), xt, xp, 300.0);
      sm.s = sm.s + Cplx{0.7, -0.4};  // some noise, so that the ratio is not the noise-free one
      sm.db = sm.db + Cplx{-0.3, 0.9};
      sm.de = sm.de + Cplx{0.5, 0.2};
      sm.r = 0.5 * norm2(sm.s);
      const MonoMeas m = measure_dwell_cal(blair_pi(), xp, sm.s, sm.de, sm.db, sm.r, model, MonoParams{});
      REQUIRE(m.cal_ok);
      const bool out_b = !(std::fabs(m.eta_b) < 2.0);
      CHECK(out_b == (k.bt_deg == 22.6));
      // The slope from an independent difference quotient: at x_m inside the interval, at the edge outside.
      const double xb = out_b ? cal_axis(blair_pi(), xp.b, std::copysign(2.0, m.eta_b)).x : m.angles.b_rad;
      const double xe = m.angles.e_rad - blair_pi().tilt_rad();
      const double kb = slope_dq(blair_pi(), xb, xp.b);
      const double ke = slope_dq(blair_pi(), xe, xp.e);
      CHECK(rel(m.angles.sigma_b_rad, sigma_estimate(kb, sm.r, m.r_b, 1.0, model, kRatioMax)) <= 1e-7);
      CHECK(rel(m.angles.sigma_e_rad, sigma_estimate(ke, sm.r, m.r_e, 1.0, model, kRatioMax)) <= 1e-7);
      CHECK(m.warn == out_b);
    }
  }
}

TEST_CASE("BLAIR-CAL result does not depend on the first iterate", "[radar][monopulse][BLAIR-CAL]") {
  for (const double xp : {deg(20.0), deg(-60.0), tvcal::kPointings[7].xp}) {
    const CalPoint lo = cal_axis(blair_pi(), xp, -2.0);
    const CalPoint hi = cal_axis(blair_pi(), xp, 2.0);
    for (const double t : {-1.7, -0.3, 0.0, 0.7, 1.95}) {
      INFO("x_p = " << xp << ", t = " << t);
      const CalPoint ref = cal_axis(blair_pi(), xp, t);
      REQUIRE(ref.ok);
      const double guesses[] = {lo.x, hi.x, xp, lo.x + 1e-12, hi.x - 1e-12, xp + t / mono_slope(xp, kKm0PerRad),
                                0.5 * (lo.x + hi.x), 10.0, -10.0, std::numeric_limits<double>::quiet_NaN()};
      for (const double g : guesses) {
        const CalPoint r = cal_solve(blair_pi(), xp, t, lo.x, hi.x, g);
        INFO("first iterate " << g);
        REQUIRE(r.ok);
        CHECK(std::fabs(r.x - ref.x) <= 1e-12);
        CHECK(std::fabs(cal_eta(blair_pi(), r.x, xp).eta - t) <= 1e-12);
      }
    }
  }
}

TEST_CASE("pattern derivative dV/dx_t against a difference quotient, series and closed form of the array factor",
          "[radar][pattern][BLAIR-CAL]") {
  const double kappa = pattern_kappa(PatternVariant::BLAIR_PI);
  const PatternParams pp{};
  const double xs = 0.3;  // a squinted pointing argument
  const double h = 1e-6;
  // psi_2 = (pi/2)(sin x_t - sin x_s): x_t at psi_2 = 0, inside the |psi_2| < 1e-9 branch, around the series limit
  // 1e-4 and well outside it.
  for (const double psi : {0.0, 3e-6, 9.9e-5, 1.01e-4, 1e-3, 0.05, -0.05, 0.4}) {
    const double xt = std::asin(std::sin(xs) + psi / (0.5 * sim::constants::PI));
    const double a = axis_voltage_dxt(xt, xs, kappa, pp);
    const double dq = (axis_voltage(xt + h, xs, kappa, pp) - axis_voltage(xt - h, xs, kappa, pp)) / (2.0 * h);
    INFO("psi_2 = " << psi << " analytic " << a << " quotient " << dq);
    CHECK(std::fabs(a - dq) <= 1e-8 * (1.0 + std::fabs(a)));
  }
  // At x_t = 0 the element factor is even, so its derivative is zero. Inside the
  // constant array-factor branch both terms in the analytic voltage derivative vanish.
  for (const double psi : {-5e-10, 5e-10}) {
    const double squinted = std::asin(-psi / (0.5 * sim::constants::PI));
    CHECK(axis_voltage_dxt(0.0, squinted, kappa, pp) == 0.0);
  }
  // Off broadside the element factor still varies inside the same constant branch.
  // With a = pi/2 its two sinc terms sum to 2 a cos(y) / (a^2 - y^2).
  const double a = 0.5 * sim::constants::PI;
  const double xt = std::asin(std::sin(xs) + 5e-10 / a);
  const double y = kappa * std::sin(xt);
  const double den = a * a - y * y;
  const double dbr = 2.0 * a * (2.0 * y * std::cos(y) - den * std::sin(y)) / (den * den);
  const double expected = sim::constants::PI / (4.0 * pp.norm_const_lin) * kappa * std::cos(xt) * dbr;
  CHECK(std::fabs(axis_voltage_dxt(xt, xs, kappa, pp) - expected) <= 1e-13);
  // The series and the closed form meet at |psi| = 1e-4 (array factor derivative continuous to ~1e-11).
  const double below = std::asin(std::sin(xs) + (1e-4 * (1.0 - 1e-12)) / (0.5 * sim::constants::PI));
  const double above = std::asin(std::sin(xs) + (1e-4 * (1.0 + 1e-12)) / (0.5 * sim::constants::PI));
  CHECK(std::fabs(axis_voltage_dxt(below, xs, kappa, pp) - axis_voltage_dxt(above, xs, kappa, pp)) <= 1e-10);
  // The sum/difference derivative is the derivative of axis_sum_diff.
  const double x = 0.31;
  const AxisSumDiff d = axis_sum_diff_dxt(x, xs, kappa, pp);
  const AxisSumDiff p1 = axis_sum_diff(x + h, xs, kappa, pp);
  const AxisSumDiff m1 = axis_sum_diff(x - h, xs, kappa, pp);
  CHECK(std::fabs(d.s - (p1.s - m1.s) / (2.0 * h)) <= 1e-8 * (1.0 + std::fabs(d.s)));
  CHECK(std::fabs(d.d - (p1.d - m1.d) / (2.0 * h)) <= 1e-8 * (1.0 + std::fabs(d.d)));
  // eta slope against the quotient over the calibrated interval at 0 and 60 deg.
  for (const double xp : {0.0, deg(60.0)}) {
    const CalPoint lo = cal_axis(blair_pi(), xp, -2.0);
    const CalPoint hi = cal_axis(blair_pi(), xp, 2.0);
    for (int q = 0; q <= 40; ++q) {
      const double xq = lo.x + (hi.x - lo.x) * (static_cast<double>(q) / 40.0);
      CHECK(rel(cal_eta_slope(blair_pi(), xq, xp).slope, slope_dq(blair_pi(), xq, xp)) <= 1e-7);
    }
  }
}

TEST_CASE("BLAIR-CAL strictly increasing error function over the field of view (C++ evaluation)", "[radar][monopulse][BLAIR-CAL]") {
  // Both edges at every 0.01 deg scan pointing; allow a full extra probe on each side.
  double smallest = std::numeric_limits<double>::infinity();
  double min_xp = 0.0;
  double min_x = 0.0;
  for (int i = -6420; i <= 6420; ++i) {
    const double xp = deg(i / 100.0);
    CAPTURE(i);
    const CalPoint lo = cal_axis(blair_pi(), xp, -2.0);
    const CalPoint hi = cal_axis(blair_pi(), xp, 2.0);
    REQUIRE(lo.ok);
    REQUIRE(hi.ok);
    const double st = kCalStepOfSquint * deg(kSquint0Deg) / std::cos(xp);
    CHECK(xp - lo.x + st < kCalMaxProbe * st);
    CHECK(hi.x - xp + st < kCalMaxProbe * st);
    CHECK(cal_eta(blair_pi(), lo.x - st, xp).eta < -2.0);
    CHECK(cal_eta(blair_pi(), hi.x + st, xp).eta > 2.0);
    double prev = -std::numeric_limits<double>::infinity();
    bool increasing = true;
    for (int q = 0; q <= 400; ++q) {
      const double x = (lo.x - st) + ((hi.x + st) - (lo.x - st)) * (static_cast<double>(q) / 400.0);
      const CalValue v = cal_eta(blair_pi(), x, xp);
      const CalSlope k = cal_eta_slope(blair_pi(), x, xp);
      increasing = increasing && v.s > 0.0 && v.eta > prev && k.slope > 0.0 && std::isfinite(k.slope);
      prev = v.eta;
      if (x >= lo.x && x <= hi.x && k.slope < smallest) {
        smallest = k.slope;
        min_xp = xp;
        min_x = x;
      }
    }
    REQUIRE(increasing);
  }
  UNSCOPED_INFO("smallest slope " << smallest);
  CHECK(smallest > 19.0);
  CHECK(smallest < 19.5);  // 19.35 rad^-1 near |x_p| = 64.2 deg (mono_cal_ref.py --scan)
  const double t = cal_eta(blair_pi(), min_x, min_xp).eta;
  const double lo = cal_axis(blair_pi(), min_xp, -2.0).x;
  const double hi = cal_axis(blair_pi(), min_xp, 2.0).x;
  const CalPoint left = cal_solve(blair_pi(), min_xp, t, lo, hi, std::nextafter(lo, hi));
  const CalPoint right = cal_solve(blair_pi(), min_xp, t, lo, hi, std::nextafter(hi, lo));
  REQUIRE(left.ok);
  REQUIRE(right.ok);
  CHECK(std::fabs(left.x - right.x) <= 1e-12);
  CHECK(std::fabs(left.x - min_x) <= 1e-12);
}

TEST_CASE("BLAIR-CAL removes the noise-free bias at 0.5 deg that BLAIR-SIGNAL keeps (6.8.1)", "[radar][monopulse][BLAIR-CAL]") {
  const AxisPoint xp = blair_pi().axis_args(0.0, deg(15.0));
  const AxisPoint xt = blair_pi().axis_args(deg(0.5), deg(15.0));
  // Noise-free, R about 5e17: BLAIR-SIGNAL -0.465 mrad at broadside, 0.5 deg (6.8.1); BLAIR-CAL none.
  const Samples sm = noise_free(blair_pi(), xt, xp, 1e9);
  const MonoMeas s = measure_dwell_signal(blair_pi(), xp, sm.s, sm.de, sm.db, sm.r, SigmaModel::BLAIR_249, MonoParams{});
  const MonoMeas c = measure_dwell_cal(blair_pi(), xp, sm.s, sm.de, sm.db, sm.r, SigmaModel::BLAIR_249, MonoParams{});
  REQUIRE(c.cal_ok);
  CHECK(std::fabs((s.angles.b_rad - deg(0.5)) * 1e3 - (-0.465)) <= 5e-4);
  CHECK(std::fabs(c.angles.b_rad - deg(0.5)) <= 1e-13);
  // With noise, instantaneous SNR 40 dB in the target direction, 20000 bins of RX-NOISE normals: BLAIR-SIGNAL's mean
  // error stays at the noise-free bias (3.2 reported sigmas), BLAIR-CAL's mean error is near 0 and its normalised
  // error has a standard deviation near sqrt(1 + eta^2) = 1.07 (BLAIR-249, 6.8.2).
  const PatternValue pv = blair_pi().eval(xt, xp);
  const double alpha = std::sqrt(2.0 * 1e4) / (pv.sigma * pv.sigma);
  radartest::Moments es, ec, zs, zc;
  for (std::int64_t q = 0; q < 20000; ++q) {
    const BinNoise nz = draw_bin_noise(77, 1, q, 0, 0, false, nullptr);
    const Cplx s0{alpha * pv.sigma * pv.sigma, 0.0};
    const Cplx s1 = s0 + nz.ws;
    const Cplx de = Cplx{alpha * pv.sigma * pv.delta_e, 0.0} + nz.we;
    const Cplx db = Cplx{alpha * pv.sigma * pv.delta_b, 0.0} + nz.wb;
    const double r = 0.5 * norm2(s1);
    const MonoMeas a = measure_dwell_signal(blair_pi(), xp, s1, de, db, r, SigmaModel::BLAIR_249, MonoParams{});
    const MonoMeas b = measure_dwell_cal(blair_pi(), xp, s1, de, db, r, SigmaModel::BLAIR_249, MonoParams{});
    REQUIRE(b.cal_ok);
    es.add(a.angles.b_rad - deg(0.5));
    ec.add(b.angles.b_rad - deg(0.5));
    zs.add((a.angles.b_rad - deg(0.5)) / a.angles.sigma_b_rad);
    zc.add((b.angles.b_rad - deg(0.5)) / b.angles.sigma_b_rad);
  }
  INFO("mean error SIGNAL " << es.mean() << " CAL " << ec.mean() << "; normalised mean SIGNAL " << zs.mean()
                            << " CAL " << zc.mean() << ", sd CAL " << zc.sd());
  CHECK(std::fabs(es.mean() - (-0.465e-3)) <= 0.02e-3);
  CHECK(zs.mean() < -2.5);
  CHECK(std::fabs(ec.mean()) <= 0.01e-3);
  CHECK(std::fabs(zc.mean()) <= 0.05);
  CHECK(zc.sd() > 1.0);
  CHECK(zc.sd() < 1.15);
}

TEST_CASE("BLAIR-CAL NCI combined measurement (EQ-06-059, EQ-06-060) and k = 1", "[radar][lookcomb][BLAIR-CAL]") {
  const AxisPoint xp = blair_pi().axis_args(deg(10.0), deg(25.0));
  std::array<NciDwell, 3> d{};
  d[0] = NciDwell{{31.0, -22.0}, {4.0, 1.0}, {-3.0, 6.0}, 0.0};
  d[1] = NciDwell{{-17.0, 44.0}, {2.0, -5.0}, {9.0, 2.0}, 0.0};
  d[2] = NciDwell{{26.0, 29.0}, {-1.0, 3.0}, {4.0, -7.0}, 0.0};
  double z = 0.0;
  for (NciDwell& x : d) {
    x.r = 0.5 * norm2(x.s);
    z = z + x.r;
  }
  for (const SigmaModel model : {SigmaModel::BLAIR_249, SigmaModel::OFFAXIS}) {
    const MonoMeas m = measure_nci_cal(blair_pi(), xp, d, z, model, MonoParams{});
    REQUIRE(m.cal_ok);
    CHECK(m.r_b == nci_mean_ratio_b(d));
    CHECK(m.r_e == nci_mean_ratio_e(d));
    const double f = 1.0 + 3.0 / (2.0 * z);
    CHECK(m.eta_b == f * m.r_b);
    const CalPoint cb = cal_axis(blair_pi(), xp.b, f * m.r_b);
    const CalPoint ce = cal_axis(blair_pi(), xp.e, f * m.r_e);
    CHECK(m.angles.b_rad == cb.x);
    CHECK(m.angles.e_rad == ce.x + blair_pi().tilt_rad());
    CHECK(m.angles.sigma_b_rad == sigma_estimate(cb.slope, z, m.r_b, 3.0, model, kRatioMax));
    CHECK(m.angles.sigma_e_rad == sigma_estimate(ce.slope, z, m.r_e, 3.0, model, kRatioMax));
    // The same ratios through BLAIR-SIGNAL: identical ratio fields, other angles.
    const MonoMeas s = measure_nci_signal(blair_pi(), xp, d, z, model, MonoParams{});
    CHECK(s.r_b == m.r_b);
    CHECK(s.eta_e == m.eta_e);
    CHECK(s.warn == m.warn);
    CHECK(s.angles.b_rad != m.angles.b_rad);
  }
  // k = 1 is the single-dwell conversion.
  const MonoMeas m1 = measure_nci_cal(blair_pi(), xp, std::span<const NciDwell>(d.data(), 1), d[0].r,
                                      SigmaModel::BLAIR_249, MonoParams{});
  const MonoMeas s1 = measure_dwell_cal(blair_pi(), xp, d[0].s, d[0].de, d[0].db, d[0].r, SigmaModel::BLAIR_249,
                                        MonoParams{});
  CHECK(m1.angles.b_rad == s1.angles.b_rad);
  CHECK(m1.angles.e_rad == s1.angles.e_rad);
  CHECK(m1.angles.sigma_b_rad == s1.angles.sigma_b_rad);
}

TEST_CASE("BLAIR-CAL through the sensor: NCI look, noise 0", "[radar][sensor][BLAIR-CAL]") {
  PointTarget t{};
  t.id = 4;
  t.range_m = 50000.0;
  t.b_rad = deg(0.5);
  t.e_rad = deg(15.3);
  t.rcs_mean_m2 = 50.0;
  RadarConfig cs{};
  cs.monopulse = MonopulseVariant::BLAIR_SIGNAL;
  RadarConfig cc{};
  cc.monopulse = MonopulseVariant::BLAIR_CAL;
  Harness hs(cs, {t}, 5, 9, RcsFluctVariant::SW0, nullptr, true);
  Harness hc(cc, {t}, 5, 9, RcsFluctVariant::SW0, nullptr, true);
  LookSpec l{};
  l.k = 3;
  l.r_hat = 50000.0;
  l.threshold = threshold_nci(3, 1e-6).eta;
  LookReturn rs, rc;
  TruthSidecar ss, sc;
  radartest::run_look(*hs.sensor, l, rs, ss);
  radartest::run_look(*hc.sensor, l, rc, sc);
  REQUIRE(rs.look_det.size() == 1);
  REQUIRE(rc.look_det.size() == 1);
  const sim::core::Detection& ds = rs.look_det[0];
  const sim::core::Detection& dc = rc.look_det[0];
  // Every field but the angles and their sigmas is the same as BLAIR-SIGNAL's.
  CHECK(dc.snr_lin == ds.snr_lin);
  CHECK(dc.r_b_lin == ds.r_b_lin);
  CHECK(dc.r_e_lin == ds.r_e_lin);
  CHECK(dc.range_m == ds.range_m);
  CHECK(dc.bin == ds.bin);
  CHECK(dc.k_int == 3);
  CHECK(dc.t_meas_us == ds.t_meas_us);
  CHECK(dc.domain_warn == ds.domain_warn);
  // The conversion of eta-hat = (1 + k / (2 Z)) r-bar (EQ-06-060) and sigma varsigma_a(Z, r-bar; k) with kappa_a.
  const AntennaPattern& p = hc.sensor->pattern();
  const AxisPoint xp = p.axis_args(l.b_hat, l.e_hat);
  const double f = 1.0 + 3.0 / (2.0 * dc.snr_lin);
  const CalPoint cb = cal_axis(p, xp.b, f * dc.r_b_lin);
  const CalPoint ce = cal_axis(p, xp.e, f * dc.r_e_lin);
  CHECK(dc.b_rad == cb.x);
  CHECK(dc.e_rad == ce.x + p.tilt_rad());
  CHECK(dc.sigma_b_rad == sigma_estimate(cb.slope, dc.snr_lin, dc.r_b_lin, 3.0, SigmaModel::BLAIR_249, kRatioMax));
  CHECK(dc.sigma_e_rad == sigma_estimate(ce.slope, dc.snr_lin, dc.r_e_lin, 3.0, SigmaModel::BLAIR_249, kRatioMax));
  // Noise 0: the calibrated angles are the truth up to the 1 + k/(2Z) factor; BLAIR-SIGNAL keeps its linear bias.
  INFO("errors CAL " << dc.b_rad - t.b_rad << ", " << dc.e_rad - t.e_rad << "; SIGNAL " << ds.b_rad - t.b_rad << ", "
                     << ds.e_rad - t.e_rad);
  CHECK(std::fabs(dc.b_rad - t.b_rad) <= 1e-6);
  CHECK(std::fabs(dc.e_rad - t.e_rad) <= 1e-6);
  CHECK(std::fabs(ds.b_rad - t.b_rad) > 1e-4);
}

TEST_CASE("BLAIR-CAL through the sensor: UV-EXACT (EQ-06-053 unchanged), noise 0", "[radar][sensor][BLAIR-CAL]") {
  PointTarget t{};
  t.id = 2;
  t.range_m = 50000.0;
  t.b_rad = deg(30.4);
  t.e_rad = deg(40.3);
  t.rcs_mean_m2 = 50.0;
  RadarConfig cc{};
  cc.combine = Combine::BLAIR_OR;
  cc.angle_arg = AngleArg::UV_EXACT;
  cc.monopulse = MonopulseVariant::BLAIR_CAL;
  RadarConfig cs = cc;
  cs.monopulse = MonopulseVariant::BLAIR_SIGNAL;
  Harness hc(cc, {t}, 6, 2, RcsFluctVariant::SW0, nullptr, true);
  Harness hs(cs, {t}, 6, 2, RcsFluctVariant::SW0, nullptr, true);
  LookSpec l{};
  l.b_hat = deg(30.0);
  l.e_hat = deg(40.0);
  l.r_hat = 50000.0;
  LookReturn rc, rs;
  TruthSidecar sc, ss;
  radartest::run_look(*hc.sensor, l, rc, sc);
  radartest::run_look(*hs.sensor, l, rs, ss);
  REQUIRE(rc.dwells[0].det.size() == 1);
  REQUIRE(rs.dwells[0].det.size() == 1);
  const sim::core::Detection& d = rc.dwells[0].det[0];
  const AntennaPattern& p = hc.sensor->pattern();
  REQUIRE(p.angle_arg() == AngleArg::UV_EXACT);
  const AxisPoint xp = p.axis_args(l.b_hat, l.e_hat);
  const double f = 1.0 + 1.0 / (2.0 * d.snr_lin);
  const CalPoint cb = cal_axis(p, xp.b, f * d.r_b_lin);
  const CalPoint ce = cal_axis(p, xp.e, f * d.r_e_lin);
  const double sb = sigma_estimate(cb.slope, d.snr_lin, d.r_b_lin, 1.0, SigmaModel::BLAIR_249, kRatioMax);
  const double se = sigma_estimate(ce.slope, d.snr_lin, d.r_e_lin, 1.0, SigmaModel::BLAIR_249, kRatioMax);
  const AngleOut want = axis_to_be(p, AxisPoint{cb.x, ce.x}, sb, se);
  CHECK(d.b_rad == want.b_rad);
  CHECK(d.e_rad == want.e_rad);
  CHECK(d.sigma_b_rad == want.sigma_b_rad);
  CHECK(d.sigma_e_rad == want.sigma_e_rad);
  CHECK(d.rho_be == want.rho_be);
  CHECK(d.rho_be != 0.0);
  const sim::core::Detection& ds = rs.dwells[0].det[0];
  INFO("errors CAL " << d.b_rad - t.b_rad << ", " << d.e_rad - t.e_rad << "; SIGNAL " << ds.b_rad - t.b_rad << ", "
                     << ds.e_rad - t.e_rad);
  CHECK(std::fabs(d.b_rad - t.b_rad) <= 1e-6);
  CHECK(std::fabs(d.e_rad - t.e_rad) <= 1e-6);
  CHECK(std::fmax(std::fabs(ds.b_rad - t.b_rad), std::fabs(ds.e_rad - t.e_rad)) > 1e-5);
}

TEST_CASE("BLAIR-CAL false alarms use the calibrated conversion (BLAIR-OR, NCI; FA ON)", "[radar][sensor][fa][BLAIR-CAL]") {
  PointTarget t{};
  t.id = 1;
  t.range_m = 100000.0;
  t.e_rad = deg(15.0);
  for (const Combine comb : {Combine::BLAIR_OR, Combine::NCI}) {
    RadarConfig c{};
    c.combine = comb;
    c.false_alarm = FalseAlarmVariant::ON;
    c.monopulse = MonopulseVariant::BLAIR_CAL;
    Harness h(c, {t}, 9, 9);
    const AntennaPattern& p = h.sensor->pattern();
    int fa = 0;
    for (int m = 0; m < 100; ++m) {
      LookSpec l{};
      l.t_s = 5000000 + 100000 * m;
      l.k = 3;
      l.threshold = comb == Combine::NCI ? threshold_nci(3, 1e-2).eta : 3.0;
      LookReturn r;
      TruthSidecar s;
      radartest::run_look(*h.sensor, l, r, s);
      const AxisPoint xp = p.axis_args(l.b_hat, l.e_hat);
      std::size_t q = 0;
      auto check_list = [&](const std::vector<sim::core::Detection>& a) {
        for (const sim::core::Detection& d : a) {
          const sim::world::TruthDet& td = s.det[q++];
          if (!td.false_alarm) continue;
          ++fa;
          const double k = static_cast<double>(d.k_int);
          const double f = 1.0 + k / (2.0 * d.snr_lin);
          const CalPoint cb = cal_axis(p, xp.b, f * d.r_b_lin);
          const CalPoint ce = cal_axis(p, xp.e, f * d.r_e_lin);
          REQUIRE(cb.ok);
          REQUIRE(ce.ok);
          CHECK(d.b_rad == cb.x);
          CHECK(d.e_rad == ce.x + p.tilt_rad());
          CHECK(d.sigma_b_rad == sigma_estimate(cb.slope, d.snr_lin, d.r_b_lin, k, SigmaModel::BLAIR_249, kRatioMax));
          CHECK(d.domain_warn == (std::fabs(f * d.r_b_lin) >= 2.0 || std::fabs(f * d.r_e_lin) >= 2.0));
        }
      };
      if (comb == Combine::NCI) {
        check_list(r.look_det);
      } else {
        for (int i = 0; i < 3; ++i) check_list(r.dwells[static_cast<std::size_t>(i)].det);
      }
    }
    INFO("false alarms " << fa);
    CHECK(fa > 10);
  }
}

TEST_CASE("BLAIR-CAL configuration requires the reference array shape", "[radar][config][BLAIR-CAL]") {
  RadarConfig c{};
  c.monopulse = MonopulseVariant::BLAIR_CAL;
  REQUIRE(check_radar_config(c).empty());
  std::string key;
  SECTION("element count") { c.ref.n_elem = 100; key = "radar.n_elem"; }
  SECTION("squint") { c.ref.pattern_squint0_deg = 1.2; key = "radar.pattern.squint0_deg"; }
  SECTION("pattern") {
    c.pattern = PatternVariant::GAUSS;
    key = "MDL-RAD-PATTERN-v1:GAUSS + MDL-RAD-MONOPULSE-v1:BLAIR-CAL";
  }
  const auto findings = check_radar_config(c);
  REQUIRE(findings.size() == 1);
  CHECK(std::string_view(findings[0].rule) == "CFG_COMBINATION");
  CHECK(findings[0].key == key);
  const char* alternative = c.pattern == PatternVariant::GAUSS ? "GAUSS-249" : "BLAIR-SIGNAL";
  CHECK(std::string_view(findings[0].hint).find(alternative) != std::string_view::npos);
}

TEST_CASE("BLAIR-CAL conversion stops at a falling probe or a missing edge", "[radar][monopulse][BLAIR-CAL]") {
  PatternParams pp{};
  SECTION("falling probe") { pp.n_elem = 100; }
  SECTION("edge beyond the probe limit") { pp.squint0_deg = 0.05; }
  const AntennaPattern p(PatternVariant::BLAIR_PI, AngleArg::BE_SEPARABLE, PatternNorm::PUBLISHED, geo().site, 0, pp);
  CHECK_FALSE(cal_axis(p, 0.0, 2.0).ok);
  CHECK_FALSE(cal_axis(p, 0.0, -2.0).ok);
}

TEST_CASE("BLAIR-CAL requires a positive slope even at an exact root", "[radar][monopulse][BLAIR-CAL]") {
  PatternParams pp{};
  pp.squint0_deg = 0.0;
  const AntennaPattern p(PatternVariant::BLAIR_PI, AngleArg::BE_SEPARABLE, PatternNorm::PUBLISHED, geo().site, 0, pp);
  REQUIRE(cal_eta(p, 0.0, 0.0).eta == 0.0);
  REQUIRE(cal_eta_slope(p, 0.0, 0.0).slope == 0.0);
  CHECK_FALSE(cal_axis(p, 0.0, 0.0).ok);
  CHECK_FALSE(cal_solve(p, 0.0, 0.0, -0.01, 0.01, 0.0).ok);
}

namespace {

PointTarget cal_target(int id = 1) {
  PointTarget t{};
  t.id = id;
  t.b_rad = deg(0.4);
  t.e_rad = deg(15.2);
  t.rcs_mean_m2 = 100.0;
  return t;
}

class CutSource final : public IAmplitudeCut {
 public:
  bool zero(sim::world::TargetId, sim::Time) const override { return true; }
};

void check_cal_failure(RadarSensor& sensor, const LookSpec& l) {
  LookReturn ret;
  TruthSidecar side;
  try {
    radartest::run_look(sensor, l, ret, side);
    FAIL("expected a failed calibrated conversion");
  } catch (const sim::core::RunAbort& e) {
    CHECK(e.error().rule == "RAD_MONO_CAL");
    CHECK(e.error().cls == sim::core::ErrorClass::NUM);
    CHECK(e.error().src == sim::core::Source::SENSOR);
    CHECK(e.error().t_us == l.t_s + l.k * l.t_d);
  }
}

}  // namespace

TEST_CASE("BLAIR-CAL rejects nonfinite measurements before edge continuation", "[radar][sensor][BLAIR-CAL]") {
  const double inf = std::numeric_limits<double>::infinity();
  for (const double ratio : {std::numeric_limits<double>::quiet_NaN(), inf, -inf}) {
    CAPTURE(ratio);
    CHECK_FALSE(cal_axis(blair_pi(), 0.0, ratio).ok);
    for (const Combine comb : {Combine::BLAIR_OR, Combine::NCI}) {
      RadarConfig c{};
      c.combine = comb;
      c.monopulse = MonopulseVariant::BLAIR_CAL;
      Harness h(c, {cal_target()}, 1, 1, RcsFluctVariant::SW0, &blair_pi());
      const CutSource cut;
      const BinNoise nz{{1.0, 0.0}, {}, {ratio, 0.0}};
      auto setup = h.setup(c, 1, 1);
      setup.prebuilt_pattern = &blair_pi();
      setup.hooks.amplitude = &cut;
      setup.hooks.fixed_noise = &nz;
      h.rebuild(setup);
      LookSpec l{};
      l.k = 2;
      l.threshold = 0.25;
      check_cal_failure(*h.sensor, l);
    }
  }
}

TEST_CASE("BLAIR-CAL stops at the iteration limit at look end", "[radar][sensor][BLAIR-CAL]") {
  RadarConfig c{};
  c.monopulse = MonopulseVariant::BLAIR_CAL;
  LookSpec l{};
  l.k = 2;
  l.threshold = 0.25;
  // At broadside this positive ratio is below the first representable nonzero D/S.
  // With zero residual tolerance the bracket exists but none of the 200 iterates can match it.
  const BinNoise nz{{1.0, 0.0}, {}, {0x1p-501, 0.0}};
  const CutSource cut;
  std::vector<PointTarget> targets;
  SECTION("source bin") { targets.push_back(cal_target()); }
  SECTION("empty gate with false alarms") {
    c.false_alarm = FalseAlarmVariant::ON;
    l.threshold = threshold_nci(l.k, 1e-2).eta;
  }
  Harness h(c, targets, 9, 9, RcsFluctVariant::SW0, &blair_pi());
  auto setup = h.setup(c, 9, 9);
  setup.prebuilt_pattern = &blair_pi();
  setup.hooks.fixed_noise = &nz;
  setup.hooks.amplitude = &cut;
  h.rebuild(setup);
  LookReturn ret;
  TruthSidecar side;
  // A valid false-alarm threshold can leave a look empty. Replay a populated look
  // whose corrected bearing ratio has no exact crossing in binary64.
  bool selected = false;
  for (int look = 0; look < 100; ++look) {
    radartest::run_look(*h.sensor, l, ret, side);
    for (const auto& det : ret.look_det) {
      const double eta = (1.0 + l.k / (2.0 * det.snr_lin)) * det.r_b_lin;
      if (!cal_axis(blair_pi(), 0.0, eta, 0.0).ok) selected = true;
    }
    if (selected) break;
    l.t_s += 100000;
  }
  REQUIRE(selected);
  REQUIRE_FALSE(ret.look_det.empty());
  if (!targets.empty()) {
    const auto& d = ret.look_det.front();
    const double eta = (1.0 + l.k / (2.0 * d.snr_lin)) * d.r_b_lin;
    REQUIRE(eta == 0x1p-500);
    REQUIRE(cal_axis(blair_pi(), 0.0, eta).ok);
    REQUIRE_FALSE(cal_axis(blair_pi(), 0.0, eta, 0.0).ok);
  } else {
    REQUIRE(side.det.front().false_alarm);
  }
  setup.hooks.cal_tol_rel = 0.0;
  h.rebuild(setup);
  check_cal_failure(*h.sensor, l);
}

TEST_CASE("BLAIR-CAL normalization through the sensor at fixed observed input", "[radar][sensor][BLAIR-CAL]") {
  // With a present but cut source, receiver samples are identical under both normalization conventions.
  // With an emitting source, changing c_N under UNIT-BORESIGHT also preserves received power.
  const CutSource cut;
  bool emit = false;
  SECTION("fixed samples under either convention") {}
  SECTION("nonzero signal under unit normalization") { emit = true; }
  RadarConfig c{};
  c.monopulse = MonopulseVariant::BLAIR_CAL;
  sim::core::Detection ref{};
  bool have_ref = false;
  for (const PatternNorm norm : {PatternNorm::UNIT_BORESIGHT, PatternNorm::PUBLISHED}) {
    if (emit && norm == PatternNorm::PUBLISHED) continue;
    c.norm = norm;
    for (const double cn : {kPatternNormConst, 2.0, 1e200, 1e-200}) {
      // Raw gain to the fourth power must be representable for a PUBLISHED truth row.
      if (norm == PatternNorm::PUBLISHED && (cn == 1e200 || cn == 1e-200)) continue;
      CAPTURE(norm, cn, emit);
      c.ref.pattern_norm_const_lin = cn;
      REQUIRE(check_radar_config(c).empty());
      Harness h(c, {cal_target()}, 6, 2);
      auto setup = h.setup(c, 6, 2);
      setup.hooks.amplitude = emit ? nullptr : &cut;
      const BinNoise nz{{2.0, 0.0}, {0.1, -0.3}, {0.5, 0.2}};
      setup.hooks.fixed_noise = &nz;
      h.rebuild(setup);
      LookSpec l{};
      l.threshold = 0.1;
      LookReturn r;
      TruthSidecar s;
      radartest::run_look(*h.sensor, l, r, s);
      REQUIRE(r.look_det.size() == 1);
      const auto& d = r.look_det[0];
      if (!have_ref) { ref = d; have_ref = true; }
      CHECK(rel(d.snr_lin, ref.snr_lin) < 1e-12);
      CHECK(std::fabs(d.e_rad - ref.e_rad) < 1e-12);
      CHECK(std::fabs(d.b_rad - ref.b_rad) < 1e-12);
      CHECK(rel(d.sigma_e_rad, ref.sigma_e_rad) < 1e-12);
      CHECK(rel(d.sigma_b_rad, ref.sigma_b_rad) < 1e-12);
    }
  }
}

TEST_CASE("BLAIR-CAL measures a cut source and a merged bin from their observed ratios", "[radar][sensor][BLAIR-CAL]") {
  std::vector<PointTarget> targets{cal_target()};
  const CutSource cut;
  bool merged = false;
  SECTION("source present at zero noise-free SNR") {}
  SECTION("two radiating sources in one bin") {
    merged = true;
    auto other = cal_target(2);
    other.b_rad = deg(-0.3);
    other.e_rad = deg(14.7);
    other.rcs_mean_m2 = 10.0;
    targets.push_back(other);
  }
  for (const Combine comb : {Combine::BLAIR_OR, Combine::NCI}) {
    RadarConfig c{};
    c.monopulse = MonopulseVariant::BLAIR_CAL;
    c.combine = comb;
    Harness h(c, targets, 12, 3, RcsFluctVariant::SW0, &blair_pi());
    auto setup = h.setup(c, 12, 3);
    setup.prebuilt_pattern = &blair_pi();
    const BinNoise nz{{2.0, 0.0}, {-0.25, 0.0}, {0.5, 0.0}};
    setup.hooks.fixed_noise = &nz;
    setup.hooks.amplitude = merged ? nullptr : &cut;
    h.rebuild(setup);
    LookSpec l{};
    l.k = 2;
    l.threshold = 0.25;
    LookReturn r;
    TruthSidecar s;
    radartest::run_look(*h.sensor, l, r, s);
    REQUIRE(s.rows.size() == targets.size() * l.k);
    for (const auto& row : s.rows) {
      if (merged) CHECK(row.snr_inst_lin > 0.0);
      else CHECK(row.snr_inst_lin == 0.0);
    }
    setup.radar.monopulse = MonopulseVariant::BLAIR_SIGNAL;
    h.rebuild(setup);
    LookReturn reference;
    TruthSidecar reference_side;
    radartest::run_look(*h.sensor, l, reference, reference_side);
    REQUIRE(s.det.size() == (comb == Combine::NCI ? 1 : l.k));
    for (std::size_t i = 0; i < s.det.size(); ++i) {
      CHECK_FALSE(s.det[i].false_alarm);
      CHECK(s.det[i].merged == merged);
      CHECK(s.det[i].n_contrib == targets.size());
      const auto& det = comb == Combine::NCI ? r.look_det.at(i) : r.dwells[i].det.at(0);
      const auto& observed = comb == Combine::NCI ? reference.look_det.at(i) : reference.dwells[i].det.at(0);
      CHECK(det.snr_lin == observed.snr_lin);
      CHECK(det.r_b_lin == observed.r_b_lin);
      CHECK(det.r_e_lin == observed.r_e_lin);
      REQUIRE(det.id == s.det[i].id);
      const double m = det.k_int;
      const double f = 1.0 + m / (2.0 * det.snr_lin);
      const auto axis = [&](double angle, double ratio, double sigma) {
        REQUIRE(std::fabs(f * ratio) < 2.0);
        const auto sd = axis_sum_diff(angle, 0.0, pattern_kappa(PatternVariant::BLAIR_PI));
        CHECK(std::fabs(sd.d / sd.s - f * ratio) < 2e-12);
        const double slope = slope_dq(blair_pi(), angle, 0.0);
        CHECK(rel(sigma, sigma_estimate(slope, det.snr_lin, ratio, m, c.sigma_model, kRatioMax)) < 1e-7);
      };
      axis(det.b_rad, det.r_b_lin, det.sigma_b_rad);
      axis(det.e_rad - l.e_hat, det.r_e_lin, det.sigma_e_rad);
    }
  }
}
