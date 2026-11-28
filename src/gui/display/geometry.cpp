// SPDX-License-Identifier: MIT
#include "gui/display/geometry.hpp"

#include <algorithm>
#include <cmath>

#include "gui/display/symbol_style.hpp"

namespace sim::gui::display {

namespace {

bool good_rect(Vec2d min, Vec2d max) noexcept {
  return std::isfinite(min.x) && std::isfinite(min.y) && std::isfinite(max.x) && std::isfinite(max.y) &&
         max.x > min.x && max.y > min.y;
}

// Lines x + s y = c (s = +1 FORWARD, -1 BACK) clipped to the rectangle.
void add_family(std::vector<Segment>& out, Vec2d min, Vec2d max, double s, double spacing) {
  // c = x + s y ranges over the rectangle corners.
  const double c_lo = s > 0 ? min.x + min.y : min.x - max.y;
  const double c_hi = s > 0 ? max.x + max.y : max.x - min.y;
  const double k0 = std::ceil(c_lo / spacing);
  const double k1 = std::floor(c_hi / spacing);
  if (!(k1 >= k0) || k1 - k0 > 1e5) return;
  for (double k = k0; k <= k1; k += 1.0) {
    const double c = k * spacing;
    // y = s (c - x); x such that y stays in [min.y, max.y].
    double x_lo = 0.0;
    double x_hi = 0.0;
    if (s > 0) {
      x_lo = std::max(min.x, c - max.y);
      x_hi = std::min(max.x, c - min.y);
    } else {
      x_lo = std::max(min.x, c + min.y);
      x_hi = std::min(max.x, c + max.y);
    }
    if (!(x_hi > x_lo)) continue;
    out.push_back(Segment{Vec2d{x_lo, s * (c - x_lo)}, Vec2d{x_hi, s * (c - x_hi)}});
  }
}

double dist(Vec2d a, Vec2d b) noexcept { return std::hypot(b.x - a.x, b.y - a.y); }

Vec2d lerp(Vec2d a, Vec2d b, double t) noexcept { return Vec2d{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }

}  // namespace

std::vector<Segment> hatch_segments(Vec2d min, Vec2d max, Hatch h, double spacing) {
  std::vector<Segment> out;
  if (!good_rect(min, max) || !(spacing > 0.0)) return out;
  add_family(out, min, max, h == Hatch::FORWARD ? 1.0 : -1.0, spacing);
  return out;
}

std::vector<Segment> dash_polyline(const std::vector<Vec2d>& pts, bool closed, double on, double off) {
  std::vector<Segment> out;
  if (pts.size() < 2 || !(on > 0.0) || !(off >= 0.0)) return out;
  const std::size_t n_edges = closed ? pts.size() : pts.size() - 1;
  double phase = 0.0;  // position inside the current on + off period
  bool drawing = true;
  for (std::size_t e = 0; e < n_edges && out.size() < kMaxDashes; ++e) {
    const Vec2d a = pts[e];
    const Vec2d b = pts[(e + 1) % pts.size()];
    const double len = dist(a, b);
    if (!(len > 0.0) || !std::isfinite(len)) continue;
    double pos = 0.0;
    while (pos < len && out.size() < kMaxDashes) {
      const double span = drawing ? on - phase : off - phase;
      const double end = std::min(len, pos + span);
      if (drawing && end > pos) out.push_back(Segment{lerp(a, b, pos / len), lerp(a, b, end / len)});
      phase += end - pos;
      pos = end;
      if (phase >= (drawing ? on : off)) {
        phase = 0.0;
        drawing = !drawing;
      }
    }
  }
  return out;
}

std::vector<Segment> dash_segments(Vec2d a, Vec2d b, double on, double off) {
  return dash_polyline(std::vector<Vec2d>{a, b}, false, on, off);
}

std::vector<Vec2d> dot_grid(Vec2d min, Vec2d max, double spacing) {
  std::vector<Vec2d> out;
  if (!good_rect(min, max) || !(spacing > 0.0)) return out;
  const double i0 = std::ceil(min.x / spacing - 0.5);
  const double i1 = std::floor(max.x / spacing - 0.5);
  const double j0 = std::ceil(min.y / spacing - 0.5);
  const double j1 = std::floor(max.y / spacing - 0.5);
  for (double j = j0; j <= j1; j += 1.0) {
    for (double i = i0; i <= i1; i += 1.0) {
      if (out.size() >= kMaxDots) return out;
      out.push_back(Vec2d{(i + 0.5) * spacing, (j + 0.5) * spacing});
    }
  }
  return out;
}

int arc_steps(double arc_px, double max_step_px) noexcept {
  if (!(arc_px > 0.0) || !(max_step_px > 0.0) || !std::isfinite(arc_px)) return 1;
  const double n = std::ceil(arc_px / max_step_px);
  return n < 1.0 ? 1 : (n > 512.0 ? 512 : static_cast<int>(n));
}

std::vector<Vec2d> ppi_arc(const PpiView& v, double rho_m, double alpha0_rad, double alpha1_rad, double max_step_px) {
  const int n = arc_steps(std::fabs(alpha1_rad - alpha0_rad) * rho_m * v.kappa_px_per_m, max_step_px);
  std::vector<Vec2d> out;
  out.reserve(static_cast<std::size_t>(n) + 1);
  for (int i = 0; i <= n; ++i) {
    const double a = alpha0_rad + (alpha1_rad - alpha0_rad) * (static_cast<double>(i) / static_cast<double>(n));
    out.push_back(to_screen(v, ppi_polar(rho_m, a)));
  }
  return out;
}

std::vector<Vec2d> ppi_sector(const PpiView& v, double rho_m, double alpha_lo_rad, double alpha_hi_rad,
                              double max_step_px) {
  std::vector<Vec2d> out;
  out.push_back(to_screen(v, Vec2d{0.0, 0.0}));
  const std::vector<Vec2d> arc = ppi_arc(v, rho_m, alpha_lo_rad, alpha_hi_rad, max_step_px);
  out.insert(out.end(), arc.begin(), arc.end());
  return out;
}

RingPiece ppi_ring_piece(const PpiView& v, double r_lo_m, double r_hi_m, double alpha_lo_rad, double alpha_hi_rad,
                         double max_step_px) {
  RingPiece p;
  const int n = arc_steps(std::fabs(alpha_hi_rad - alpha_lo_rad) * r_hi_m * v.kappa_px_per_m, max_step_px);
  p.inner.reserve(static_cast<std::size_t>(n) + 1);
  p.outer.reserve(static_cast<std::size_t>(n) + 1);
  for (int i = 0; i <= n; ++i) {
    const double a = alpha_lo_rad + (alpha_hi_rad - alpha_lo_rad) * (static_cast<double>(i) / static_cast<double>(n));
    p.inner.push_back(to_screen(v, ppi_polar(r_lo_m, a)));
    p.outer.push_back(to_screen(v, ppi_polar(r_hi_m, a)));
  }
  return p;
}

std::string track_label(TrackId id, TrackGlyph g, std::int32_t consecutive_misses, std::string_view end_reason) {
  std::string s = std::to_string(id);
  if (g == TrackGlyph::COASTING) {
    s += " m";
    s += std::to_string(consecutive_misses);
  } else if (g == TrackGlyph::ENDED && !end_reason.empty()) {
    s += ' ';
    s += end_reason;
  }
  return s;
}

}  // namespace sim::gui::display
