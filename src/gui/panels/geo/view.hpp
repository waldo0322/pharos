// SPDX-License-Identifier: MIT
// View controls of the geographic screens (CH13 13.2.5, 13.2.6): the PPI camera behind EQ-13-015 (wheel zoom about
// the cursor, drag pan, Home = fit the field of view, F = follow the selected track) with the range rings it shows,
// and the axis limits of the two scopes (13.2.6 ranges, Home, follow). Pure functions on pixels and metres.
#pragma once

#include <optional>
#include <vector>

#include "gui/display/coords.hpp"
#include "gui/model/gui_params.hpp"
#include "gui/model/run_static.hpp"
#include "gui/panels/geo/layers.hpp"

namespace sim::gui::geoview {

using display::Vec2d;

// A pixel rectangle (screen coordinates, y down).
struct Canvas {
  double x0 = 0.0, y0 = 0.0, w = 0.0, h = 0.0;
  Vec2d centre() const noexcept { return Vec2d{x0 + 0.5 * w, y0 + 0.5 * h}; }
};

// The PPI view: the plot point (xc_m, yc_m) sits at the canvas centre with scale kappa (px/m).
struct PpiCamera {
  double xc_m = 0.0;
  double yc_m = 0.0;
  double kappa = 1e-3;
};

inline constexpr double kMinKappa = 1e-7;  // px/m: about 30 000 km across 3 000 px
inline constexpr double kMaxKappa = 1.0;   // px/m: 1 m per pixel
inline constexpr double kFitMargin = 0.92;

// EQ-13-015 view of a camera on a canvas.
display::PpiView ppi_view(const PpiCamera& cam, const Canvas& c) noexcept;
// Home (13.3.6): the whole field of view, the sector alpha_f +- B_max from the origin to max_range_m, fills the canvas.
PpiCamera fit_camera(const Canvas& c, double alpha_f_rad, double b_max_rad, double max_range_m) noexcept;
// Wheel zoom by factor about the pixel at_px: the plot point under at_px stays there.
PpiCamera zoom_camera(const PpiCamera& cam, const Canvas& c, Vec2d at_px, double factor) noexcept;
// Drag pan by delta_px (the plot moves with the mouse).
PpiCamera pan_camera(const PpiCamera& cam, Vec2d delta_px) noexcept;
// Follow: the plot point p comes to the canvas centre, the scale stays.
PpiCamera centre_camera(const PpiCamera& cam, Vec2d p_m) noexcept;

// Plot radius of the canvas corner farthest from the origin (m): rings beyond it are not visible.
double farthest_radius_m(const PpiCamera& cam, const Canvas& c) noexcept;
// Range rings to draw: k * step_m for k = 1, 2, ... up to farthest_radius_m. When neighbouring rings would come closer
// than min_px, every m-th ring is kept (m the smallest integer that spaces them min_px apart), at most kMaxRings.
inline constexpr std::size_t kMaxRings = 512;
std::vector<double> ring_radii(const PpiCamera& cam, const Canvas& c, double step_m, double min_px);

// Ranges the maps of a run show. The receive-window ring belongs to the shortest dwell, or to the longest one if a
// target flies beyond the first ring. The maps fit the window of the shortest dwell and GuiParams::ppi_max_range_m,
// where beams end. With a target beyond that range they fit the ring, and beams end there. Beams keep a map range
// other than the default.
struct MapRanges {
  double window_m = 0.0;  // R_max of the receive-window ring
  double beam_m = 0.0;    // end of the beam wedges, top of the B-scope
  double fit_m = 0.0;     // Home range of the PPI, end of the field-of-view edges
};
MapRanges map_ranges(const RunStatic& rs, const GuiParams& g) noexcept;

// ImPlot axis limits of a scope (data coordinates of EQ-13-016).
struct AxisLimits {
  double x0 = 0.0, x1 = 1.0, y0 = 0.0, y1 = 1.0;
  bool operator==(const AxisLimits&) const = default;
};
// 13.2.6 home limits. B-scope: B in [-B_max, B_max] deg, slant range in [0, MapRanges::beam_m] km.
// C-scope: B in [-B_max, B_max] deg, E in [e_b - E_max, e_b + E_max] deg (Blair: e_b 15 deg gives [-45, 75]).
AxisLimits scope_home(GeoScreen s, const RunStatic& rs, const GuiParams& g) noexcept;
// Follow: the same spans centred on p.
AxisLimits centre_limits(const AxisLimits& l, Vec2d p) noexcept;

}  // namespace sim::gui::geoview
