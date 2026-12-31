// SPDX-License-Identifier: MIT
#include "gui/panels/geo/view.hpp"

#include <algorithm>
#include <cmath>

#include <pharos/geo.hpp>

#include "core/constants.hpp"

namespace sim::gui::geoview {

namespace {

constexpr int kFitArcSamples = 128;
constexpr double kDefaultRangeM = 150000.0;

double clamp_kappa(double k) noexcept {
  if (!std::isfinite(k)) return kMinKappa;
  return std::clamp(k, kMinKappa, kMaxKappa);
}

}  // namespace

display::PpiView ppi_view(const PpiCamera& cam, const Canvas& c) noexcept {
  const Vec2d o = c.centre();
  return display::PpiView{o.x, o.y, cam.xc_m, cam.yc_m, cam.kappa};
}

PpiCamera fit_camera(const Canvas& c, double alpha_f_rad, double b_max_rad, double max_range_m) noexcept {
  const double r = max_range_m > 0.0 && std::isfinite(max_range_m) ? max_range_m : kDefaultRangeM;
  const double half = std::clamp(std::isfinite(b_max_rad) ? b_max_rad : 0.0, 0.0, constants::PI);
  double x_lo = 0.0, x_hi = 0.0, y_lo = 0.0, y_hi = 0.0;  // the origin is part of the sector
  for (int i = 0; i <= kFitArcSamples; ++i) {
    const double a = alpha_f_rad - half + 2.0 * half * static_cast<double>(i) / kFitArcSamples;
    const Vec2d p = display::ppi_polar(r, a);
    x_lo = std::min(x_lo, p.x);
    x_hi = std::max(x_hi, p.x);
    y_lo = std::min(y_lo, p.y);
    y_hi = std::max(y_hi, p.y);
  }
  // The arc's extreme points at the four compass directions inside the sector.
  for (int k = -4; k <= 8; ++k) {  // multiples of 90 deg in [-2 pi, 4 pi]
    const double a = 0.5 * constants::PI * k;
    if (std::fabs(a - alpha_f_rad) > half) continue;
    const Vec2d p = display::ppi_polar(r, a);
    x_lo = std::min(x_lo, p.x);
    x_hi = std::max(x_hi, p.x);
    y_lo = std::min(y_lo, p.y);
    y_hi = std::max(y_hi, p.y);
  }
  const double bw = std::max(x_hi - x_lo, 1e-3 * r);
  const double bh = std::max(y_hi - y_lo, 1e-3 * r);
  PpiCamera cam;
  cam.xc_m = 0.5 * (x_lo + x_hi);
  cam.yc_m = 0.5 * (y_lo + y_hi);
  cam.kappa = clamp_kappa(kFitMargin * std::min(c.w / bw, c.h / bh));
  return cam;
}

PpiCamera zoom_camera(const PpiCamera& cam, const Canvas& c, Vec2d at_px, double factor) noexcept {
  if (!(factor > 0.0) || !std::isfinite(factor)) return cam;
  const display::PpiView v = ppi_view(cam, c);
  const Vec2d p = display::from_screen(v, at_px);  // stays under the cursor
  PpiCamera out = cam;
  out.kappa = clamp_kappa(cam.kappa * factor);
  const Vec2d o = c.centre();
  out.xc_m = p.x - (at_px.x - o.x) / out.kappa;
  out.yc_m = p.y + (at_px.y - o.y) / out.kappa;
  return out;
}

PpiCamera pan_camera(const PpiCamera& cam, Vec2d delta_px) noexcept {
  PpiCamera out = cam;
  out.xc_m -= delta_px.x / cam.kappa;
  out.yc_m += delta_px.y / cam.kappa;
  return out;
}

PpiCamera centre_camera(const PpiCamera& cam, Vec2d p_m) noexcept {
  PpiCamera out = cam;
  out.xc_m = p_m.x;
  out.yc_m = p_m.y;
  return out;
}

double farthest_radius_m(const PpiCamera& cam, const Canvas& c) noexcept {
  const display::PpiView v = ppi_view(cam, c);
  double r = 0.0;
  for (int i = 0; i < 4; ++i) {
    const Vec2d px{c.x0 + ((i & 1) != 0 ? c.w : 0.0), c.y0 + ((i & 2) != 0 ? c.h : 0.0)};
    const Vec2d p = display::from_screen(v, px);
    r = std::max(r, std::hypot(p.x, p.y));
  }
  return r;
}

std::vector<double> ring_radii(const PpiCamera& cam, const Canvas& c, double step_m, double min_px) {
  std::vector<double> out;
  if (!(step_m > 0.0) || !std::isfinite(step_m)) return out;
  const double spacing_px = step_m * cam.kappa;
  const double every = spacing_px >= min_px ? 1.0 : std::ceil(min_px / spacing_px);
  if (!std::isfinite(every)) return out;
  const double r_max = farthest_radius_m(cam, c);
  for (double k = every; out.size() < kMaxRings; k += every) {
    const double rho = k * step_m;
    if (rho > r_max) break;
    out.push_back(rho);
  }
  return out;
}

MapRanges map_ranges(const RunStatic& rs, const GuiParams& g) noexcept {
  const bool beyond_short = rs.target_range_max_m > rs.radar.r_max_m;
  const bool beyond_map = rs.target_range_max_m > g.ppi_max_range_m;
  const bool default_map = g.ppi_max_range_m == GuiParams{}.ppi_max_range_m;
  MapRanges m;
  m.window_m = beyond_short ? std::max(rs.radar.r_max_m, rs.radar.r_max_long_m) : rs.radar.r_max_m;
  m.fit_m = std::max(beyond_map ? m.window_m : rs.radar.r_max_m, g.ppi_max_range_m);
  m.beam_m = default_map && beyond_map ? m.fit_m : g.ppi_max_range_m;
  return m;
}

AxisLimits scope_home(GeoScreen s, const RunStatic& rs, const GuiParams& g) noexcept {
  const double b = sim::geo::rad_to_deg(rs.radar.b_max_rad);
  AxisLimits l;
  l.x0 = -b;
  l.x1 = b;
  if (s == GeoScreen::C_SCOPE) {
    const double eb = sim::geo::rad_to_deg(rs.radar.e_b_rad);
    const double em = sim::geo::rad_to_deg(rs.radar.e_max_rad);
    l.y0 = eb - em;
    l.y1 = eb + em;
  } else {
    l.y0 = 0.0;
    l.y1 = map_ranges(rs, g).beam_m / 1000.0;
  }
  if (!(l.x1 > l.x0)) {  // a run without field-of-view values: the CH04 default B_max = 60 deg
    l.x0 = -60.0;
    l.x1 = 60.0;
  }
  if (!(l.y1 > l.y0)) {
    l.y0 = s == GeoScreen::C_SCOPE ? -45.0 : 0.0;
    l.y1 = s == GeoScreen::C_SCOPE ? 75.0 : kDefaultRangeM / 1000.0;
  }
  return l;
}

AxisLimits centre_limits(const AxisLimits& l, Vec2d p) noexcept {
  const double hx = 0.5 * (l.x1 - l.x0);
  const double hy = 0.5 * (l.y1 - l.y0);
  return AxisLimits{p.x - hx, p.x + hx, p.y - hy, p.y + hy};
}

}  // namespace sim::gui::geoview
