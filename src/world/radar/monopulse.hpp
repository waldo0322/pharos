// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/monopulse.hpp (sim_world). MDL-RAD-MONOPULSE-v1 (CH06 6.8): monopulse ratio (EQ-06-047), bias
// correction (EQ-06-048), measured angle (EQ-06-049, EQ-06-050), standard deviation estimate (EQ-06-051, EQ-06-084)
// with the domain rule (EQ-06-052), the UV-EXACT conversion (EQ-06-053), the experimental GAUSS-249 variant
// (EQ-06-054) and the default calibrated variant BLAIR-CAL (ADR-9029) of one dwell. The NCI combination is in
// look_combine.hpp.

#include "world/radar/iq.hpp"
#include "world/radar/pattern.hpp"
#include "world/radar/radar_params.hpp"

namespace sim::world::radar {

// Relative residual tolerance of the calibrated inverse (CH06 6.8.1).
inline constexpr double kCalTolRel = 1e-12;
inline constexpr double kCalStepOfSquint = 0.25;
inline constexpr int kCalMaxProbe = 64;

// The reference keys the monopulse model reads (6.8.4 key table), at their defaults unless declared otherwise.
struct MonoParams {
  double km0 = kKm0PerRad;   // radar.monopulse.km0_prad (k_m0)
  double r_max = kRatioMax;  // radar.monopulse.r_max_lin (r_max)
#if defined(PHAROS_TEST_HOOKS)
  double cal_tol_rel = kCalTolRel;
#else
  static constexpr double cal_tol_rel = kCalTolRel;
#endif
};
[[nodiscard]] MonoParams mono_params(const RadarReference& ref) noexcept;

// EQ-06-047: r_a = Re(d_a s*) / |s|^2. |s| = 0 is E-NUM (the caller checks).
[[nodiscard]] double mono_ratio(const Cplx& s, const Cplx& d) noexcept;
// k^a_m = k_m0 cos x^a_p (EQ-06-050).
[[nodiscard]] double mono_slope(double x_p, double km0) noexcept;
// r_{a,c} = sign(r) min(|r|, r_max) (EQ-06-052).
[[nodiscard]] double clip_ratio(double r, double r_max) noexcept;
// varsigma_a(Xi, r; m) of EQ-06-084 (the ratio is clipped at r_max inside). m = 1 with BLAIR-249 is EQ-06-051.
[[nodiscard]] double sigma_estimate(double km, double xi, double r, double m, SigmaModel model, double r_max) noexcept;
// W-MONODOMAIN of EQ-06-052: |eta_hat_e| >= 2 or |eta_hat_b| >= 2.
[[nodiscard]] bool mono_domain_warn(double eta_e, double eta_b) noexcept;

struct AngleOut {  // measured angles in BE and their reported covariance
  double b_rad;
  double e_rad;
  double sigma_b_rad;
  double sigma_e_rad;
  double rho_be;
  bool shrunk;  // UV-EXACT: (u, v) was moved onto the radius sqrt(1 - 2e-12) (records W-MONODOMAIN)
};
// Axis-space measurement x_m and axis standard deviations to BE: BE-SEPARABLE b = x^b, e = x^e + e_b, rho = 0
// (EQ-06-049); UV-EXACT by EQ-06-053.
[[nodiscard]] AngleOut axis_to_be(const AntennaPattern& pat, const AxisPoint& xm, double sigma_axis_b,
                                  double sigma_axis_e);

struct MonoMeas {
  double r_e = 0.0;  // monopulse ratio fields (back-filled for GAUSS-249, 6.8.4)
  double r_b = 0.0;
  double eta_e = 0.0;  // bias-corrected values used for W-MONODOMAIN
  double eta_b = 0.0;
  AngleOut angles{};
  bool warn = false;    // W-MONODOMAIN (EQ-06-052, and the UV-EXACT shrink)
  bool cal_ok = true;   // both calibrated axis conversions succeeded
};

// BLAIR-SIGNAL of one dwell (EQ-06-047 - EQ-06-052; UV-EXACT EQ-06-053). R is the observed SNR of the bin.
[[nodiscard]] MonoMeas measure_dwell_signal(const AntennaPattern& pat, const AxisPoint& xp, const Cplx& s,
                                            const Cplx& de, const Cplx& db, double obs_snr, SigmaModel model,
                                            const MonoParams& mp);

// GAUSS-249 of one dwell (EQ-06-054): xt = truth axis factors of the provenance target, s0/de0/db0 the noise-free sums
// of the bin, z_e, z_b the noises w_eI, w_bI of the bin.
struct CompareInputs {
  AxisPoint xt;
  Cplx s0;
  Cplx de0;
  Cplx db0;
  double z_e;
  double z_b;
};
[[nodiscard]] MonoMeas measure_dwell_compare(const AntennaPattern& pat, const AxisPoint& xp, const CompareInputs& in,
                                             double obs_snr, SigmaModel model, const MonoParams& mp);

// ---------------------------------------------------------------------------------------------------------------------
// BLAIR-CAL (ADR-9029): the bias-corrected ratio eta-hat_a (EQ-06-048, EQ-06-060) is converted to the axis
// argument with the inverse of the implemented error function instead of the straight line of EQ-06-049/050.
//   Error function of axis a at pointing argument x_p: eta_a(x; x_p) = D_a(x, x_p) / S_a(x, x_p) (EQ-06-019, EQ-06-020,
//   the pattern code's axis_sum_diff; the EQ-06-022 normalisation cancels in the ratio; no other-axis term, 6.4.2).
//   Calibrated interval: the connected interval around x_p on which |eta_a| <= 2 (the EQ-06-052 limit), on which
//   eta_a is strictly increasing (checked over the field of view by tools/python/ch06/mono_cal_ref.py --scan).
//   |eta-hat| < 2: x_m is the root of eta_a(x; x_p) = eta-hat in that interval; |eta-hat| >= 2:
//   x_m = x_edge + (eta-hat - eta_edge) / kappa_edge at the edge eta_edge = +-2 with the slope kappa_edge there.
//   Reported standard deviation: EQ-06-084 with k^a_m replaced by the local slope kappa_a = d eta_a / dx at x_m.
struct CalValue {  // eta_a(x; x_p) with S_a (the sign of the sum pattern bounds the interval)
  double s;
  double eta;
};
struct CalSlope {  // eta_a(x; x_p) and d eta_a / dx (analytic, axis_sum_diff_dxt)
  double eta;
  double slope;
};
[[nodiscard]] CalValue cal_eta(const AntennaPattern& pat, double x, double x_p) noexcept;
[[nodiscard]] CalSlope cal_eta_slope(const AntennaPattern& pat, double x, double x_p) noexcept;

struct CalPoint {
  double x = 0.0;      // axis argument (rad)
  double slope = 0.0;  // d eta_a / dx at x (rad^-1)
  bool ok = false;     // successful conversion requires a finite angle and finite positive slope
};
// The root of eta_a(x; x_p) = t on [lo, hi] (eta_a increasing, eta_a(lo) <= t <= eta_a(hi)) by bracketed Newton: a
// Newton step is taken only when it falls strictly inside the current bracket, otherwise the bracket midpoint
// lo + 0.5 (hi - lo). x0 is the first iterate (the midpoint when x0 is not strictly inside). Ends when
// the residual meets tol_rel max(1, |t|) and the angle lies within 2.5e-13 rad of a crossing.
// Exhausting num.bisect.max_iter is a numerical failure.
[[nodiscard]] CalPoint cal_solve(const AntennaPattern& pat, double x_p, double t, double lo, double hi,
                                 double x0, double tol_rel = kCalTolRel) noexcept;
// x_m and kappa_a of eta-hat on the axis with pointing argument x_p (the conversion of BLAIR-CAL). The bracket is found
// by probes x_p + sg j (sq / 4), j = 1, 2, ... (sq the squint of EQ-06-019, sg the side of eta-hat), each with S_a > 0
// and eta_a strictly beyond the previous probe; the first probe at or beyond the target closes it (not ok when a probe
// breaks this or 64 probes do not reach the target). x0 of cal_solve is the secant point of the bracket.
[[nodiscard]] CalPoint cal_axis(const AntennaPattern& pat, double x_p, double eta_hat,
                                double tol_rel = kCalTolRel) noexcept;

// BLAIR-CAL of one dwell: EQ-06-047, EQ-06-048 and EQ-06-052 as BLAIR-SIGNAL; angles by cal_axis on each axis; sigma
// EQ-06-084 with kappa_a; UV-EXACT EQ-06-053. R is the observed SNR of the bin.
[[nodiscard]] MonoMeas measure_dwell_cal(const AntennaPattern& pat, const AxisPoint& xp, const Cplx& s, const Cplx& de,
                                         const Cplx& db, double obs_snr, SigmaModel model, const MonoParams& mp);

}  // namespace sim::world::radar
