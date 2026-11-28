// SPDX-License-Identifier: MIT
// MDL-RAD-MONOPULSE-v1 (CH06 6.8), single-dwell measurements.
#include "world/radar/monopulse.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <pharos/geo.hpp>

#include "core/num/params.hpp"

namespace sim::world::radar {
namespace {

constexpr double kUvShrinkArg = 1.0 - 2e-12;  // (u, v) radius^2 limit of 6.8.3

// CH06 6.8.1 requires a residual check and a crossing within this angular tolerance.
constexpr double kCalAngleTol = 2.5e-13;

PatternParams cal_shape(const AntennaPattern& pat) noexcept {
  PatternParams shape = pat.params();
  shape.norm_const_lin = 1.0;  // EQ-06-016 common amplitude cancels from D/S and its derivative
  return shape;
}

}  // namespace

MonoParams mono_params(const RadarReference& ref) noexcept {
  return MonoParams{ref.monopulse_km0_prad, ref.monopulse_r_max_lin};
}

double mono_ratio(const Cplx& s, const Cplx& d) noexcept { return re_conj_prod(s, d) / norm2(s); }

double mono_slope(double x_p, double km0) noexcept { return km0 * std::cos(x_p); }

double clip_ratio(double r, double r_max) noexcept { return std::copysign(std::min(std::fabs(r), r_max), r); }

double sigma_estimate(double km, double xi, double r, double m, SigmaModel model, double r_max) noexcept {
  const double rc = clip_ratio(r, r_max);
  const double corr = 1.0 + m / (2.0 * xi);
  double beta = 0.0;
  if (model == SigmaModel::BLAIR_249) {
    beta = std::sqrt(1.0 + m * rc * rc / (4.0 * xi));
  } else {
    const double t = corr * rc;  // ((1 + m/(2 Xi)) r_c)
    beta = std::sqrt(1.0 + t * t);
  }
  return (1.0 / (km * std::sqrt(2.0 * xi))) * corr * beta;  // EQ-06-084
}

bool mono_domain_warn(double eta_e, double eta_b) noexcept {
  return std::fabs(eta_e) >= kMonoDomainLimit || std::fabs(eta_b) >= kMonoDomainLimit;
}

AngleOut axis_to_be(const AntennaPattern& pat, const AxisPoint& xm, double sigma_axis_b, double sigma_axis_e) {
  if (pat.angle_arg() == AngleArg::BE_SEPARABLE) {
    return AngleOut{xm.b, xm.e + pat.tilt_rad(), sigma_axis_b, sigma_axis_e, 0.0, false};  // EQ-06-049
  }
  // EQ-06-053: u = sin(theta_u), v = sin(theta_v), (b, e) = EQ-04-016(u, v), J = d(B,E)/d(u,v) diag(cos, cos).
  double u = std::sin(xm.b);
  double v = std::sin(xm.e);
  bool shrunk = false;
  const double r2 = u * u + v * v;
  if (r2 > kUvShrinkArg) {
    // SPEC-GAP: 6.8.3 says "shrink (u, v) to the radius sqrt(1 - 2e-12)" without the operations; a radial scaling
    // by sqrt(1 - 2e-12) / |(u, v)| is used.
    const double f = std::sqrt(kUvShrinkArg) / std::sqrt(r2);
    u = u * f;
    v = v * f;
    shrunk = true;
  }
  const auto [b, e] = geo::uv_to_be(pat.site(), u, v);
  const Mat<2, 2> jg = geo::jac_be_wrt_uv(pat.site(), u, v);
  // 6.8.3: after the shrink diag(cos theta_u, cos theta_v) is taken at the shrunk point, cos(asin u'), cos(asin v'),
  // like the Jacobian; without the shrink it is cos(x^b_m), cos(x^e_m).
  const double cu = shrunk ? std::cos(std::asin(u)) : std::cos(xm.b);
  const double cv = shrunk ? std::cos(std::asin(v)) : std::cos(xm.e);
  const double j00 = jg.m[0][0] * cu;
  const double j01 = jg.m[0][1] * cv;
  const double j10 = jg.m[1][0] * cu;
  const double j11 = jg.m[1][1] * cv;
  // SPEC-GAP: the order of the 2x2 product J diag(su^2, sv^2) J^T is not written; sums over the inner index ascending.
  const double a = sigma_axis_b * sigma_axis_b;  // axis u is the bearing-like axis (EQ-06-026: x^b = asin u)
  const double c = sigma_axis_e * sigma_axis_e;
  const double c11 = j00 * a * j00 + j01 * c * j01;
  const double c12 = j00 * a * j10 + j01 * c * j11;
  const double c22 = j10 * a * j10 + j11 * c * j11;
  const double sb = std::sqrt(c11);
  const double se = std::sqrt(c22);
  return AngleOut{b, e, sb, se, c12 / (sb * se), shrunk};
}

MonoMeas measure_dwell_signal(const AntennaPattern& pat, const AxisPoint& xp, const Cplx& s, const Cplx& de,
                              const Cplx& db, double obs_snr, SigmaModel model, const MonoParams& mp) {
  MonoMeas m{};
  m.r_e = mono_ratio(s, de);  // EQ-06-047
  m.r_b = mono_ratio(s, db);
  const double f = 1.0 + 1.0 / (2.0 * obs_snr);  // EQ-06-048
  m.eta_e = f * m.r_e;
  m.eta_b = f * m.r_b;
  const double km_e = mono_slope(xp.e, mp.km0);
  const double km_b = mono_slope(xp.b, mp.km0);
  const AxisPoint xm{xp.b + m.eta_b / km_b, xp.e + m.eta_e / km_e};  // EQ-06-049 (unclipped eta)
  const double se = sigma_estimate(km_e, obs_snr, m.r_e, 1.0, model, mp.r_max);
  const double sb = sigma_estimate(km_b, obs_snr, m.r_b, 1.0, model, mp.r_max);
  m.angles = axis_to_be(pat, xm, sb, se);
  m.warn = mono_domain_warn(m.eta_e, m.eta_b) || m.angles.shrunk;
  return m;
}

MonoMeas measure_dwell_compare(const AntennaPattern& pat, const AxisPoint& xp, const CompareInputs& in,
                               double obs_snr, SigmaModel model, const MonoParams& mp) {
  MonoMeas m{};
  const double km_e = mono_slope(xp.e, mp.km0);
  const double km_b = mono_slope(xp.b, mp.km0);
  // EQ-06-054: generating and reported standard deviation varsigma_a(R, r(0)_a; 1) from the noise-free sums.
  const double r0e = mono_ratio(in.s0, in.de0);
  const double r0b = mono_ratio(in.s0, in.db0);
  const double sg_e = sigma_estimate(km_e, obs_snr, r0e, 1.0, model, mp.r_max);
  const double sg_b = sigma_estimate(km_b, obs_snr, r0b, 1.0, model, mp.r_max);
  const AxisPoint xm{in.xt.b + sg_b * in.z_b, in.xt.e + sg_e * in.z_e};
  const double f = 1.0 + 1.0 / (2.0 * obs_snr);
  m.r_e = km_e * (xm.e - xp.e) / f;  // back-filled ratio fields (6.8.4)
  m.r_b = km_b * (xm.b - xp.b) / f;
  m.eta_e = f * m.r_e;
  m.eta_b = f * m.r_b;
  // SPEC-GAP: 6.8.4 does not say how the GAUSS-249 axis-space measurement reaches BE under UV-EXACT; the EQ-06-053
  // conversion of the signal path is applied to x_m and the reported axis standard deviations.
  m.angles = axis_to_be(pat, xm, sg_b, sg_e);
  m.warn = mono_domain_warn(m.eta_e, m.eta_b) || m.angles.shrunk;
  return m;
}

CalValue cal_eta(const AntennaPattern& pat, double x, double x_p) noexcept {
  const AxisSumDiff sd = axis_sum_diff(x, x_p, pattern_kappa(pat.variant()), cal_shape(pat));
  return CalValue{sd.s, sd.d / sd.s};
}

CalSlope cal_eta_slope(const AntennaPattern& pat, double x, double x_p) noexcept {
  const double kappa = pattern_kappa(pat.variant());
  const PatternParams pp = cal_shape(pat);
  const AxisSumDiff sd = axis_sum_diff(x, x_p, kappa, pp);
  const AxisSumDiff dd = axis_sum_diff_dxt(x, x_p, kappa, pp);
  const double eta = sd.d / sd.s;
  return CalSlope{eta, dd.d / sd.s - eta * (dd.s / sd.s)};
}

CalPoint cal_solve(const AntennaPattern& pat, double x_p, double t, double lo, double hi, double x0,
                   double tol_rel) noexcept {
  const double tol = tol_rel * std::max(1.0, std::fabs(t));
  double x = (x0 > lo && x0 < hi) ? x0 : lo + 0.5 * (hi - lo);
  for (std::int64_t it = 0; it < num::kBisectMaxIter; ++it) {
    const CalSlope e = cal_eta_slope(pat, x, x_p);
    if (!(std::isfinite(e.eta) && std::isfinite(e.slope) && e.slope > 0.0)) return {};
    const double f = e.eta - t;
    if (std::fabs(f) <= tol) {
      // Only the side toward the root needs a sign check. An existing narrower bracket suffices.
      const double near_root = f > 0.0 ? x - kCalAngleTol : x + kCalAngleTol;
      if (f == 0.0 || near_root <= lo || near_root >= hi) return {x, e.slope, true};
      const double near_eta = cal_eta(pat, near_root, x_p).eta;
      if (f > 0.0 ? near_eta <= t : near_eta >= t) return {x, e.slope, true};
    }
    if (f < 0.0) {
      lo = x;
    } else {
      hi = x;
    }
    const double xn = x - f / e.slope;  // Newton step, kept only strictly inside the bracket
    x = (xn > lo && xn < hi) ? xn : lo + 0.5 * (hi - lo);
  }
  return {};
}

CalPoint cal_axis(const AntennaPattern& pat, double x_p, double eta_hat, double tol_rel) noexcept {
  CalPoint fail{};
  if (!std::isfinite(eta_hat)) return fail;
  const bool edge = !(std::fabs(eta_hat) < kMonoDomainLimit);
  const double t = edge ? std::copysign(kMonoDomainLimit, eta_hat) : eta_hat;  // eta_edge = +-2 outside the interval
  const CalValue e0 = cal_eta(pat, x_p, x_p);
  if (!(e0.s > 0.0 && std::fabs(e0.eta) < kMonoDomainLimit)) return fail;
  CalPoint r{};
  if (e0.eta == t) {
    const CalSlope k = cal_eta_slope(pat, x_p, x_p);
    if (!(std::isfinite(k.slope) && k.slope > 0.0)) return fail;
    r = CalPoint{x_p, k.slope, true};
  } else {
    const double sg = t > e0.eta ? 1.0 : -1.0;
    // SPEC-GAP: the squint step reads radar.pattern.squint0_deg as EQ-06-019 does (deg_to_rad, then / cos x_p).
    const double step = kCalStepOfSquint * (geo::deg_to_rad(pat.params().squint0_deg) / std::cos(x_p));
    double prev = x_p;
    double eprev = e0.eta;
    bool found = false;
    for (int j = 1; j <= kCalMaxProbe && !found; ++j) {
      const double xj = x_p + sg * (static_cast<double>(j) * step);
      const CalValue ej = cal_eta(pat, xj, x_p);
      if (!(ej.s > 0.0 && std::isfinite(ej.eta) && sg * ej.eta > sg * eprev)) return fail;
      if (sg * ej.eta >= sg * t) {
        const double lo = sg > 0.0 ? prev : xj;
        const double hi = sg > 0.0 ? xj : prev;
        const double elo = sg > 0.0 ? eprev : ej.eta;
        const double ehi = sg > 0.0 ? ej.eta : eprev;
        const double x0 = lo + (t - elo) * ((hi - lo) / (ehi - elo));  // secant point of the bracket
        r = cal_solve(pat, x_p, t, lo, hi, x0, tol_rel);
        if (!r.ok) return fail;
        found = true;
      } else {
        prev = xj;
        eprev = ej.eta;
      }
    }
    if (!found) return fail;
  }
  // Outside the interval: the straight continuation from the edge, continuous and increasing in eta-hat.
  if (edge) r.x = r.x + (eta_hat - t) / r.slope;
  if (!std::isfinite(r.x)) return fail;
  return r;
}

MonoMeas measure_dwell_cal(const AntennaPattern& pat, const AxisPoint& xp, const Cplx& s, const Cplx& de,
                           const Cplx& db, double obs_snr, SigmaModel model, const MonoParams& mp) {
  MonoMeas m{};
  m.r_e = mono_ratio(s, de);  // EQ-06-047
  m.r_b = mono_ratio(s, db);
  const double f = 1.0 + 1.0 / (2.0 * obs_snr);  // EQ-06-048
  m.eta_e = f * m.r_e;
  m.eta_b = f * m.r_b;
  const CalPoint ce = cal_axis(pat, xp.e, m.eta_e, mp.cal_tol_rel);  // unclipped eta-hat, as EQ-06-049
  const CalPoint cb = cal_axis(pat, xp.b, m.eta_b, mp.cal_tol_rel);
  m.cal_ok = ce.ok && cb.ok;
  if (!m.cal_ok) return m;
  const double se = sigma_estimate(ce.slope, obs_snr, m.r_e, 1.0, model, mp.r_max);  // EQ-06-084, k^a_m -> kappa_a
  const double sb = sigma_estimate(cb.slope, obs_snr, m.r_b, 1.0, model, mp.r_max);
  m.angles = axis_to_be(pat, AxisPoint{cb.x, ce.x}, sb, se);
  m.warn = mono_domain_warn(m.eta_e, m.eta_b) || m.angles.shrunk;
  return m;
}

}  // namespace sim::world::radar
