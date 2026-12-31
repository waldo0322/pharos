// SPDX-License-Identifier: MIT
// Drawing-side helpers of the TARGET-DETAIL time plots: the 13.5.2 time-series decimation, the display-time cut,
// the data extent, and the nearest point under the mouse in pixel distance (13.4.4 hover read-out). Decimation only
// thins what is drawn; read-out, copy and export use every point (13.5.2 last bullet).
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

#include <pharos/types.hpp>

#include "gui/panels/detail/track_series.hpp"

namespace sim::gui::detail {

// Number of leading points with t_us <= t_cut (the points are in time order).
std::size_t cut_index(const std::deque<Point>& pts, Time t_cut) noexcept;
// First point with t_us >= t (pts.size() if none).
std::size_t lower_index(const std::deque<Point>& pts, std::size_t end, double t_us) noexcept;

// 13.5.2 time-series decimation of pts[0, end) for a plot whose x range [t_lo_us, t_hi_us] spans n_px pixel columns.
// mode 2 (GuiParams::series_max_points_per_px = 2): each pixel column keeps its first, minimum, maximum and last value in
// time order (at most 4); mode 1: its minimum and maximum in time order (at most 2). The nearest point outside each
// edge of the range is kept too, so a line runs on to the plot border. Column c of a point is
// floor((t - t_lo) n_px / (t_hi - t_lo)), clamped to [0, n_px - 1]. Ties keep the earliest point. out receives
// ascending indices.
void decimate(const std::deque<Point>& pts, std::size_t end, double t_lo_us, double t_hi_us, int n_px, int mode,
              std::vector<std::size_t>& out);

// Time extent of pts[0, end): first and last t_us; nullopt when end == 0.
struct Extent {
  Time t_first = 0;
  Time t_last = 0;
};
std::optional<Extent> extent(const std::deque<Point>& pts, std::size_t end) noexcept;

// Plot area of one axis pair: data ranges and their size in pixels.
struct PixelMap {
  double t_lo_us = 0.0, t_hi_us = 1.0;
  double y_lo = 0.0, y_hi = 1.0;
  double width_px = 1.0, height_px = 1.0;
};
struct Nearest {
  std::size_t index = 0;
  double dist2_px = 0.0;  // squared pixel distance to the mouse
};
// The point of pts[0, end) nearest to the mouse in pixel distance among the points at most max_dx_px away from it
// along the time axis; nullopt if there is none.
std::optional<Nearest> nearest_point(const std::deque<Point>& pts, std::size_t end, double mouse_t_us, double mouse_y,
                                     const PixelMap& map, double max_dx_px) noexcept;

}  // namespace sim::gui::detail
