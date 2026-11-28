// SPDX-License-Identifier: MIT
// src/eval/accuracy.cpp (sim_eval). MDL-EVL-ACC-v1 sums, completeness and the Blair cost terms (CH11 11.6 - 11.8).

#include "eval/accuracy.hpp"

#include <algorithm>

#include "core/linalg/linalg.hpp"

namespace sim::eval {

// CH11 11.6 numerical method: the squared error norm is (e0^2 + e1^2) + e2^2.
double sq_norm(const Vec<3>& v) noexcept { return (v.v[0] * v.v[0] + v.v[1] * v.v[1]) + v.v[2] * v.v[2]; }

Nees nees(const Vec<3>& e_p, const Vec<3>& e_v, const Mat<6, 6>& p) noexcept {
  Nees out{false, 0.0, 0.0};
  Mat<3, 3> pp{};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) pp.m[i][j] = p.m[i][j];
  Mat<3, 3> l3 = linalg::zeros<3, 3>();
  Mat<6, 6> l6 = linalg::zeros<6, 6>();
  if (linalg::cholesky(pp, l3) != num::Status::Ok || linalg::cholesky(p, l6) != num::Status::Ok) return out;
  const Vec<6> e{{e_p.v[0], e_p.v[1], e_p.v[2], e_v.v[0], e_v.v[1], e_v.v[2]}};
  out.eta3 = linalg::sum_squares(linalg::forward_sub(l3, e_p));
  out.eta6 = linalg::sum_squares(linalg::forward_sub(l6, e));
  out.ok = true;
  return out;
}

void add_update_samples(AccuracySums& s, std::span<const UpdateSample> samples, Time t_in, Time t_evt, Time t_conf,
                        std::size_t n_thr) {
  for (const UpdateSample& u : samples) {
    if (u.t_l < t_in || u.t_l >= t_evt || u.proc_us <= t_conf) continue;
    const double ep = sq_norm(u.e_p);
    const double ev = sq_norm(u.e_v);
    ++s.n_acc;
    s.sse_pos = s.sse_pos + ep;
    s.sse_vel = s.sse_vel + ev;
    s.sse_acc = s.sse_acc + sq_norm(u.e_a);
    for (std::size_t k = 0; k < n_thr && k < kMaxManeuverThresholds; ++k) {
      if (!u.man[k]) continue;
      s.sse_pos_man[k] = s.sse_pos_man[k] + ep;
      s.sse_vel_man[k] = s.sse_vel_man[k] + ev;
      ++s.n_acc_man[k];
    }
    if (u.nees_ok) {
      ++s.n_nees;
      s.sum_nees3 = s.sum_nees3 + u.nees3;
      s.sum_nees6 = s.sum_nees6 + u.nees6;
    }
    for (const double v : u.nis) {
      ++s.n_nis;
      s.sum_nis = s.sum_nis + v;
    }
  }
}

void add_pointing_samples(AccuracySums& s, std::span<const PointingSample> samples, Time t_in, Time t_evt) {
  for (const PointingSample& p : samples) {
    if (p.t_s < t_in || p.t_s >= t_evt) continue;
    ++s.n_pt;
    s.sse_ptr = s.sse_ptr + p.eps_r_m * p.eps_r_m;
    s.sse_ptx = s.sse_ptx + p.eps_x_m * p.eps_x_m;
    s.sum_nu = s.sum_nu + p.nu;
    s.sum_ploss = s.sum_ploss + p.ploss_db;
    ++s.n_pl;                                    // n_pl = n_pt: every pointing sample has L_p (EQ-11-020)
    if (p.norow) ++s.n_norow;
  }
}

std::vector<GridSample> add_grid_samples(AccuracySums& s, std::span<const GridSample> samples, Time t_a, Time t_evt,
                                         double a_th1) {
  std::vector<GridSample> kept;
  for (const GridSample& g : samples)
    if (g.t >= t_a && g.t < t_evt) kept.push_back(g);
  for (const GridSample& g : kept) {             // grid order, from 0.0 in binary64 (CH11 EQ-11-052)
    ++s.n_grid;
    s.sse_pos_grid = s.sse_pos_grid + g.e2_pos;
    s.sse_vel_grid = s.sse_vel_grid + g.e2_vel;
    s.sse_acc_grid = s.sse_acc_grid + g.e2_acc;
  }
  // EQ-11-053: onsets are false -> true changes of kappa_{a_th,1} inside G_i; the first instant is not an onset.
  std::vector<std::size_t> onsets;
  for (std::size_t k = 1; k < kept.size(); ++k)
    if (kept[k].kappa1 && !kept[k - 1].kappa1) onsets.push_back(k);
  for (std::size_t o = 0; o < onsets.size(); ++o) {
    const std::size_t end = o + 1 < onsets.size() ? onsets[o + 1] : kept.size();
    ++s.n_man_on;
    bool found = false;
    for (std::size_t k = onsets[o]; k < end; ++k) {
      if (kept[k].a_hat_norm > a_th1) {
        const std::int64_t delay = kept[k].t - kept[onsets[o]].t;
        s.sum_lambda_man += delay;
        found = true;
        break;
      }
    }
    if (!found) ++s.n_man_undet;
  }
  return kept;
}

double completeness(Time t_in, Time t_out, Time lo, Time hi) noexcept {
  if (t_in < 0 || t_out <= t_in) return 0.0;
  const Time a = std::max(lo, t_in);
  const Time b = std::min(hi, t_out);
  return b > a ? static_cast<double>(b - a) / static_cast<double>(t_out - t_in) : 0.0;
}

double completeness_any(Time t_in, Time t_out, std::vector<Interval> ivs) {
  if (t_in < 0 || t_out <= t_in) return 0.0;
  for (Interval& iv : ivs) {
    iv.lo = std::max(iv.lo, t_in);
    iv.hi = std::min(iv.hi, t_out);
  }
  std::sort(ivs.begin(), ivs.end(), [](const Interval& lhs, const Interval& rhs) {
    return lhs.lo != rhs.lo ? lhs.lo < rhs.lo : lhs.hi < rhs.hi;   // equal keys: equal intervals
  });
  std::int64_t covered = 0;   // us, a measure (not a Time value)
  Time end = t_in;
  for (const Interval& iv : ivs) {
    if (iv.hi <= iv.lo) continue;
    const Time lo = std::max(iv.lo, end);
    if (iv.hi > lo) {
      const std::int64_t piece = iv.hi - lo;
      covered += piece;
      end = iv.hi;
    }
  }
  return static_cast<double>(covered) / static_cast<double>(t_out - t_in);
}

CostTerms cost_terms(Time h_us, std::int64_t n_looks, double energy_j, double radar_time_s, double c1_weight,
                     double c2_weight) noexcept {
  CostTerms c{false, 0.0, 0.0, 0.0, 0.0, false, 0.0};
  if (h_us <= 0) return c;
  // EQ-11-034 operation order: E-bar = E / H and T-bar = T / H with H in seconds, one division each.
  // SPEC-GAP: EQ-11-037 gives no operation order for T^samp; it is H / n in seconds, one division.
  const double h = to_seconds(h_us);
  c.has_cost = true;
  c.e_bar_jps = energy_j / h;
  c.t_bar = radar_time_s / h;
  c.c1 = c.e_bar_jps + c1_weight * c.t_bar;
  c.c2 = c.e_bar_jps + c2_weight * c.t_bar;
  if (n_looks > 0) {
    c.has_samp = true;
    c.t_samp_s = h / static_cast<double>(n_looks);
  }
  return c;
}

double weighted_target_mean(std::span<const double> c, std::span<const double> v) noexcept {
  double num = 0.0;
  double den = 0.0;
  for (std::size_t i = 0; i < c.size() && i < v.size(); ++i) {
    num = num + v[i] * c[i];
    den = den + v[i];
  }
  return num / den;
}

}  // namespace sim::eval
