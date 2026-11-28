// SPDX-License-Identifier: MIT
// Display coordinates of CH13 13.4.1: the PPI plane (EQ-13-014), the PPI pixel map (EQ-13-015), the B-scope and
// C-scope axes (EQ-13-016), and the beam wedge, gate and footprint (EQ-13-017), with the wedge opacity rule of 13.4.2.
// Coordinate conversions call src/core/geo (EQ-04-009 enu_to_rbe, EQ-04-012 rad_to_deg); nothing here restates a
// CH04 formula (REQ-GUI-026). Every function is pure; the results are display-only.
#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "gui/model/gui_params.hpp"  // PpiRangeAxis
#include "gui/model/run_static.hpp"  // RadarStatic

namespace sim::gui::display {

struct Vec2d {
  double x = 0.0;
  double y = 0.0;
};

// (r, B, E) of an ENU point by geo::enu_to_rbe (EQ-04-009) for a face azimuth alpha_f, or nullopt when the point is
// outside its domain (r < 1 m, GEO_R_MIN): such a point is not drawn. Never throws.
std::optional<geo::Rbe> rbe_of(const Vec<3>& p_enu_m, double alpha_f_rad) noexcept;

// EQ-13-014: PPI plane coordinates (m). SLANT: (r sin alpha, r cos alpha) with alpha = B + alpha_f the azimuth from north;
// a point lies at its slant range from the origin in its own azimuth. GROUND: (x, y). nullopt outside the domain of
// rbe_of (SLANT) and for a non-finite position (a replay INIT track without posterior columns).
std::optional<Vec2d> ppi_plane(const Vec<3>& p_enu_m, PpiRangeAxis axis, double alpha_f_rad) noexcept;
// The PPI plane point of a plot radius rho_m (m) at azimuth alpha_rad from north: (rho sin alpha, rho cos alpha).
// Rings, wedges and gates are drawn through this (13.4.1: the wedge radius is a plot radius in both axes).
Vec2d ppi_polar(double rho_m, double alpha_rad) noexcept;

// EQ-13-015 view: plot point (xc_m, yc_m) at pixel (cx_px, cy_px), scale kappa px/m; screen y grows downwards.
struct PpiView {
  double cx_px = 0.0;
  double cy_px = 0.0;
  double xc_m = 0.0;
  double yc_m = 0.0;
  double kappa_px_per_m = 1.0;
};
// EQ-13-015: x_s = c_x + kappa (X - X_c), y_s = c_y - kappa (Y - Y_c).
Vec2d to_screen(const PpiView& v, Vec2d plane_m) noexcept;
// The inverse of EQ-13-015 (mouse read-out, zoom about the cursor, drag pan).
Vec2d from_screen(const PpiView& v, Vec2d screen_px) noexcept;

// EQ-13-016 ImPlot axis coordinates: B-scope (B / K_d2r deg, r / 1000 km), C-scope (B / K_d2r deg, E / K_d2r deg).
Vec2d bscope_point(const geo::Rbe& rbe) noexcept;
Vec2d cscope_point(const geo::Rbe& rbe) noexcept;

// The two-way beamwidth tables of CH06 EQ-06-027 (601 nodes per axis, RunStatic::radar), read by num::bw_table_read
// (CH06 ADR-0008: linear interpolation in |x_p|), the same reader the sensor and the evaluator use.
class BeamwidthTables {
 public:
  using Table = std::array<double, 601>;
  BeamwidthTables() = default;
  // false (and ok() false) unless both two-way tables of r have 601 nodes.
  // SPEC-GAP: RunStatic carries the tables as vectors; build this once per run (when ViewModel::rs changes).
  bool assign(const RadarStatic& r);
  void assign(const Table& two_way_b, const Table& two_way_e) noexcept;
  bool ok() const noexcept { return ok_; }
  double two_way_b(double x_p) const noexcept;  // theta^b_2w(x_p), rad
  double two_way_e(double x_p) const noexcept;  // theta^e_2w(x_p), rad

 private:
  Table b_{};
  Table e_{};
  bool ok_ = false;
};

// EQ-13-017 for one dwell aim (r_hat, b_hat, e_hat) and gate half length G_h (dwells.csv r_hat_m, b_hat_rad,
// e_hat_rad, gate_half_m): wedge azimuths alpha_+- = b_hat + alpha_f +- theta^b_2w(b_hat) / 2, gate ring
// r_+- = r_hat +- G_h (times cos e_hat on the GROUND axis). UV-EXACT runs use the same formula (13.4.1).
struct WedgeGeometry {
  double alpha_lo_rad = 0.0;  // alpha_-, from north
  double alpha_hi_rad = 0.0;  // alpha_+
  double b_lo_rad = 0.0;      // the same edges relative to the face normal (B-scope band)
  double b_hi_rad = 0.0;
  double width_rad = 0.0;     // theta^b_2w(b_hat)
  double gate_lo_m = 0.0;     // plot radii of the gate ring piece
  double gate_hi_m = 0.0;
};
WedgeGeometry wedge_geometry(double r_hat_m, double b_hat_rad, double e_hat_rad, double gate_half_m,
                             const BeamwidthTables& bw, double alpha_f_rad, PpiRangeAxis axis) noexcept;

// EQ-13-017 beam footprint on the C-scope: centre (b_hat, e_hat) and semi-axes
// (theta^b_2w(b_hat) / 2, theta^e_2w(e_hat - e_b) / 2), all in the C-scope axis unit deg.
struct Footprint {
  Vec2d centre_deg;
  double semi_b_deg = 0.0;
  double semi_e_deg = 0.0;
};
Footprint beam_footprint(double b_hat_rad, double e_hat_rad, double e_b_rad, const BeamwidthTables& bw) noexcept;

// 13.4.2 wedge opacity: recent dwell order i = 0 (newest) .. N_w - 1: fill 0.25 (1 - i / N_w), outline 1 - i / N_w.
struct WedgeAlpha {
  double fill = 0.0;
  double outline = 0.0;
};
WedgeAlpha wedge_alpha(std::int64_t i, std::int64_t n_w) noexcept;

}  // namespace sim::gui::display
