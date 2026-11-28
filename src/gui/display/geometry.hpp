// SPDX-License-Identifier: MIT
// Screen geometry behind the shared symbol primitives (13.4.2): hatch lines clipped to a rectangle, dashes of a dotted
// line, the dot pattern of the beam switch, and PPI arcs, sectors and gate pieces in pixels. Pure functions on
// pixel coordinates (y down); draw/symbols.hpp turns them into ImDrawList calls.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "gui/display/coords.hpp"

namespace sim::gui::display {

struct Segment {
  Vec2d a;
  Vec2d b;
};

enum class Hatch : std::uint8_t { FORWARD, BACK };  // '/', '\'

// Hatch lines of the rectangle [min, max] (pixels): FORWARD lines x + y = c, BACK lines x - y = c, with c on the
// absolute grid k * spacing so that neighbouring pieces line up; each line clipped exactly to the rectangle.
// Empty for a degenerate rectangle or spacing <= 0.
std::vector<Segment> hatch_segments(Vec2d min, Vec2d max, Hatch h, double spacing);

// Dashes of the dotted line a -> b: on-length dashes separated by off-length gaps, starting at a; at most
// kMaxDashes dashes (a longer line keeps its first kMaxDashes).
inline constexpr std::size_t kMaxDashes = 4096;
std::vector<Segment> dash_segments(Vec2d a, Vec2d b, double on, double off);
// Dashes along a polyline (closed: the last point joins the first), the dash phase running on across vertices.
std::vector<Segment> dash_polyline(const std::vector<Vec2d>& pts, bool closed, double on, double off);

// Dot centres of the beam-switch pattern inside [min, max]: points (i + 1/2) spacing, (j + 1/2) spacing on the
// absolute grid. At most kMaxDots.
inline constexpr std::size_t kMaxDots = 16384;
std::vector<Vec2d> dot_grid(Vec2d min, Vec2d max, double spacing);

// Number of chords for an arc of length arc_px pixels: ceil(arc_px / max_step_px) in [1, 512].
int arc_steps(double arc_px, double max_step_px) noexcept;

// PPI arc of plot radius rho_m from azimuth alpha0 to alpha1 (rad from north), in pixels through the view
// (EQ-13-014 polar form, EQ-13-015); steps + 1 points.
std::vector<Vec2d> ppi_arc(const PpiView& v, double rho_m, double alpha0_rad, double alpha1_rad, double max_step_px);
// Wedge sector from the plot origin to rho_m between the two azimuths: the origin followed by the arc (a convex
// polygon while the opening is below 180 deg).
std::vector<Vec2d> ppi_sector(const PpiView& v, double rho_m, double alpha_lo_rad, double alpha_hi_rad,
                              double max_step_px);
// Gate ring piece [r_lo, r_hi] x [alpha_lo, alpha_hi]: inner and outer arcs with the same number of points, so that
// quad i is (inner[i], inner[i+1], outer[i+1], outer[i]).
struct RingPiece {
  std::vector<Vec2d> inner;
  std::vector<Vec2d> outer;
};
RingPiece ppi_ring_piece(const PpiView& v, double r_lo_m, double r_hi_m, double alpha_lo_rad, double alpha_hi_rad,
                         double max_step_px);

}  // namespace sim::gui::display
