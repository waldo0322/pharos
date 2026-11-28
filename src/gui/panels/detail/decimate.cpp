// SPDX-License-Identifier: MIT
#include "gui/panels/detail/decimate.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace sim::gui::detail {

std::size_t cut_index(const std::deque<Point>& pts, Time t_cut) noexcept {
  const auto it = std::upper_bound(pts.begin(), pts.end(), t_cut, [](Time t, const Point& p) { return t < p.t_us; });
  return static_cast<std::size_t>(it - pts.begin());
}

std::size_t lower_index(const std::deque<Point>& pts, std::size_t end, double t_us) noexcept {
  const auto last = pts.begin() + static_cast<std::ptrdiff_t>(std::min(end, pts.size()));
  const auto it = std::lower_bound(pts.begin(), last, t_us,
                                   [](const Point& p, double t) { return static_cast<double>(p.t_us) < t; });
  return static_cast<std::size_t>(it - pts.begin());
}

void decimate(const std::deque<Point>& pts, std::size_t end, double t_lo_us, double t_hi_us, int n_px, int mode,
              std::vector<std::size_t>& out) {
  out.clear();
  end = std::min(end, pts.size());
  if (end == 0) return;
  if (n_px < 1) n_px = 1;
  if (!(t_hi_us > t_lo_us)) t_hi_us = t_lo_us + 1.0;
  const std::size_t i0 = lower_index(pts, end, t_lo_us);
  // first index with t > t_hi
  const auto last = pts.begin() + static_cast<std::ptrdiff_t>(end);
  const std::size_t i1 = static_cast<std::size_t>(
      std::upper_bound(pts.begin() + static_cast<std::ptrdiff_t>(i0), last, t_hi_us,
                       [](double t, const Point& p) { return t < static_cast<double>(p.t_us); }) -
      pts.begin());
  if (i0 > 0) out.push_back(i0 - 1);

  const double span = t_hi_us - t_lo_us;
  const double cols = static_cast<double>(n_px);
  const auto column = [&](std::size_t i) {
    const double c = std::floor((static_cast<double>(pts[i].t_us) - t_lo_us) * cols / span);
    return static_cast<int>(std::clamp(c, 0.0, static_cast<double>(n_px - 1)));
  };
  std::size_t first = i0, lo = i0, hi = i0, prev = i0;
  int col = i0 < i1 ? column(i0) : 0;
  const auto flush = [&]() {
    std::array<std::size_t, 4> keep{};
    std::size_t n = 0;
    if (mode >= 2) {
      keep = {first, lo, hi, prev};
      n = 4;
    } else {
      keep = {lo, hi, 0, 0};
      n = 2;
    }
    std::sort(keep.begin(), keep.begin() + static_cast<std::ptrdiff_t>(n));
    for (std::size_t k = 0; k < n; ++k) {
      if (k > 0 && keep[k] == keep[k - 1]) continue;
      out.push_back(keep[k]);
    }
  };
  for (std::size_t i = i0; i < i1; ++i) {
    const int c = column(i);
    if (c != col) {
      flush();
      col = c;
      first = lo = hi = i;
    }
    if (pts[i].y < pts[lo].y) lo = i;
    if (pts[i].y > pts[hi].y) hi = i;
    prev = i;
  }
  if (i0 < i1) flush();
  if (i1 < end) out.push_back(i1);
}

std::optional<Extent> extent(const std::deque<Point>& pts, std::size_t end) noexcept {
  end = std::min(end, pts.size());
  if (end == 0) return std::nullopt;
  return Extent{pts.front().t_us, pts[end - 1].t_us};
}

std::optional<Nearest> nearest_point(const std::deque<Point>& pts, std::size_t end, double mouse_t_us, double mouse_y,
                                     const PixelMap& map, double max_dx_px) noexcept {
  end = std::min(end, pts.size());
  const double t_span = map.t_hi_us - map.t_lo_us;
  const double y_span = map.y_hi - map.y_lo;
  if (end == 0 || !(t_span > 0.0) || !(y_span > 0.0)) return std::nullopt;
  const double sx = map.width_px / t_span;   // pixels per us
  const double sy = map.height_px / y_span;  // pixels per y unit
  const double dt = max_dx_px / sx;
  std::optional<Nearest> best;
  for (std::size_t i = lower_index(pts, end, mouse_t_us - dt); i < end; ++i) {
    const double dx = (static_cast<double>(pts[i].t_us) - mouse_t_us) * sx;
    if (dx > max_dx_px) break;
    const double dy = (pts[i].y - mouse_y) * sy;
    const double d2 = dx * dx + dy * dy;
    if (!std::isfinite(d2)) continue;
    if (!best || d2 < best->dist2_px) best = Nearest{i, d2};
  }
  return best;
}

}  // namespace sim::gui::detail
