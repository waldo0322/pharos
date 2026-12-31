// SPDX-License-Identifier: MIT
// Display-only calculations of CH13 13.4.6: the constant-velocity display position of a track (EQ-13-024), its error
// ellipse on each screen (EQ-13-025 GROUND, EQ-13-026 SLANT, EQ-13-027 C-scope, EQ-13-030 B-scope), the 64-vertex
// scope polygons, and the truth extrapolation with its bound (EQ-13-028). The render thread computes them from a
// snapshot copy or replay rows; results are shown with the "display" mark and copied with their EQ ID (13.4.4).
// Jacobians are evaluated at the display position p_d, not at the posterior position (TV-GUI-012). Range, bearing and
// the CH04 Jacobian come from src/core/geo (REQ-GUI-026). No function throws.
#pragma once

#include <array>
#include <optional>

#include <pharos/types.hpp>

#include "gui/display/coords.hpp"
#include "gui/model/gui_params.hpp"  // PpiRangeAxis, TrackPredict
#include "gui/model/ring.hpp"        // Cell
#include "gui/model/snapshot.hpp"    // TrackRow

namespace sim::gui::display {

// CH12 EQ-12-005: index of the upper-triangle element (i, j) of the 6 x 6 joint covariance in the 21-element
// row-major layout of looks.csv cov_00 .. cov_55 and TrackRow::p_upd. Symmetric: (i, j) and (j, i) give the same index.
constexpr int cov_index(int i, int j) noexcept {
  if (i > j) {
    const int t = i;
    i = j;
    j = t;
  }
  return 6 * i - i * (i - 1) / 2 + (j - i);
}

// EQ-13-024 result.
struct DisplayPrediction {
  double delta_s = 0.0;  // Delta = sec(t_disp) - sec(t_post), 0 if negative or when GuiParams::track_predict = NONE
  Vec<3> p_d{};          // p + v Delta (ENU m)
  Vec<3> v{};            // posterior velocity (m/s), unchanged
  Mat<3, 3> p_d_pp{};    // P_pp + Delta (P_pv + P_pv^T) + Delta^2 P_vv (m^2)
};

// x_upd = (p, v) and p_ut = the 21 upper-triangle covariance elements (EQ-12-005 order) of the joint posterior
// (CH07 7.13.1) at t_post_us. sec() is CH03 EQ-03-003 applied to each time (two divisions, then the subtraction).
DisplayPrediction predict_display(const std::array<double, 6>& x_upd, const std::array<double, 21>& p_ut,
                                  Time t_post_us, Time t_disp_us, TrackPredict mode) noexcept;
// The same for a snapshot track row: x_upd, p_upd and t_post = t_last_update_us. A replay INIT track without
// posterior columns has NaN in x_upd; its prediction is NaN and no screen function draws it.
DisplayPrediction predict_display(const TrackRow& t, Time t_disp_us, TrackPredict mode) noexcept;

// EQ-13-025: gamma_P = sqrt(-2 ln(1 - P)), P = GuiParams::track_ellipse_prob (0.95 gives 2.447747).
double gamma_p(double prob) noexcept;

// An error ellipse in the coordinates of one screen (PPI plane m, C-scope deg, B-scope deg and km).
struct Ellipse {
  double sxx = 0.0, sxy = 0.0, syy = 0.0;  // the 2 x 2 covariance it was made from
  double l1 = 0.0, l2 = 0.0;               // lambda_1 >= lambda_2 >= 0 (a negative lambda_2 from rounding is 0)
  double phi_rad = 0.0;                    // major-axis angle from +X towards +Y; the PPI draws it at -phi in pixels
  double gamma = 0.0;                      // gamma_P
  double semi_major = 0.0, semi_minor = 0.0;  // gamma sqrt(lambda_1), gamma sqrt(lambda_2)
  Vec2d centre;                            // f(p_d) on that screen
  Vec2d e1, e2;                            // unit eigenvectors: e1 of lambda_1 with the 13.4.6 sign rule, e2 = (-e1_y, e1_x)
};

// EQ-13-025 for one 2 x 2 covariance; nullopt when lambda_1 <= 0 or an input is not finite (no ellipse is drawn).
std::optional<Ellipse> ellipse_from_cov(double sxx, double sxy, double syy, double gamma, Vec2d centre) noexcept;

// EQ-13-026: J_f of f(p) = (x r / rho, y r / rho) (the SLANT map of EQ-13-014) at p; nullopt when rho < 1 m.
std::optional<Mat<2, 3>> slant_jacobian(const Vec<3>& p) noexcept;

// GROUND: the east-north block of P_d, centre (x, y) of p_d.
std::optional<Ellipse> ground_ellipse(const DisplayPrediction& d, double gamma) noexcept;
// SLANT: P_f = J_f P_d,pp J_f^T, centre f(p_d); nullopt when rho < 1 m.
std::optional<Ellipse> slant_ellipse(const DisplayPrediction& d, double gamma, double alpha_f_rad) noexcept;
// The PPI ellipse of the chosen axis (GuiParams::ppi_range_axis).
std::optional<Ellipse> ppi_ellipse(const DisplayPrediction& d, double gamma, PpiRangeAxis axis,
                                   double alpha_f_rad) noexcept;

// EQ-13-027: P_BE = H_BE P_d,pp H_BE^T (rad^2), H_BE = rows B, E of geo::jac_rbe_wrt_enu(p_d) (EQ-04-031). nullopt
// outside the domain of EQ-04-031 (GEO_R_MIN, GEO_ZENITH).
std::optional<std::array<double, 3>> be_covariance(const Vec<3>& p_d, const Mat<3, 3>& p_d_pp) noexcept;
// EQ-13-030: P_Br = S H_Br P_d,pp H_Br^T S, H_Br = rows B, r of EQ-04-031, S = diag(1 / K_d2r, 10^-3)
// (deg^2, deg km, km^2). Returned as (xx, xy, yy).
std::optional<std::array<double, 3>> br_covariance(const Vec<3>& p_d, const Mat<3, 3>& p_d_pp) noexcept;
// C-scope ellipse: P_BE times diag(1 / K_d2r, 1 / K_d2r) on both sides (deg^2), centre (B, E) of p_d in deg.
std::optional<Ellipse> cscope_ellipse(const DisplayPrediction& d, double gamma, double alpha_f_rad) noexcept;
// B-scope ellipse: P_Br, centre (B deg, r km) of p_d.
std::optional<Ellipse> bscope_ellipse(const DisplayPrediction& d, double gamma, double alpha_f_rad) noexcept;

// 13.4.6 scope polygon: vertex j of n, c + gamma (sqrt(lambda_1) cos s_j e1 + sqrt(lambda_2) sin s_j e2) with
// s_j = 2 pi j / n, in data coordinates; each vertex then goes through ImPlot's axis transform (the axes of a scope
// have different units, so the ellipse is never rotated in pixels there).
inline constexpr int kScopeEllipseVertices = 64;
Vec2d ellipse_vertex(const Ellipse& e, int j, int n = kScopeEllipseVertices) noexcept;

// Velocity leader on the PPI (GuiParams::ppi_vel_leader_s): from f(p_d) to f(p_d + v T).
// Project both endpoints on the selected range axis.
std::optional<Vec2d> ppi_leader_end(const DisplayPrediction& d, double leader_s, PpiRangeAxis axis,
                                    double alpha_f_rad) noexcept;

// EQ-13-028: p_d^tr = p_m + v_m (sec(t_disp) - sec(t_m)) with (p_m, v_m) the truth row of the last 20 Hz grid time
// t_m <= t_disp. With GuiParams::truth_extrapolate = false the row position itself is shown.
Vec<3> extrapolate_truth(const Vec<3>& p_m, const Vec<3>& v_m, Time t_m_us, Time t_disp_us, bool extrapolate) noexcept;
// The same from the 17 truth.csv cells of a snapshot TruthRow or a TRUTH ring element (t_us, p_*_m, v_*_mps);
// nullopt when a cell is empty.
std::optional<Vec<3>> truth_display_position(const Cell* truth_cells, Time t_disp_us, bool extrapolate) noexcept;
// EQ-13-028 bound: (1/2) a_max Delta_m^2 (m) for an acceleration bound a_max over the interval (TV-GUI-013).
double truth_extrapolation_bound_m(double a_max_mps2, double delta_m_s) noexcept;

}  // namespace sim::gui::display
