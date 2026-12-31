// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/lost.hpp (sim_eval). MDL-EVL-LOST-v1 (CH11 11.4): per-axis errors and the estimate's broadside angles
// (EQ-11-009), the beamwidth laws MODEL and TEXT (EQ-11-010), the F1 tests AXIS and ANGULAR (EQ-11-011, EQ-11-012),
// the normalised distance (EQ-11-013), the visibility condition V (EQ-11-014), the pointing error of EQ-11-020, the
// low-elevation test of EQ-11-056 and the range gate and one-way beam of a look (CH11 11.10.10 metric 88). Pure
// functions; nothing here raises E-NUM (CH11 11.4 domain).

#include <array>
#include <cstdint>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "core/num/bw_table.hpp"
#include "eval/eval_config.hpp"
#include "world/radar/pattern.hpp"

namespace sim::eval {

// evaluation.lost.bw_arg_max_deg = 60 deg (CH11 11.4 internal constants): the broadside argument of EQ-11-010 is
// clamped at the end of the CH06 6.4.5 table, X60 = deg_to_rad(60.0).
inline constexpr double kBwArgMaxRad = num::kBwTableX60;

// EQ-11-010. MODEL reads the two-way table of CH06 EQ-06-027 built with the BLAIR-PI pattern whatever the run's
// pattern variant is (ADR-1105); TEXT (experimental) is theta_T / cos x. Both clamp the argument at kBwArgMaxRad.
class BeamwidthLaw {
 public:
  // Builds the BLAIR-PI two-way and one-way tables (CH06 6.4.5). t_us is the time of an E-NUM record if a root is not
  // bracketed.
  BeamwidthLaw(BwSource source, double theta_t_deg, Time t_us = 0);

  // Theta(min(|x|, 60 deg)) of EQ-11-010; *clamped (if given) is set when |x| > 60 deg (W-EVLBWCLAMP).
  [[nodiscard]] double width(double x_rad, bool* clamped = nullptr) const;
  // The MODEL two-way beamwidth theta_2w(min(|x|, 60 deg)) whatever the source (EQ-11-056).
  [[nodiscard]] double model_width(double x_rad) const;
  // The BLAIR-PI one-way beamwidth theta_1w(min(|x|, 60 deg)) of CH06 EQ-06-027 whatever the source (metric 88).
  [[nodiscard]] double one_way_width(double x_rad) const;
  [[nodiscard]] const world::radar::BeamwidthTable& model_table() const noexcept { return model_; }

 private:
  BwSource source_;
  double theta_t_rad_;
  world::radar::BeamwidthTable model_;
  world::radar::BeamwidthTable one_way_;
};

// EQ-11-009 and EQ-11-010 for one (truth, estimate) pair. When the estimate lies within 1 m of the site (r_hat < 1 m,
// EQ-11-013) only the range terms are computed and the angle fields are 0.0.
struct AngleErrors {
  bool r_min;          // estimate within 1 m of the site (W-EVLRMIN)
  bool clamped;        // a broadside argument exceeded 60 deg (W-EVLBWCLAMP)
  double dr_m;         // r - r_hat
  double db_rad;       // wrap(B - b_hat)
  double de_rad;       // E - e_hat
  double gamma_rad;    // angle between truth and estimate directions
  double thb_rad;      // theta^B at x_hat_b = b_hat
  double the_rad;      // theta^E at x_hat_e = e_hat - e_b
};

struct LostParams {
  LostVariant variant = LostVariant::AXIS;
  double range_crit_m = 2362.5;   // rho_g G_r
  double vis_range_m = 775.0;     // h_V
  double vis_bw_frac = 0.5;       // f_V
};

struct LostResult {
  AngleErrors err;
  bool lost;              // L_i(t): EQ-11-011 (AXIS) or EQ-11-012 (ANGULAR), strict comparisons
  std::uint8_t axes;      // records::kAxisB | kAxisE | kAxisR (AXIS) or kAxisA | kAxisR (ANGULAR)
  bool visible;           // V_i(t), EQ-11-014 (per-axis form in both variants); false when r_min
  double dn;              // d_N, EQ-11-013
};

// Slant range of CH04 EQ-04-009 with the bits of geo::enu_to_rbe. Defined for every position, also within 1 m of the
// site, where geo raises GEO_R_MIN.
[[nodiscard]] double slant_range(const Vec<3>& p_enu) noexcept;

// True when p lies within 1 m of the site (slant range of CH04 EQ-04-009 below geo.num.r_min_m), where the truth
// direction is undefined and geo raises GEO_R_MIN.
[[nodiscard]] bool near_site(const Vec<3>& p_enu) noexcept;

// truth_enu must lie at 1 m or more from the site: the judgement layer checks coverage first (CH11 11.4 domain), the
// other callers test near_site first.
[[nodiscard]] AngleErrors angle_errors(const geo::Site& site, const Vec<3>& truth_enu, const Vec<3>& est_enu,
                                       const BeamwidthLaw& law);
[[nodiscard]] LostResult classify(const AngleErrors& e, const LostParams& p);
[[nodiscard]] LostParams lost_params(const EvaluatorConfig& c) noexcept;

// EQ-11-020: pointing error of a look whose first dwell was commanded to aim (r_hat, b_hat, e_hat) at t_s, against the
// truth at t_s. Signs are command minus truth; widths at the command direction's broadside angles. truth_enu must not
// be near_site.
struct PointingError {
  bool clamped;
  double truth_r_m, truth_b_rad, truth_e_rad;
  double eps_r_m, eps_b_rad, eps_e_rad, eps_x_m;
  double nu_b, nu_e, nu;
  double ploss_db;        // L_p of the run's pattern (CH06 6.4.6 pointing_loss_db)
};
[[nodiscard]] PointingError pointing_error(const geo::Site& site, const Vec<3>& truth_enu, double r_hat_m,
                                           double b_hat_rad, double e_hat_rad, const BeamwidthLaw& law,
                                           const world::radar::AntennaPattern& pattern);

// EQ-11-056: E_i(t) < theta_2w(min(|E_i(t) - e_b|, 60 deg)) with the MODEL table.
[[nodiscard]] bool low_elevation(double e_rad, double tilt_rad, const BeamwidthLaw& law);

// CH11 11.10.10 metric 88: the range gate and the one-way beam of a look whose first dwell is commanded to
// (r_hat, b_hat, e_hat). The half widths are theta^B_1w / 2 and theta^E_1w / 2 at the command's broadside angles
// b_hat and e_hat - e_b, each clamped to 60 deg; gate_half_m is h_V (EQ-11-014).
struct LookCell {
  double r_hat_m, b_hat_rad, e_hat_rad;
  double gate_half_m;
  double half_b_rad, half_e_rad;
};
[[nodiscard]] LookCell look_cell(const geo::Site& site, double r_hat_m, double b_hat_rad, double e_hat_rad,
                                 double gate_half_m, const BeamwidthLaw& law);
// |r - r_hat| <= h_V, |wrap(B - b_hat)| <= theta^B_1w / 2 and |E - e_hat| <= theta^E_1w / 2 for the truth position
// (r, B, E) of EQ-11-009. truth_enu must not be near_site (a covered target is not, CH04 4.5.3).
[[nodiscard]] bool in_look_cell(const geo::Site& site, const Vec<3>& truth_enu, const LookCell& cell);

}  // namespace sim::eval
