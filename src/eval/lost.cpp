// SPDX-License-Identifier: MIT
// src/eval/lost.cpp (sim_eval). MDL-EVL-LOST-v1 (CH11 11.4), the pointing error of EQ-11-020 and the look cell of
// metric 88 (CH11 11.10.10).

#include "eval/lost.hpp"

#include <algorithm>
#include <cmath>

#include <pharos/geo.hpp>

#include "core/records/codes.hpp"

namespace sim::eval {

double slant_range(const Vec<3>& p_enu) noexcept {   // the expression of CH04 EQ-04-009
  const double s2 = p_enu.v[0] * p_enu.v[0] + p_enu.v[1] * p_enu.v[1];
  return std::sqrt(s2 + p_enu.v[2] * p_enu.v[2]);
}

bool near_site(const Vec<3>& p_enu) noexcept { return !(slant_range(p_enu) >= 1.0); }   // the test of EQ-04-009

BeamwidthLaw::BeamwidthLaw(BwSource source, double theta_t_deg, Time t_us)
    : source_(source),
      theta_t_rad_(geo::deg_to_rad(theta_t_deg)),
      model_(world::radar::build_beamwidth_table(world::radar::pattern_kappa(world::radar::PatternVariant::BLAIR_PI),
                                                 4, t_us)),
      one_way_(world::radar::build_beamwidth_table(world::radar::pattern_kappa(world::radar::PatternVariant::BLAIR_PI),
                                                   2, t_us)) {}

double BeamwidthLaw::width(double x_rad, bool* clamped) const {
  const double a = std::fabs(x_rad);
  if (clamped != nullptr) *clamped = a > kBwArgMaxRad;
  if (source_ == BwSource::MODEL) return num::bw_table_read(model_, a);
  return theta_t_rad_ / std::cos(std::min(a, kBwArgMaxRad));
}

double BeamwidthLaw::model_width(double x_rad) const { return num::bw_table_read(model_, x_rad); }

double BeamwidthLaw::one_way_width(double x_rad) const { return num::bw_table_read(one_way_, x_rad); }

AngleErrors angle_errors(const geo::Site& site, const Vec<3>& truth_enu, const Vec<3>& est_enu,
                         const BeamwidthLaw& law) {
  AngleErrors e{};
  const geo::Rbe t = geo::enu_to_rbe(site, truth_enu);
  const double r_hat = slant_range(est_enu);
  if (!(r_hat >= 1.0)) {                    // EQ-11-013: the estimate's direction is undefined
    e.r_min = true;
    e.dr_m = t.range_m - r_hat;
    return e;
  }
  const geo::Rbe h = geo::enu_to_rbe(site, est_enu);
  const geo::OffAxis off = geo::off_axis(site, t.b_rad, t.e_rad, h.b_rad, h.e_rad);
  e.dr_m = t.range_m - h.range_m;
  e.db_rad = off.d_b_rad;
  e.de_rad = off.d_e_rad;
  e.gamma_rad = geo::off_boresight_rad(geo::dir_enu(site, t.b_rad, t.e_rad), geo::dir_enu(site, h.b_rad, h.e_rad));
  bool cb = false;
  bool ce = false;
  e.thb_rad = law.width(h.b_rad, &cb);                      // x_hat_b = b_hat
  e.the_rad = law.width(h.e_rad - site.tilt_rad, &ce);      // x_hat_e = e_hat - e_b
  e.clamped = cb || ce;
  return e;
}

LostResult classify(const AngleErrors& e, const LostParams& p) {
  LostResult r{};
  r.err = e;
  const double adr = std::fabs(e.dr_m);
  const bool range_lost = adr > p.range_crit_m;
  if (e.r_min) {                            // EQ-11-013: range term only, V false
    r.lost = range_lost;
    r.axes = range_lost ? core::records::kAxisR : std::uint8_t{0};
    r.visible = false;
    r.dn = adr / p.range_crit_m;
    return r;
  }
  const double adb = std::fabs(e.db_rad);
  const double ade = std::fabs(e.de_rad);
  std::uint8_t axes = 0;
  if (p.variant == LostVariant::AXIS) {     // EQ-11-011
    if (adb > e.thb_rad) axes |= core::records::kAxisB;
    if (ade > e.the_rad) axes |= core::records::kAxisE;
    if (range_lost) axes |= core::records::kAxisR;
    r.dn = std::max(std::max(adb / e.thb_rad, ade / e.the_rad), adr / p.range_crit_m);
  } else {                                  // EQ-11-012
    const double th = std::min(e.thb_rad, e.the_rad);
    if (e.gamma_rad > th) axes |= core::records::kAxisA;
    if (range_lost) axes |= core::records::kAxisR;
    r.dn = std::max(e.gamma_rad / th, adr / p.range_crit_m);
  }
  r.axes = axes;
  r.lost = axes != 0;
  r.visible = adr <= p.vis_range_m && adb <= p.vis_bw_frac * e.thb_rad && ade <= p.vis_bw_frac * e.the_rad;
  return r;
}

LostParams lost_params(const EvaluatorConfig& c) noexcept {
  return LostParams{c.lost, c.range_gates * c.gate_len_m, c.vis_range_m, c.vis_bw_frac};
}

PointingError pointing_error(const geo::Site& site, const Vec<3>& truth_enu, double r_hat_m, double b_hat_rad,
                             double e_hat_rad, const BeamwidthLaw& law, const world::radar::AntennaPattern& pattern) {
  PointingError p{};
  const geo::Rbe t = geo::enu_to_rbe(site, truth_enu);
  p.truth_r_m = t.range_m;
  p.truth_b_rad = t.b_rad;
  p.truth_e_rad = t.e_rad;
  p.eps_r_m = r_hat_m - t.range_m;
  p.eps_b_rad = geo::wrap_pi(b_hat_rad - t.b_rad);
  p.eps_e_rad = e_hat_rad - t.e_rad;
  const double gamma =
      geo::off_boresight_rad(geo::dir_enu(site, t.b_rad, t.e_rad), geo::dir_enu(site, b_hat_rad, e_hat_rad));
  p.eps_x_m = t.range_m * gamma;
  bool cb = false;
  bool ce = false;
  const double thb = law.width(b_hat_rad, &cb);
  const double the = law.width(e_hat_rad - site.tilt_rad, &ce);
  p.clamped = cb || ce;
  p.nu_b = p.eps_b_rad / thb;
  p.nu_e = p.eps_e_rad / the;
  p.nu = std::max(std::fabs(p.nu_b), std::fabs(p.nu_e));
  const world::radar::PatternValue pv =
      pattern.eval(pattern.axis_args(t.b_rad, t.e_rad), pattern.axis_args(b_hat_rad, e_hat_rad));
  p.ploss_db = pattern.pointing_loss_db(pv);
  return p;
}

bool low_elevation(double e_rad, double tilt_rad, const BeamwidthLaw& law) {
  return e_rad < law.model_width(e_rad - tilt_rad);
}

LookCell look_cell(const geo::Site& site, double r_hat_m, double b_hat_rad, double e_hat_rad, double gate_half_m,
                   const BeamwidthLaw& law) {
  return LookCell{r_hat_m, b_hat_rad, e_hat_rad, gate_half_m, 0.5 * law.one_way_width(b_hat_rad),
                  0.5 * law.one_way_width(e_hat_rad - site.tilt_rad)};
}

bool in_look_cell(const geo::Site& site, const Vec<3>& truth_enu, const LookCell& cell) {
  const geo::Rbe t = geo::enu_to_rbe(site, truth_enu);
  const geo::OffAxis off = geo::off_axis(site, t.b_rad, t.e_rad, cell.b_hat_rad, cell.e_hat_rad);
  return std::fabs(t.range_m - cell.r_hat_m) <= cell.gate_half_m && std::fabs(off.d_b_rad) <= cell.half_b_rad &&
         std::fabs(off.d_e_rad) <= cell.half_e_rad;
}

}  // namespace sim::eval
