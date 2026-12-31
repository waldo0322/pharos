// SPDX-License-Identifier: MIT
// src/control/tracker/gate.hpp (sim_control, internal). MDL-TRK-GATE-v1 (CH07 7.6): the statistic on the combined
// prediction (EQ-07-032), the mode-conditioned statistics and the gate statistic of the forms MODE-UNION, COMBINED and
// COMMON-MAX (EQ-07-064), and the range candidate condition of each form (EQ-07-033, REQ-TRK-013).
// The threshold gamma_3 is the key value tracker.gate.gamma; the run computes no chi^2 quantile (7.6, CH03 3.10).
#pragma once

#include <array>
#include <span>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "control/tracker/measurement.hpp"
#include "control/tracker/tracker_config.hpp"
#include "core/num/status.hpp"

namespace sim::control {

// One statistic of a prediction against a 3-D detection measurement (EQ-07-032 on the combined prediction, EQ-07-064
// on a mode prediction). A status other than Ok is a numerical failure (E-NUM), never a miss: NotPositiveDefinite for
// a pivot that is not positive, OutOfDomain with nonfinite set when an element of S, of nu or of the factor, d2 or
// ln_det is NaN or +-Inf (CH03 3.7.1 #16, 3.10.1). Then only status, nonfinite, nu and s are set.
struct GateEval {
  num::Status status = num::Status::Ok;
  bool nonfinite = false;
  double d2 = 0.0;
  Vec<3> nu{};      // 3-D innovation (bearing wrapped, EQ-07-003)
  Mat<3, 3> s{};    // S = H U + R as computed (not symmetrised; the factorisation reads its lower triangle)
  Mat<3, 3> l{};    // Cholesky factor of S
  double ln_det = 0.0;
};
// H U with U = P^- H^T, H = [hp 0] (the EQ-07-028 order): S of EQ-07-032 and EQ-07-064 before R is added. hp =
// dg_BE/dp at p^-, pc = the [p; v] block of P^- (H is zero in every other column of a mode state, so the block gives
// the S of EQ-07-028 bit for bit).
[[nodiscard]] Mat<3, 3> predicted_meas_cov(const Mat<3, 3>& hp, const Mat<6, 6>& pc) noexcept;
// zhat = g_BE(p^-); S = predicted_meas_cov(hp, pc) + m.r, element by element.
[[nodiscard]] GateEval gate_eval(const Vec<3>& zhat, const Mat<3, 3>& hp, const Mat<6, 6>& pc, const Meas3& m) noexcept;
// The same with S given directly (measurement-space test inputs, TV-TRK-027, TV-TRK-032).
[[nodiscard]] GateEval gate_eval_s(const Vec<3>& z, const Vec<3>& zhat, const Mat<3, 3>& s) noexcept;

// nu^T S^-1 nu over the components c that an update uses: the elements of the combined innovation nu and the matching
// rows and columns of its covariance S (EQ-11-021). RBE gives d2 of gate_eval_s bit for bit, R gives nu_r^2 / S_rr.
// The gate has checked nu and S. A failed pivot gives NotPositiveDefinite and a nonfinite statistic gives OutOfDomain.
struct UsedStat {
  num::Status status = num::Status::Ok;
  double d2 = 0.0;
};
[[nodiscard]] UsedStat used_statistic(const Vec<3>& nu, const Mat<3, 3>& s, MeasComps c) noexcept;

// H P^- H^T with U = P H^T, S = H U (the EQ-07-028 order without R), position block only: S^p of EQ-07-033, EQ-07-058.
[[nodiscard]] Mat<3, 3> project_pos_cov(const Mat<3, 3>& hp, const Mat<3, 3>& p_pos) noexcept;

// N(nu; 0, S) of a statistic: exp((-1/2 d2 - 1/2 ln det S) - (3/2) LN_2PI) (EQ-07-029, EQ-03-029 order).
[[nodiscard]] double gauss_density(const GateEval& g) noexcept;

// The gate statistic of one (track, detection) pair (EQ-07-064) and the values a gate record takes from it (7.6.4).
struct PairGate {
  GateEval comb{};                          // EQ-07-032: nu_c, S_c, d2_c (combined prediction or EQ-07-038)
  std::array<GateEval, kMaxModes> mode{};   // EQ-07-064: nu_j, S_j, d2_j of the mode predictions j < n_modes
  int n_modes = 0;                          // 0: no mode value (COMBINED, or a track with one prediction)
  double d2_g = 0.0;                        // gate statistic: the pair passes iff d2_g <= gamma_3
  int mode_g = -1;                          // deciding mode j_g (index of mode[]); -1: none
  Mat<3, 3> l_g{};                          // Cholesky factor of S_g, the covariance of the decision (EQ-07-034)
  double ln_det_g = 0.0;                    // ln det S_g
  double nbar = 0.0;                        // N-bar = sum_j mu-_j N(nu_j; 0, S_j), j ascending (EQ-07-044); 0 without modes
  bool nonfinite = false;                   // d2_g or nbar is NaN or +-Inf: E-NUM like a GateEval failure, not a miss
};

// EQ-07-064: sets d2_g, mode_g, l_g, ln_det_g, nbar and nonfinite from g.comb and g.mode[0 .. g.n_modes), which the
// caller has computed (status Ok). mu_pred holds the predicted mode probabilities mu-_j (EQ-07-023) of those modes.
//   COMBINED, or n_modes < 2 (one prediction): d2_g = d2_c, no deciding mode, S_g = S_c; no mode value is read.
//   MODE-UNION: j_min = argmin_j d2_j, ties to the lower index; d2_g = d2_{j_min}, S_g = S_{j_min}.
//   COMMON-MAX: j_max = argmax_j ln det S_j, ties to the lower index; d2_g = nu_c^T S_{j_max}^-1 nu_c through the
//               Cholesky factor of S_{j_max} (INF-NUM-v1 N1), S_g = S_{j_max}.
void select_gate(GateForm form, std::span<const double> mu_pred, PairGate& g) noexcept;

// The range values of one prediction q for the candidate condition: r_hat_q = g_BE(p^-_q)_r and S^p_{q,rr}, the range
// element of H_q P^-_q H_q^T before R is added (EQ-07-033).
struct RangePred {
  double r_hat = 0.0;
  double sp_rr = 0.0;
};
// The RangePred of the prediction that gate_eval(zhat, hp, pc, m) gates: r_hat = zhat_r, sp_rr = the element [0][0]
// of predicted_meas_cov(hp, pc), so that sp_rr + R_rr has the bits of that gate's S_rr.
[[nodiscard]] RangePred range_pred(const Vec<3>& zhat, const Mat<3, 3>& hp, const Mat<6, 6>& pc) noexcept;

// The range row's share of a gate statistic, with the gate's own binary64 operations: y = (r_det - r_hat) / sqrt(s_rr),
// result y * y. The statistic of a pair with this range innovation and S_rr = s_rr is never below it (gate.cpp).
[[nodiscard]] double range_term(double r_det, double r_hat, double s_rr) noexcept;

// True when no detection of a dwell can pass a gate centred at r_hat whose S_rr is at most sp_rr + max_r_rr: the
// detection ranges [r_min, r_max] lie on one side of r_hat, and range_term of the nearer end with sp_rr + max_r_rr is
// finite and above gamma3. max_r_rr = the largest R_rr of the dwell's detections. A true result is certain in
// binary64 (derivation in gate.cpp); false proves nothing.
[[nodiscard]] bool range_rejects(double r_hat, double sp_rr, double max_r_rr, double gamma3, double r_min,
                                 double r_max) noexcept;

// The candidate condition of GNN_ASSIGN (7.6.4) for the run's form: false only when no detection of the dwell can pass
// the track's gate, so removing the track leaves the gated pairs of exhaustive gating unchanged (REQ-TRK-013). comb:
// the combined prediction (or EQ-07-038); modes: the mode predictions (empty for a track with one prediction and under
// COMBINED). EQ-07-033 names the prediction and the range variance of each form:
//   COMBINED, or fewer than two modes: r_hat_c, S^p_{c,rr}.
//   MODE-UNION: every mode's own r_hat_j, S^p_{j,rr}; false when range_rejects holds for all of them.
//   COMMON-MAX: r_hat_c with max_j S^p_{j,rr} (j ascending).
[[nodiscard]] bool form_range_candidate(GateForm form, const RangePred& comb, std::span<const RangePred> modes,
                                        double max_r_rr, double gamma3, double r_min, double r_max) noexcept;

}  // namespace sim::control
