// SPDX-License-Identifier: MIT
#include "gui/display/predict.hpp"

#include <cmath>
#include <cstddef>

#include <pharos/geo.hpp>

#include "core/constants.hpp"
#include "core/geo/errors.hpp"
#include "gui/display/ring_columns.hpp"

namespace sim::gui::display {

namespace {

bool finite3(const Vec<3>& p) noexcept {
  return std::isfinite(p.v[0]) && std::isfinite(p.v[1]) && std::isfinite(p.v[2]);
}

// (a0 b0 + a1 b1) + a2 b2
double dot3(const double* a, const double* b) noexcept { return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]; }

// H P H^T for the two 3-vectors h0, h1 (rows of H) and the symmetric 3 x 3 P: returns (xx, xy, yy).
std::array<double, 3> sandwich(const double* h0, const double* h1, const Mat<3, 3>& p) noexcept {
  double a0[3];  // h0 P
  double a1[3];  // h1 P
  for (int k = 0; k < 3; ++k) {
    const double col[3] = {p.m[0][k], p.m[1][k], p.m[2][k]};
    a0[k] = dot3(h0, col);
    a1[k] = dot3(h1, col);
  }
  return {dot3(a0, h0), dot3(a0, h1), dot3(a1, h1)};
}

std::optional<Mat<3, 3>> jacobian_rbe(const Vec<3>& p) noexcept {
  try {
    return geo::jac_rbe_wrt_enu(p);
  } catch (const geo::DomainError&) {
    return std::nullopt;
  }
}

}  // namespace

DisplayPrediction predict_display(const std::array<double, 6>& x_upd, const std::array<double, 21>& p_ut,
                                  Time t_post_us, Time t_disp_us, TrackPredict mode) noexcept {
  DisplayPrediction d;
  double delta = 0.0;
  if (mode == TrackPredict::CV) {
    delta = to_seconds(t_disp_us) - to_seconds(t_post_us);
    if (delta < 0.0) delta = 0.0;
  }
  d.delta_s = delta;
  const double delta2 = delta * delta;
  for (int i = 0; i < 3; ++i) {
    d.v.v[i] = x_upd[static_cast<std::size_t>(3 + i)];
    d.p_d.v[i] = x_upd[static_cast<std::size_t>(i)] + d.v.v[i] * delta;
  }
  auto at = [&p_ut](int i, int j) { return p_ut[static_cast<std::size_t>(cov_index(i, j))]; };
  for (int i = 0; i < 3; ++i) {
    for (int j = 0; j < 3; ++j) {
      const double pp = at(i, j);
      const double pv = at(i, 3 + j);  // P_pv(i, j)
      const double vp = at(j, 3 + i);  // P_pv^T(i, j) = P_pv(j, i)
      const double vv = at(3 + i, 3 + j);
      d.p_d_pp.m[i][j] = pp + delta * (pv + vp) + delta2 * vv;
    }
  }
  return d;
}

DisplayPrediction predict_display(const TrackRow& t, Time t_disp_us, TrackPredict mode) noexcept {
  return predict_display(t.x_upd, t.p_upd, t.t_last_update_us, t_disp_us, mode);
}

double gamma_p(double prob) noexcept { return std::sqrt(-2.0 * std::log(1.0 - prob)); }

std::optional<Ellipse> ellipse_from_cov(double sxx, double sxy, double syy, double gamma, Vec2d centre) noexcept {
  if (!std::isfinite(sxx) || !std::isfinite(sxy) || !std::isfinite(syy) || !std::isfinite(gamma) ||
      !std::isfinite(centre.x) || !std::isfinite(centre.y)) {
    return std::nullopt;
  }
  const double mean = (sxx + syy) / 2.0;
  const double half_diff = (sxx - syy) / 2.0;
  const double h = std::sqrt(half_diff * half_diff + sxy * sxy);
  Ellipse e;
  e.sxx = sxx;
  e.sxy = sxy;
  e.syy = syy;
  e.l1 = mean + h;
  e.l2 = mean - h;
  if (!(e.l1 > 0.0)) return std::nullopt;
  if (e.l2 < 0.0) e.l2 = 0.0;
  if (sxy == 0.0) {
    // Axis-aligned: the eigenvectors are exact; the sign rule of 13.4.6 picks (1, 0) or (0, 1).
    e.phi_rad = sxx >= syy ? 0.0 : constants::PI / 2.0;
    e.e1 = sxx >= syy ? Vec2d{1.0, 0.0} : Vec2d{0.0, 1.0};
  } else {
    e.phi_rad = 0.5 * std::atan2(2.0 * sxy, sxx - syy);
    e.e1 = Vec2d{std::cos(e.phi_rad), std::sin(e.phi_rad)};
    if (e.e1.x < 0.0 || (e.e1.x == 0.0 && e.e1.y < 0.0)) e.e1 = Vec2d{-e.e1.x, -e.e1.y};
  }
  e.e2 = Vec2d{-e.e1.y, e.e1.x};
  e.gamma = gamma;
  e.semi_major = gamma * std::sqrt(e.l1);
  e.semi_minor = gamma * std::sqrt(e.l2);
  e.centre = centre;
  return e;
}

std::optional<Mat<2, 3>> slant_jacobian(const Vec<3>& p) noexcept {
  const double x = p.v[0];
  const double y = p.v[1];
  const double z = p.v[2];
  const double rho = std::sqrt(x * x + y * y);
  if (!(rho >= 1.0)) return std::nullopt;
  const std::optional<geo::Rbe> rbe = rbe_of(p, 0.0);
  if (!rbe) return std::nullopt;
  const double r = rbe->range_m;
  const double s = r / rho;
  const double q = (z * z) / (r * (rho * rho * rho));
  const double t = r * rho;
  return Mat<2, 3>{{{s - (x * x) * q, -(x * y) * q, (x * z) / t}, {-(x * y) * q, s - (y * y) * q, (y * z) / t}}};
}

std::optional<Ellipse> ground_ellipse(const DisplayPrediction& d, double gamma) noexcept {
  return ellipse_from_cov(d.p_d_pp.m[0][0], d.p_d_pp.m[0][1], d.p_d_pp.m[1][1], gamma, Vec2d{d.p_d.v[0], d.p_d.v[1]});
}

std::optional<Ellipse> slant_ellipse(const DisplayPrediction& d, double gamma, double alpha_f_rad) noexcept {
  if (!finite3(d.p_d)) return std::nullopt;
  const std::optional<Mat<2, 3>> j = slant_jacobian(d.p_d);
  if (!j) return std::nullopt;
  const std::optional<Vec2d> c = ppi_plane(d.p_d, PpiRangeAxis::SLANT, alpha_f_rad);
  if (!c) return std::nullopt;
  const std::array<double, 3> pf = sandwich(j->m[0], j->m[1], d.p_d_pp);
  return ellipse_from_cov(pf[0], pf[1], pf[2], gamma, *c);
}

std::optional<Ellipse> ppi_ellipse(const DisplayPrediction& d, double gamma, PpiRangeAxis axis,
                                   double alpha_f_rad) noexcept {
  if (axis == PpiRangeAxis::GROUND) return ground_ellipse(d, gamma);
  return slant_ellipse(d, gamma, alpha_f_rad);
}

std::optional<std::array<double, 3>> be_covariance(const Vec<3>& p_d, const Mat<3, 3>& p_d_pp) noexcept {
  const std::optional<Mat<3, 3>> h = jacobian_rbe(p_d);
  if (!h) return std::nullopt;
  return sandwich(h->m[1], h->m[2], p_d_pp);
}

std::optional<std::array<double, 3>> br_covariance(const Vec<3>& p_d, const Mat<3, 3>& p_d_pp) noexcept {
  const std::optional<Mat<3, 3>> h = jacobian_rbe(p_d);
  if (!h) return std::nullopt;
  const std::array<double, 3> q = sandwich(h->m[1], h->m[0], p_d_pp);  // (BB, Br, rr) in rad^2, rad m, m^2
  return std::array<double, 3>{geo::rad_to_deg(geo::rad_to_deg(q[0])), geo::rad_to_deg(q[1]) * 1e-3,
                               (q[2] * 1e-3) * 1e-3};
}

std::optional<Ellipse> cscope_ellipse(const DisplayPrediction& d, double gamma, double alpha_f_rad) noexcept {
  const std::optional<std::array<double, 3>> q = be_covariance(d.p_d, d.p_d_pp);
  if (!q) return std::nullopt;
  const std::optional<geo::Rbe> rbe = rbe_of(d.p_d, alpha_f_rad);
  if (!rbe) return std::nullopt;
  return ellipse_from_cov(geo::rad_to_deg(geo::rad_to_deg((*q)[0])), geo::rad_to_deg(geo::rad_to_deg((*q)[1])),
                          geo::rad_to_deg(geo::rad_to_deg((*q)[2])), gamma, cscope_point(*rbe));
}

std::optional<Ellipse> bscope_ellipse(const DisplayPrediction& d, double gamma, double alpha_f_rad) noexcept {
  const std::optional<std::array<double, 3>> q = br_covariance(d.p_d, d.p_d_pp);
  if (!q) return std::nullopt;
  const std::optional<geo::Rbe> rbe = rbe_of(d.p_d, alpha_f_rad);
  if (!rbe) return std::nullopt;
  return ellipse_from_cov((*q)[0], (*q)[1], (*q)[2], gamma, bscope_point(*rbe));
}

Vec2d ellipse_vertex(const Ellipse& e, int j, int n) noexcept {
  const double s = constants::TWO_PI * static_cast<double>(j) / static_cast<double>(n);
  const double a = std::sqrt(e.l1) * std::cos(s);
  const double b = std::sqrt(e.l2) * std::sin(s);
  return Vec2d{e.centre.x + e.gamma * (a * e.e1.x + b * e.e2.x), e.centre.y + e.gamma * (a * e.e1.y + b * e.e2.y)};
}

std::optional<Vec2d> ppi_leader_end(const DisplayPrediction& d, double leader_s, PpiRangeAxis axis,
                                    double alpha_f_rad) noexcept {
  Vec<3> q{};
  for (int i = 0; i < 3; ++i) q.v[i] = d.p_d.v[i] + d.v.v[i] * leader_s;
  return ppi_plane(q, axis, alpha_f_rad);
}

Vec<3> extrapolate_truth(const Vec<3>& p_m, const Vec<3>& v_m, Time t_m_us, Time t_disp_us, bool extrapolate) noexcept {
  if (!extrapolate) return p_m;
  const double dt = to_seconds(t_disp_us) - to_seconds(t_m_us);
  Vec<3> p{};
  for (int i = 0; i < 3; ++i) p.v[i] = p_m.v[i] + v_m.v[i] * dt;
  return p;
}

std::optional<Vec<3>> truth_display_position(const Cell* truth_cells, Time t_disp_us, bool extrapolate) noexcept {
  // truth.csv: run, t_us, target_id, p_e_m, p_n_m, p_u_m, v_e_mps, v_n_mps, v_u_mps, ... (ring_columns.hpp)
  constexpr int kT = column_index(Ring::TRUTH, "t_us");
  constexpr int kP = column_index(Ring::TRUTH, "p_e_m");
  constexpr int kV = column_index(Ring::TRUTH, "v_e_mps");
  static_assert(kT >= 0 && kP >= 0 && kV >= 0);
  if (cell_empty(truth_cells[kT])) return std::nullopt;
  Vec<3> p{};
  Vec<3> v{};
  for (int i = 0; i < 3; ++i) {
    const Cell cp = truth_cells[kP + i];
    const Cell cv = truth_cells[kV + i];
    if (cell_empty(cp) || cell_empty(cv)) return std::nullopt;
    p.v[i] = cell_as_float(cp);
    v.v[i] = cell_as_float(cv);
  }
  return extrapolate_truth(p, v, cell_as_int(truth_cells[kT]), t_disp_us, extrapolate);
}

double truth_extrapolation_bound_m(double a_max_mps2, double delta_m_s) noexcept {
  return 0.5 * a_max_mps2 * delta_m_s * delta_m_s;
}

}  // namespace sim::gui::display
