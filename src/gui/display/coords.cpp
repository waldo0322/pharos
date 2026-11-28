// SPDX-License-Identifier: MIT
#include "gui/display/coords.hpp"

#include <algorithm>
#include <cmath>

#include <pharos/geo.hpp>

#include "core/geo/errors.hpp"
#include "core/num/bw_table.hpp"

namespace sim::gui::display {

namespace {

// enu_to_rbe (EQ-04-009) reads alpha_f from the site and nothing else; the GUI has only alpha_f (RunStatic::radar).
geo::Site face_site(double alpha_f_rad) noexcept {
  geo::Site s{};
  s.face_az_rad = alpha_f_rad;
  return s;
}

}  // namespace

std::optional<geo::Rbe> rbe_of(const Vec<3>& p_enu_m, double alpha_f_rad) noexcept {
  try {
    return geo::enu_to_rbe(face_site(alpha_f_rad), p_enu_m);
  } catch (const geo::DomainError&) {
    return std::nullopt;
  }
}

std::optional<Vec2d> ppi_plane(const Vec<3>& p_enu_m, PpiRangeAxis axis, double alpha_f_rad) noexcept {
  if (axis == PpiRangeAxis::GROUND) {
    if (!std::isfinite(p_enu_m.v[0]) || !std::isfinite(p_enu_m.v[1])) return std::nullopt;
    return Vec2d{p_enu_m.v[0], p_enu_m.v[1]};
  }
  const std::optional<geo::Rbe> rbe = rbe_of(p_enu_m, alpha_f_rad);
  if (!rbe) return std::nullopt;
  return ppi_polar(rbe->range_m, rbe->b_rad + alpha_f_rad);
}

Vec2d ppi_polar(double rho_m, double alpha_rad) noexcept {
  return Vec2d{rho_m * std::sin(alpha_rad), rho_m * std::cos(alpha_rad)};
}

Vec2d to_screen(const PpiView& v, Vec2d p) noexcept {
  return Vec2d{v.cx_px + v.kappa_px_per_m * (p.x - v.xc_m), v.cy_px - v.kappa_px_per_m * (p.y - v.yc_m)};
}

Vec2d from_screen(const PpiView& v, Vec2d s) noexcept {
  return Vec2d{v.xc_m + (s.x - v.cx_px) / v.kappa_px_per_m, v.yc_m - (s.y - v.cy_px) / v.kappa_px_per_m};
}

Vec2d bscope_point(const geo::Rbe& rbe) noexcept { return Vec2d{geo::rad_to_deg(rbe.b_rad), rbe.range_m / 1000.0}; }

Vec2d cscope_point(const geo::Rbe& rbe) noexcept {
  return Vec2d{geo::rad_to_deg(rbe.b_rad), geo::rad_to_deg(rbe.e_rad)};
}

bool BeamwidthTables::assign(const RadarStatic& r) {
  ok_ = false;
  if (r.bw_two_way_b.size() != b_.size() || r.bw_two_way_e.size() != e_.size()) return false;
  std::copy(r.bw_two_way_b.begin(), r.bw_two_way_b.end(), b_.begin());
  std::copy(r.bw_two_way_e.begin(), r.bw_two_way_e.end(), e_.begin());
  ok_ = true;
  return true;
}

void BeamwidthTables::assign(const Table& two_way_b, const Table& two_way_e) noexcept {
  b_ = two_way_b;
  e_ = two_way_e;
  ok_ = true;
}

double BeamwidthTables::two_way_b(double x_p) const noexcept { return num::bw_table_read(b_, x_p); }
double BeamwidthTables::two_way_e(double x_p) const noexcept { return num::bw_table_read(e_, x_p); }

WedgeGeometry wedge_geometry(double r_hat_m, double b_hat_rad, double e_hat_rad, double gate_half_m,
                             const BeamwidthTables& bw, double alpha_f_rad, PpiRangeAxis axis) noexcept {
  WedgeGeometry w;
  w.width_rad = bw.two_way_b(b_hat_rad);
  const double half = 0.5 * w.width_rad;
  const double alpha = b_hat_rad + alpha_f_rad;
  w.alpha_lo_rad = alpha - half;
  w.alpha_hi_rad = alpha + half;
  w.b_lo_rad = b_hat_rad - half;
  w.b_hi_rad = b_hat_rad + half;
  w.gate_lo_m = r_hat_m - gate_half_m;
  w.gate_hi_m = r_hat_m + gate_half_m;
  if (axis == PpiRangeAxis::GROUND) {
    const double c = std::cos(e_hat_rad);
    w.gate_lo_m *= c;
    w.gate_hi_m *= c;
  }
  return w;
}

Footprint beam_footprint(double b_hat_rad, double e_hat_rad, double e_b_rad, const BeamwidthTables& bw) noexcept {
  Footprint f;
  f.centre_deg = Vec2d{geo::rad_to_deg(b_hat_rad), geo::rad_to_deg(e_hat_rad)};
  f.semi_b_deg = geo::rad_to_deg(0.5 * bw.two_way_b(b_hat_rad));
  f.semi_e_deg = geo::rad_to_deg(0.5 * bw.two_way_e(e_hat_rad - e_b_rad));
  return f;
}

WedgeAlpha wedge_alpha(std::int64_t i, std::int64_t n_w) noexcept {
  if (n_w <= 0 || i < 0 || i >= n_w) return {};
  const double frac = static_cast<double>(i) / static_cast<double>(n_w);
  return WedgeAlpha{0.25 * (1.0 - frac), 1.0 - frac};
}

}  // namespace sim::gui::display
