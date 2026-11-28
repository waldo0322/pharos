// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/pattern.hpp (sim_world). MDL-RAD-PATTERN-v1 (CH06 6.4): axis factors (EQ-06-015, EQ-06-026), the
// axis voltage pattern (EQ-06-016 - EQ-06-018), squint sum/difference factors (EQ-06-019, EQ-06-020), the channel
// patterns (EQ-06-021) with the normalisation (EQ-06-022), gain and losses (EQ-06-023), the experimental GAUSS variant
// (EQ-06-024, EQ-06-087) and the beamwidth tables (EQ-06-027) read by num::bw_table_read.

#include <array>
#include <cstdint>

#include <pharos/geo_types.hpp>

#include "world/radar/radar_params.hpp"

namespace sim::world::radar {

using BeamwidthTable = std::array<double, 601>;  // T[0..600] (rad) at x_i = i * H (6.4.5)

// The reference keys the pattern reads (6.4.2, 6.4.7 key table), at their defaults unless declared otherwise.
struct PatternParams {
  std::int64_t n_elem = kElemPerSide;         // radar.n_elem (N)
  double norm_const_lin = kPatternNormConst;  // radar.pattern.norm_const_lin (c_N)
  double squint0_deg = kSquint0Deg;           // radar.pattern.squint0_deg (theta_sq0)
};
[[nodiscard]] PatternParams pattern_params(const RadarReference& ref) noexcept;

struct AxisSumDiff {
  double s;  // S_a
  double d;  // D_a
};

// kappa of EQ-06-017: pi/4 (BLAIR-PI, the pi correction of ADR-0007). GAUSS uses BLAIR-PI where a Blair pattern is
// needed (Sigma_bs, beamwidth tables, ADR-0063). The variant argument is not read: every pattern has this kappa.
[[nodiscard]] double pattern_kappa(PatternVariant v) noexcept;
// V(x_t, x_p) of EQ-06-016 - EQ-06-018.
[[nodiscard]] double axis_voltage(double x_t, double x_p, double kappa, const PatternParams& pp = {}) noexcept;
// (S_a, D_a) of EQ-06-019, EQ-06-020, before the EQ-06-022 normalisation.
[[nodiscard]] AxisSumDiff axis_sum_diff(double x_t, double x_p, double kappa, const PatternParams& pp = {}) noexcept;
// dV/dx_t of EQ-06-016 - EQ-06-018 (the slope of the calibrated monopulse variant BLAIR-CAL, CH06 6.8): the
// derivative of the product AF(psi_2) BR(psi_1) with d psi_2 / dx_t = (pi/2) cos x_t, d psi_1 / dx_t = kappa cos x_t.
[[nodiscard]] double axis_voltage_dxt(double x_t, double x_p, double kappa, const PatternParams& pp = {}) noexcept;
// (dS_a/dx_t, dD_a/dx_t) of EQ-06-020 at the squint of EQ-06-019, before the EQ-06-022 normalisation.
[[nodiscard]] AxisSumDiff axis_sum_diff_dxt(double x_t, double x_p, double kappa, const PatternParams& pp = {}) noexcept;

struct BeamwidthResult {
  bool ok;       // false: f(lo) > 0 > f(hi) does not hold for one side (E-NUM)
  bool numbound; // num.bisect.max_iter was reached on one side (W-NUMBOUND)
  double width;  // delta_+ + delta_- (rad)
};
// theta^a_1w (power = 2) or theta^a_2w (power = 4) of EQ-06-027 at pointing factor x_p, by the 6.4.5 bisection rule.
[[nodiscard]] BeamwidthResult beamwidth_rad(double x_p, double kappa, int power, const PatternParams& pp = {});
// The 601-node table of 6.4.5. Raises E-NUM (RunAbort{NUM}, rule RAD_BW_BRACKET) at time t_us if a root is not
// bracketed.
[[nodiscard]] BeamwidthTable build_beamwidth_table(double kappa, int power, Time t_us, const PatternParams& pp = {});

struct AxisPoint {  // axis factors of one direction: bearing axis x^b and elevation axis x^e
  double b;
  double e;
};

struct PatternValue {
  double sigma;     // Sigma (normalised by radar.pattern.norm)
  double delta_e;   // Delta_e
  double delta_b;   // Delta_b
  double sigma_bs;  // Sigma at x_t = x_p for this pointing (BLAIR-PI for GAUSS), same normalisation
  double q;         // Q of EQ-06-087 (GAUSS); 0 for BLAIR-PI
};

class AntennaPattern {
 public:
  // Builds the run's one-way and two-way beamwidth tables at run start (t_us for the E-NUM record). The face tilt e_b
  // is site.tilt_rad (CH04 Site); the site basis is needed for UV-EXACT only.
  AntennaPattern(PatternVariant v, AngleArg arg, PatternNorm norm, const geo::Site& site, Time t_us = 0,
                 const PatternParams& pp = {});
  // The pattern of (v, arg, norm, site, pp) with the two beamwidth tables copied from `tables` instead of built: the
  // tables are built from kappa, N, c_N and theta_sq0 only (6.4.5; the variant, the norm and the site do not enter);
  // everything that depends on the variant, the norm or the site (face tilt, face basis) is computed for the given
  // arguments. E-RES INTERNAL at t_us when tables was built with another kappa, N, c_N or theta_sq0.
  AntennaPattern(const AntennaPattern& tables, PatternVariant v, AngleArg arg, PatternNorm norm, const geo::Site& site,
                 Time t_us = 0, const PatternParams& pp = {});

  // EQ-06-015 (BE-SEPARABLE: x^b = B, x^e = E - e_b) or EQ-06-026 (UV-EXACT: asin u, asin v).
  [[nodiscard]] AxisPoint axis_args(double b_rad, double e_rad) const;
  // EQ-06-016 - EQ-06-024 for target factors t and pointing factors p.
  [[nodiscard]] PatternValue eval(const AxisPoint& t, const AxisPoint& p) const;
  // L_p (dB): EQ-06-023 log form for BLAIR-PI, EQ-06-087 for GAUSS (pointing_loss_db of 6.4.6).
  [[nodiscard]] double pointing_loss_db(const PatternValue& pv) const;
  // G_sc = 40 log10(Sigma_bs / Sigma_0) (EQ-06-023).
  [[nodiscard]] double scan_gain_db(const PatternValue& pv) const;

  [[nodiscard]] const BeamwidthTable& one_way() const noexcept { return t1_; }  // theta_1w (BLAIR-PI)
  [[nodiscard]] const BeamwidthTable& two_way() const noexcept { return t2_; }  // theta_2w
  [[nodiscard]] double s0() const noexcept { return s0_; }        // S_a(0, 0) unnormalised (TV-RAD-007: 1.0072858429)
  [[nodiscard]] double sigma0() const noexcept { return sigma0_; }  // Sigma_0 after normalisation
  [[nodiscard]] PatternVariant variant() const noexcept { return v_; }
  [[nodiscard]] AngleArg angle_arg() const noexcept { return arg_; }
  [[nodiscard]] PatternNorm norm() const noexcept { return norm_; }
  [[nodiscard]] const PatternParams& params() const noexcept { return pp_; }
  [[nodiscard]] double tilt_rad() const noexcept { return site_.tilt_rad; }
  [[nodiscard]] const geo::Site& site() const noexcept { return site_; }

 private:
  struct Tables {
    BeamwidthTable one_way;
    BeamwidthTable two_way;
  };
  [[nodiscard]] static Tables build_tables(double kappa, Time t_us, const PatternParams& pp);  // one-way, then two-way
  AntennaPattern(PatternVariant v, AngleArg arg, PatternNorm norm, const geo::Site& site, const PatternParams& pp,
                 const Tables& tables);
  [[nodiscard]] AxisSumDiff norm_sd(double x_t, double x_p) const noexcept;

  PatternVariant v_;
  AngleArg arg_;
  PatternNorm norm_;
  geo::Site site_;
  PatternParams pp_;
  double kappa_;   // pi/4
  double s0_;      // S_a(0, 0)
  double scale_;   // 1 (PUBLISHED) or S0 (UNIT-BORESIGHT)
  double sigma0_;  // (S0 / scale)^2
  BeamwidthTable t1_;
  BeamwidthTable t2_;
};

}  // namespace sim::world::radar
