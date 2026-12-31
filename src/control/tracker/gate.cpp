// SPDX-License-Identifier: MIT
// src/control/tracker/gate.cpp (sim_control). MDL-TRK-GATE-v1, CH07 7.6.
#include "control/tracker/gate.hpp"

#include <cmath>
#include <cstddef>

#include "core/constants.hpp"
#include "core/linalg/linalg.hpp"

namespace sim::control {

namespace {

bool all_finite(const Mat<3, 3>& a) noexcept {
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      if (!std::isfinite(a.m[i][j])) return false;
  return true;
}

bool all_finite(const Vec<3>& a) noexcept {
  return std::isfinite(a.v[0]) && std::isfinite(a.v[1]) && std::isfinite(a.v[2]);
}

}  // namespace

GateEval gate_eval_s(const Vec<3>& z, const Vec<3>& zhat, const Mat<3, 3>& s) noexcept {
  GateEval g{};
  g.nu = innovation3(z, zhat);
  g.s = s;
  const linalg::InnovationStats<3> st = linalg::innovation_stats(s, g.nu);
  g.status = st.status;
  if (st.status != num::Status::Ok) return g;
  // The factorisation accepts a pivot +Inf and the solve a NaN innovation; neither gives a statistic that can be
  // compared with gamma_3 (CH03 3.7.1 #16).
  if (!all_finite(s) || !all_finite(g.nu) || !all_finite(st.l) || !std::isfinite(st.nis) ||
      !std::isfinite(st.ln_det)) {
    g.status = num::Status::OutOfDomain;
    g.nonfinite = true;
    return g;
  }
  g.l = st.l;
  g.d2 = st.nis;
  g.ln_det = st.ln_det;
  return g;
}

Mat<3, 3> predicted_meas_cov(const Mat<3, 3>& hp, const Mat<6, 6>& pc) noexcept {
  // H U, U = P^- H^T with H = [hp 0] (the EQ-07-028 order).
  Mat<3, 6> h{};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) h.m[i][j] = hp.m[i][j];
  const Mat<6, 3> u = linalg::mul(pc, linalg::transpose(h));
  return linalg::mul(h, u);
}

GateEval gate_eval(const Vec<3>& zhat, const Mat<3, 3>& hp, const Mat<6, 6>& pc, const Meas3& m) noexcept {
  // S = H U + R (EQ-07-032, EQ-07-064: the EQ-07-028 order, no symmetrisation).
  const Mat<3, 3> s = linalg::add(predicted_meas_cov(hp, pc), m.r);
  return gate_eval_s(m.z, zhat, s);
}

UsedStat used_statistic(const Vec<3>& nu, const Mat<3, 3>& s, MeasComps c) noexcept {
  const auto of = [](const auto& st) {
    if (st.status != num::Status::Ok) return UsedStat{st.status};
    if (!std::isfinite(st.nis)) return UsedStat{num::Status::OutOfDomain};
    return UsedStat{st.status, st.nis};
  };
  switch (c) {
    case MeasComps::R: return of(linalg::innovation_stats(Mat<1, 1>{{{s.m[0][0]}}}, Vec<1>{{nu.v[0]}}));
    case MeasComps::BE:
      return of(linalg::innovation_stats(Mat<2, 2>{{{s.m[1][1], s.m[1][2]}, {s.m[2][1], s.m[2][2]}}},
                                         Vec<2>{{nu.v[1], nu.v[2]}}));
    case MeasComps::RBE: break;
  }
  return of(linalg::innovation_stats(s, nu));
}

Mat<3, 3> project_pos_cov(const Mat<3, 3>& hp, const Mat<3, 3>& p_pos) noexcept {
  // EQ-07-058: form U = P H^T before S = H U.
  const Mat<3, 3> u = linalg::mul(p_pos, linalg::transpose(hp));
  return linalg::mul(hp, u);
}

double gauss_density(const GateEval& g) noexcept {
  return std::exp((-0.5 * g.d2 - 0.5 * g.ln_det) - 1.5 * sim::constants::LN_2PI);
}

void select_gate(GateForm form, std::span<const double> mu_pred, PairGate& g) noexcept {
  g.nonfinite = false;
  if (form == GateForm::COMBINED || g.n_modes < 2) {
    g.d2_g = g.comb.d2;
    g.mode_g = -1;
    g.l_g = g.comb.l;
    g.ln_det_g = g.comb.ln_det;
    g.nbar = 0.0;
    return;
  }
  int j_min = 0;   // smallest d2_j, ties to the lower index
  int j_max = 0;   // largest ln det S_j, ties to the lower index
  double nbar = 0.0;
  for (int j = 0; j < g.n_modes; ++j) {
    const GateEval& e = g.mode[static_cast<std::size_t>(j)];
    if (e.d2 < g.mode[static_cast<std::size_t>(j_min)].d2) j_min = j;
    if (e.ln_det > g.mode[static_cast<std::size_t>(j_max)].ln_det) j_max = j;
    nbar = nbar + mu_pred[static_cast<std::size_t>(j)] * gauss_density(e);   // EQ-07-044, j ascending
  }
  g.nbar = nbar;
  if (form == GateForm::MODE_UNION) {
    const GateEval& e = g.mode[static_cast<std::size_t>(j_min)];
    g.d2_g = e.d2;
    g.mode_g = j_min;
    g.l_g = e.l;
    g.ln_det_g = e.ln_det;
    g.nonfinite = !std::isfinite(nbar);
    return;
  }
  // COMMON-MAX: the combined innovation against S_{j_max}. The solve can overflow although both of its inputs are
  // finite.
  const GateEval& e = g.mode[static_cast<std::size_t>(j_max)];
  g.d2_g = linalg::innovation_stats_from_chol(e.l, g.comb.nu).nis;
  g.mode_g = j_max;
  g.l_g = e.l;
  g.ln_det_g = e.ln_det;
  g.nonfinite = !std::isfinite(nbar) || !std::isfinite(g.d2_g);
}

RangePred range_pred(const Vec<3>& zhat, const Mat<3, 3>& hp, const Mat<6, 6>& pc) noexcept {
  return RangePred{zhat.v[0], predicted_meas_cov(hp, pc).m[0][0]};
}

double range_term(double r_det, double r_hat, double s_rr) noexcept {
  const double y = (r_det - r_hat) / std::sqrt(s_rr);
  return y * y;
}

// Why a rejection is certain. Take a detection i of the dwell and a prediction q, with the binary64 values the gate
// itself forms: nu_i = fl(r_i - r_hat) (innovation3), s_i = fl(sp_rr + R_i,rr) (element [0][0] of S = H U + R; sp_rr is
// that element of H U, range_pred), l_i = fl(sqrt(s_i)) (the first pivot of EQ-03-027), y_i = fl(nu_i / l_i) (the
// first component of the forward substitution, EQ-03-028) and the statistic fl(fl(fl(y_i y_i) + a) + b) with the
// squares a, b of the two later components (EQ-03-029; the sum starts from 0.0, and 0.0 + x is x).
//   (a) The statistic is NaN or at least fl(y_i y_i) = range_term(r_i, r_hat, s_i): a and b are not negative, and
//       the rounded sum of a binary64 value and a non-negative value is not below that value. This is
//       nu^T S^-1 nu >= nu_r^2 / S_rr (the Schur complement of S_rr is positive semi-definite) in binary64: the range
//       row is the first of the factorisation, so the bound is the first term of the sum itself.
//   (b) Subtraction, addition, square root, division and multiplication are correctly rounded, hence monotone.
//       R_i,rr <= max_r_rr gives s_i <= s = fl(sp_rr + max_r_rr) and l_i <= l = fl(sqrt(s)). If every r_i >= r_min >
//       r_hat: nu_i >= nu = fl(r_min - r_hat) >= 0 and y_i >= fl(nu / l_i) >= fl(nu / l) >= 0. If every r_i <= r_max <
//       r_hat: nu_i <= nu = fl(r_max - r_hat) <= 0 and y_i <= fl(nu / l_i) <= fl(nu / l) <= 0. Either way
//       fl(y_i y_i) >= t = range_term(nearest end, r_hat, s).
//   (c) So a finite t > gamma_3 leaves every detection of the dwell with a statistic above gamma_3 or NaN (or, where
//       s_i is not positive, with none): no pair of the prediction passes. When r_hat lies in [r_min, r_max], when t
//       is not above gamma_3 and when t is not finite, nothing is proved and the prediction stays.
// No error bound enters: the test repeats the gate's own operations on the nearest range and the largest variance.
bool range_rejects(double r_hat, double sp_rr, double max_r_rr, double gamma3, double r_min, double r_max) noexcept {
  double r_near = 0.0;
  if (r_min > r_hat) {
    r_near = r_min;
  } else if (r_max < r_hat) {
    r_near = r_max;
  } else {
    return false;
  }
  const double t = range_term(r_near, r_hat, sp_rr + max_r_rr);
  return std::isfinite(t) && t > gamma3;
}

bool form_range_candidate(GateForm form, const RangePred& comb, std::span<const RangePred> modes, double max_r_rr,
                          double gamma3, double r_min, double r_max) noexcept {
  // COMBINED and a track with one prediction: d2_g is the statistic of the combined prediction.
  if (form == GateForm::COMBINED || modes.size() < 2)
    return !range_rejects(comb.r_hat, comb.sp_rr, max_r_rr, gamma3, r_min, r_max);
  if (form == GateForm::MODE_UNION) {
    // d2_g = min_j d2_j: the track goes only when every mode statistic is rejected.
    for (const RangePred& q : modes)
      if (!range_rejects(q.r_hat, q.sp_rr, max_r_rr, gamma3, r_min, r_max)) return true;
    return false;
  }
  // COMMON-MAX: d2_g solves the combined innovation (centre r_hat_c) with the factor of S_{j_max}. Its first pivot is
  // fl(sqrt(fl(sp_{j_max,rr} + R_i,rr))) <= fl(sqrt(fl(max_j sp_{j,rr} + max_r_rr))) whichever mode is j_max.
  double sp_max = modes[0].sp_rr;
  for (std::size_t j = 1; j < modes.size(); ++j)
    if (modes[j].sp_rr > sp_max) sp_max = modes[j].sp_rr;
  return !range_rejects(comb.r_hat, sp_max, max_r_rr, gamma3, r_min, r_max);
}

}  // namespace sim::control
