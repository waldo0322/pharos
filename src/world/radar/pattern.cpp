// SPDX-License-Identifier: MIT
// MDL-RAD-PATTERN-v1 (CH06 6.4). Operation order: CH06 6.1.3, left to right as the equations are written.
#include "world/radar/pattern.hpp"

#include <cmath>
#include <cstddef>

#include <pharos/geo.hpp>

#include "core/constants.hpp"
#include "core/errors.hpp"
#include "core/num/bw_table.hpp"
#include "core/num/fmin.hpp"
#include "core/num/params.hpp"

namespace sim::world::radar {
namespace {

using constants::PI;

constexpr double kHalfPi = 0.5 * PI;      // exact
constexpr double kKappaPi = 0.25 * PI;    // pi/4, exact
constexpr double kAfZero = 1e-9;          // |psi_2| < 1e-9: array factor 1 (6.4.2)
constexpr double kBwLo = 1e-6;            // root bracket of 6.4.5 (rad)
constexpr double kBwHi = 0.1;
constexpr double kBwTol = 1e-13;

double squint_rad(double x_p, const PatternParams& pp) noexcept {  // EQ-06-019
  return geo::deg_to_rad(pp.squint0_deg) / std::cos(x_p);
}

// SPEC-GAP: 6.4.2 gives no derivative of the pattern; BLAIR-CAL (6.8) needs d eta_a / dx. Below |psi| = 1e-4 the
// closed form of d/dpsi [sin(N psi) / (N sin psi)] loses digits (its two terms cancel, absolute error about
// 2 eps / |psi|), so the Taylor series about 0 is used there, three terms:
//   -(N^2 - 1)/3 psi + (N^2 - 1)(3N^2 - 7)/90 psi^3 - (N^2 - 1)(3N^4 - 18N^2 + 31)/2520 psi^5;
// at |psi| = 1e-4 and N = 55 the omitted terms are 1.8e-19 and the rounding error of the closed form is about
// 2 eps / |psi| = 4.4e-12, against a derivative of size 0.1.
constexpr double kAfSeries = 1e-4;

double array_factor_dpsi(double psi, double n) noexcept {
  if (std::fabs(psi) < kAfZero) return 0.0;  // derivative of the constant branch of EQ-06-016
  if (std::fabs(psi) < kAfSeries) {
    const double n2 = n * n;
    const double c1 = -(n2 - 1.0) / 3.0;
    const double c3 = (n2 - 1.0) * (3.0 * n2 - 7.0) / 90.0;
    const double c5 = -(n2 - 1.0) * (3.0 * n2 * n2 - 18.0 * n2 + 31.0) / 2520.0;
    const double p2 = psi * psi;
    return psi * (c1 + p2 * (c3 + p2 * c5));
  }
  const double sp = std::sin(psi);
  return (n * std::cos(n * psi) * sp - std::sin(n * psi) * std::cos(psi)) / (n * sp * sp);
}

double sinc_da(double a) noexcept { return (a * std::cos(a) - std::sin(a)) / (a * a); }  // d/da [sin(a) / a]

// f(delta) = (S_a(x_p + sg delta, x_p) / S_a(x_p, x_p))^p - 1/2, powers as left-to-right products.
double bw_f(double delta, double sg, double x_p, double s_ref, double kappa, int power,
            const PatternParams& pp) noexcept {
  const double v = axis_sum_diff(x_p + sg * delta, x_p, kappa, pp).s / s_ref;
  double r = v;
  for (int i = 1; i < power; ++i) r = r * v;
  return r - 0.5;
}

}  // namespace

PatternParams pattern_params(const RadarReference& ref) noexcept {
  return PatternParams{ref.n_elem, ref.pattern_norm_const_lin, ref.pattern_squint0_deg};
}

double pattern_kappa(PatternVariant) noexcept { return kKappaPi; }

double axis_voltage(double x_t, double x_p, double kappa, const PatternParams& pp) noexcept {
  const double st = std::sin(x_t);
  const double psi1 = kappa * st;                         // EQ-06-017
  const double psi2 = kHalfPi * (st - std::sin(x_p));     // EQ-06-018
  const double n = static_cast<double>(pp.n_elem);
  double af = 1.0;
  if (!(std::fabs(psi2) < kAfZero)) af = std::sin(n * psi2) / (n * std::sin(psi2));
  const double br = std::sin(psi1 + kHalfPi) / (psi1 + kHalfPi) + std::sin(psi1 - kHalfPi) / (psi1 - kHalfPi);
  return (PI / (4.0 * pp.norm_const_lin)) * af * br;     // EQ-06-016
}

AxisSumDiff axis_sum_diff(double x_t, double x_p, double kappa, const PatternParams& pp) noexcept {
  const double sq = squint_rad(x_p, pp);
  const double vp = axis_voltage(x_t, x_p + sq, kappa, pp);
  const double vm = axis_voltage(x_t, x_p - sq, kappa, pp);
  return AxisSumDiff{vp + vm, vp - vm};                   // EQ-06-020
}

double axis_voltage_dxt(double x_t, double x_p, double kappa, const PatternParams& pp) noexcept {
  const double st = std::sin(x_t);
  const double psi1 = kappa * st;                         // EQ-06-017
  const double psi2 = kHalfPi * (st - std::sin(x_p));     // EQ-06-018
  const double n = static_cast<double>(pp.n_elem);
  double af = 1.0;
  if (!(std::fabs(psi2) < kAfZero)) af = std::sin(n * psi2) / (n * std::sin(psi2));
  const double ap = psi1 + kHalfPi;
  const double am = psi1 - kHalfPi;
  const double br = std::sin(ap) / ap + std::sin(am) / am;
  const double dbr = sinc_da(ap) + sinc_da(am);
  // d/dx_t of EQ-06-016: (pi / (4 c_N)) cos x_t [(pi/2) AF'(psi_2) BR(psi_1) + AF(psi_2) kappa BR'(psi_1)].
  const double inner = kHalfPi * array_factor_dpsi(psi2, n) * br + af * kappa * dbr;
  return (PI / (4.0 * pp.norm_const_lin)) * std::cos(x_t) * inner;
}

AxisSumDiff axis_sum_diff_dxt(double x_t, double x_p, double kappa, const PatternParams& pp) noexcept {
  const double sq = squint_rad(x_p, pp);
  const double dp = axis_voltage_dxt(x_t, x_p + sq, kappa, pp);
  const double dm = axis_voltage_dxt(x_t, x_p - sq, kappa, pp);
  return AxisSumDiff{dp + dm, dp - dm};                   // d/dx_t of EQ-06-020
}

BeamwidthResult beamwidth_rad(double x_p, double kappa, int power, const PatternParams& pp) {
  const double s_ref = axis_sum_diff(x_p, x_p, kappa, pp).s;
  BeamwidthResult out{true, false, 0.0};
  for (const double sg : {1.0, -1.0}) {
    const double f_lo = bw_f(kBwLo, sg, x_p, s_ref, kappa, power, pp);
    const double f_hi = bw_f(kBwHi, sg, x_p, s_ref, kappa, power, pp);
    if (!(f_lo > 0.0 && 0.0 > f_hi)) {
      out.ok = false;
      return out;
    }
    // 6.4.5: f(mid) > 0 moves lo to mid, otherwise hi; num::bisect_real moves hi when pred(mid) is true.
    const num::BisectResult r = num::bisect_real(
        [&](double mid) { return !(bw_f(mid, sg, x_p, s_ref, kappa, power, pp) > 0.0); }, kBwLo, kBwHi, kBwTol,
        num::kBisectMaxIter);
    out.numbound = out.numbound || r.numbound;
    out.width = out.width + r.x;
  }
  return out;
}

BeamwidthTable build_beamwidth_table(double kappa, int power, Time t_us, const PatternParams& pp) {
  BeamwidthTable t{};
  for (std::size_t i = 0; i < t.size(); ++i) {
    const double x = static_cast<double>(i) * num::kBwTableStep;  // x_i = i * H
    const BeamwidthResult r = beamwidth_rad(x, kappa, power, pp);
    // E-NUM RAD_BW_BRACKET for an unbracketed root (6.4.5, CH02 2.4b.3).
    if (!r.ok)
      core::abort_run_from(core::Source::SENSOR, core::ErrorClass::NUM, t_us, "RAD_BW_BRACKET",
                           "beamwidth node {} power {}", i, power);
    // SPEC-GAP: 6.4.5 does not say whether reaching num.bisect.max_iter here records W-NUMBOUND; with tol 1e-13 on
    // [1e-6, 0.1] the limit is never reached (about 40 midpoints), so the flag is dropped.
    t[i] = r.width;
  }
  return t;
}

AntennaPattern::Tables AntennaPattern::build_tables(double kappa, Time t_us, const PatternParams& pp) {
  Tables t{};
  t.one_way = build_beamwidth_table(kappa, 2, t_us, pp);
  t.two_way = build_beamwidth_table(kappa, 4, t_us, pp);
  return t;
}

AntennaPattern::AntennaPattern(PatternVariant v, AngleArg arg, PatternNorm norm, const geo::Site& site, Time t_us,
                               const PatternParams& pp)
    : AntennaPattern(v, arg, norm, site, pp, build_tables(pattern_kappa(v), t_us, pp)) {}

AntennaPattern::AntennaPattern(const AntennaPattern& tables, PatternVariant v, AngleArg arg, PatternNorm norm,
                               const geo::Site& site, Time t_us, const PatternParams& pp)
    : AntennaPattern(v, arg, norm, site, pp, Tables{tables.t1_, tables.t2_}) {
  if (!(tables.kappa_ == kappa_ && tables.pp_.n_elem == pp_.n_elem && tables.pp_.norm_const_lin == pp_.norm_const_lin &&
        tables.pp_.squint0_deg == pp_.squint0_deg))
    core::abort_run_from(core::Source::SENSOR, core::ErrorClass::RES, t_us, "INTERNAL",
                         "beamwidth tables of another pattern (kappa, N, c_N or squint)");
}

AntennaPattern::AntennaPattern(PatternVariant v, AngleArg arg, PatternNorm norm, const geo::Site& site,
                               const PatternParams& pp, const Tables& tables)
    : v_(v),
      arg_(arg),
      norm_(norm),
      site_(site),
      pp_(pp),
      kappa_(pattern_kappa(v)),
      s0_(axis_sum_diff(0.0, 0.0, pattern_kappa(v), pp).s),
      scale_(norm == PatternNorm::UNIT_BORESIGHT ? axis_sum_diff(0.0, 0.0, pattern_kappa(v), pp).s : 1.0),
      sigma0_(0.0),
      t1_(tables.one_way),
      t2_(tables.two_way) {
  const double s = s0_ / scale_;
  sigma0_ = s * s;
}

AxisPoint AntennaPattern::axis_args(double b_rad, double e_rad) const {
  if (arg_ == AngleArg::BE_SEPARABLE) return AxisPoint{b_rad, e_rad - site_.tilt_rad};  // EQ-06-015
  const geo::Uvw d = geo::rbe_to_uvw(site_, b_rad, e_rad);                              // EQ-06-026
  return AxisPoint{std::asin(d.u), std::asin(d.v)};
}

AxisSumDiff AntennaPattern::norm_sd(double x_t, double x_p) const noexcept {
  const AxisSumDiff r = axis_sum_diff(x_t, x_p, kappa_, pp_);
  if (norm_ == PatternNorm::PUBLISHED) return r;
  return AxisSumDiff{r.s / scale_, r.d / scale_};  // EQ-06-022 UNIT-BORESIGHT
}

PatternValue AntennaPattern::eval(const AxisPoint& t, const AxisPoint& p) const {
  PatternValue out{};
  const AxisSumDiff be = norm_sd(p.e, p.e);
  const AxisSumDiff bb = norm_sd(p.b, p.b);
  out.sigma_bs = be.s * bb.s;
  if (v_ != PatternVariant::GAUSS) {  // BLAIR-PI
    const AxisSumDiff e = norm_sd(t.e, p.e);
    const AxisSumDiff b = norm_sd(t.b, p.b);
    out.sigma = e.s * b.s;    // EQ-06-021
    out.delta_e = e.d * b.s;
    out.delta_b = e.s * b.d;
    out.q = 0.0;
    return out;
  }
  // GAUSS (EQ-06-024); the same Q feeds EQ-06-087 (6.4.6 computation order).
  const double th2w0 = t2_[0];
  const double qe = (t.e - p.e) / (th2w0 / std::cos(p.e));
  const double qb = (t.b - p.b) / (th2w0 / std::cos(p.b));
  const double q = qe * qe + qb * qb;
  out.q = q;
  out.sigma = out.sigma_bs * std::exp(-kLn2 * q);
  out.delta_e = 0.0;  // no difference channel (6.4.6, ADR-0063)
  out.delta_b = 0.0;
  return out;
}

double AntennaPattern::pointing_loss_db(const PatternValue& pv) const {
  if (v_ == PatternVariant::GAUSS) return kGaussLossK * pv.q;  // EQ-06-087
  return -40.0 * std::log10(std::fabs(pv.sigma / pv.sigma_bs));  // EQ-06-023
}

double AntennaPattern::scan_gain_db(const PatternValue& pv) const { return 40.0 * std::log10(pv.sigma_bs / sigma0_); }

}  // namespace sim::world::radar
