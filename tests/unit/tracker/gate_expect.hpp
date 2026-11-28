// SPDX-License-Identifier: MIT
// The gate of a detection against a live IMM track as the manager forms it (CH07 EQ-07-032, EQ-07-064): one
// IMM_PREDICT at the measurement time, gate_eval on the combined prediction and, for a mode form, on the [p; v] block of
// every mode prediction, then select_gate of the form. And the EQ-07-033 range predictions r_hat_q, S^p_{q,rr} of the
// same prediction (q = c and every mode).
// Further: the half-width of EQ-07-033, a gate statistic written out from CH03 EQ-03-027 - EQ-03-029 as a reference
// that shares no code with the library, and a filter state on the north axis whose innovation covariance is diagonal
// with chosen binary64 elements.
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "control/tracker/gate.hpp"
#include "control/tracker/imm.hpp"
#include "control/tracker/measurement.hpp"
#include "control/tracker/tracker_config.hpp"
#include "control/trackmgmt/track_manager.hpp"
#include "core/num/status.hpp"

namespace tt {

inline sim::Mat<6, 6> pv_block_of(const sim::Mat<10, 10>& p) {
  sim::Mat<6, 6> o{};
  for (int a = 0; a < 6; ++a)
    for (int b = 0; b < 6; ++b) o.m[a][b] = p.m[a][b];
  return o;
}

inline sim::Mat<3, 3> pos_block_of(const sim::Mat<6, 6>& p) {
  sim::Mat<3, 3> o{};
  for (int a = 0; a < 3; ++a)
    for (int b = 0; b < 3; ++b) o.m[a][b] = p.m[a][b];
  return o;
}

// The pair statistics of detection d against the state of the confirmed track c under the gate form `form`.
inline sim::control::PairGate expected_gate(const sim::geo::Site& site, const sim::control::Track& c,
                                            sim::control::GateForm form, const sim::core::Detection& d) {
  using namespace sim::control;
  const ImmPrediction pr = imm_predict(c.model, c.imm, d.t_meas_us);
  REQUIRE(pr.status == sim::num::Status::Ok);
  const Meas3 m = detection_meas(d);
  PairGate g{};
  const sim::Vec<3> pc{{pr.xc.v[0], pr.xc.v[1], pr.xc.v[2]}};
  g.comb = gate_eval(h_rbe(site, pc), h_jac(pc), pr.pc, m);
  REQUIRE(g.comb.status == sim::num::Status::Ok);
  if (form != GateForm::COMBINED) {
    g.n_modes = c.model.n;
    for (int j = 0; j < c.model.n; ++j) {
      const ModeEst& xm = pr.xm[static_cast<std::size_t>(j)];
      const sim::Vec<3> pj{{xm.x.v[0], xm.x.v[1], xm.x.v[2]}};
      g.mode[static_cast<std::size_t>(j)] = gate_eval(h_rbe(site, pj), h_jac(pj), pv_block_of(xm.p), m);
      REQUIRE(g.mode[static_cast<std::size_t>(j)].status == sim::num::Status::Ok);
    }
  }
  select_gate(form, std::span<const double>(pr.cbar.data(), static_cast<std::size_t>(c.model.n)), g);
  return g;
}

// The predicted measurement and the EQ-07-033 range prediction of the combined prediction and of every mode at t.
struct RangePreds {
  sim::Vec<3> zhat_c{};
  sim::control::RangePred comb{};
  int n = 0;
  std::array<sim::Vec<3>, sim::control::kMaxModes> zhat{};
  std::array<sim::control::RangePred, sim::control::kMaxModes> mode{};
};

inline RangePreds range_preds(const sim::geo::Site& site, const sim::control::Track& c, sim::Time t) {
  using namespace sim::control;
  const ImmPrediction pr = imm_predict(c.model, c.imm, t);
  REQUIRE(pr.status == sim::num::Status::Ok);
  RangePreds o{};
  const sim::Vec<3> pc{{pr.xc.v[0], pr.xc.v[1], pr.xc.v[2]}};
  o.zhat_c = h_rbe(site, pc);
  o.comb = range_pred(o.zhat_c, h_jac(pc), pr.pc);
  o.n = c.model.n;
  for (int j = 0; j < c.model.n; ++j) {
    const std::size_t uj = static_cast<std::size_t>(j);
    const ModeEst& xm = pr.xm[uj];
    const sim::Vec<3> pj{{xm.x.v[0], xm.x.v[1], xm.x.v[2]}};
    o.zhat[uj] = h_rbe(site, pj);
    o.mode[uj] = range_pred(o.zhat[uj], h_jac(pj), pv_block_of(xm.p));
  }
  return o;
}

// EQ-07-033: w = sqrt(gamma_3 (S^p_rr + R^max_rr)), the half-width of the range interval of a prediction.
inline double range_half_width(double sp_rr, double max_r_rr, double gamma3) {
  return std::sqrt(gamma3 * (sp_rr + max_r_rr));
}

// S = H U + R with U = P H^T, H = [hp 0], written out in the EQ-03-026 order (every sum from 0.0, index ascending; the
// order of CH07 EQ-07-028, no symmetrisation).
inline sim::Mat<3, 3> ref_innovation_cov(const sim::Mat<3, 3>& hp, const sim::Mat<6, 6>& pc, const sim::Mat<3, 3>& r) {
  double h[3][6] = {};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) h[i][j] = hp.m[i][j];
  double u[6][3] = {};
  for (int k = 0; k < 6; ++k)
    for (int l = 0; l < 3; ++l) {
      double acc = 0.0;
      for (int m = 0; m < 6; ++m) acc = acc + pc.m[k][m] * h[l][m];
      u[k][l] = acc;
    }
  sim::Mat<3, 3> s{};
  for (int i = 0; i < 3; ++i)
    for (int l = 0; l < 3; ++l) {
      double acc = 0.0;
      for (int k = 0; k < 6; ++k) acc = acc + h[i][k] * u[k][l];
      s.m[i][l] = acc + r.m[i][l];
    }
  return s;
}

// nu^T S^-1 nu and ln det S of a 3 x 3 S written out from CH03 EQ-03-027 (Cholesky, lower triangle of S read),
// EQ-03-028 (forward substitution) and EQ-03-029 (sums from 0.0, index ascending; the factor 2 after the sum).
struct RefStat {
  double d2;
  double ln_det;
};
inline RefStat ref_stat(const sim::Mat<3, 3>& s, const sim::Vec<3>& nu) {
  const double l00 = std::sqrt(s.m[0][0]);
  const double l10 = s.m[1][0] / l00;
  const double l20 = s.m[2][0] / l00;
  const double l11 = std::sqrt(s.m[1][1] - l10 * l10);
  const double l21 = (s.m[2][1] - l20 * l10) / l11;
  const double l22 = std::sqrt((s.m[2][2] - l20 * l20) - l21 * l21);
  const double y0 = nu.v[0] / l00;
  const double y1 = (nu.v[1] - l10 * y0) / l11;
  const double y2 = ((nu.v[2] - l20 * y0) - l21 * y1) / l22;
  const double d2 = ((0.0 + y0 * y0) + y1 * y1) + y2 * y2;
  const double ln_det = 2.0 * (((0.0 + std::log(l00)) + std::log(l11)) + std::log(l22));
  return RefStat{d2, ln_det};
}

// The manager owns its tracks as non-const objects and hands out const access (TrackManager::track). A test that
// needs a prediction with chosen binary64 values writes the filter state through this reference.
inline sim::control::Track& track_state(const sim::control::TrackManager& tm, sim::TrackId id) {
  const sim::control::Track* c = tm.track(id);
  REQUIRE(c != nullptr);
  return const_cast<sim::control::Track&>(*c);
}

// One mode of an axis state: position (0, north_m, 0), at rest, position covariance diag(var_e, var_n, var_u).
struct AxisMode {
  double north_m;
  double var_e;
  double var_n;
  double var_u;
};

// Replaces the IMM state of c by modes on the north axis of the radar, with probabilities mu and posterior time t.
// A prediction at t itself has Delta = 0: the transition matrix is the identity (EQ-07-020 with expm1(0) = 0), the
// mixing returns every mode unchanged, F = I and Q = 0. At (0, N, 0) the Jacobian rows are (0, 1, 0), (1/N, 0, 0) and
// (0, 0, 1/N), so with R diagonal S_j = diag(var_n + R_rr, var_e / N^2 + R_bb, var_u / N^2 + R_ee) with every
// off-diagonal element exactly 0, and h(x_j) = (N, 0, 0). The velocity variances are 1 and the turn-rate variance of a
// CT mode is 1e-4. The tests that use it check these properties on the prediction they gate.
inline void set_axis_state(sim::control::Track& c, std::span<const AxisMode> modes, std::span<const double> mu,
                           sim::Time t) {
  using namespace sim::control;
  REQUIRE(c.imm_ready);
  REQUIRE(static_cast<int>(modes.size()) == c.model.n);
  REQUIRE(mu.size() == modes.size());
  ImmState st{};
  for (std::size_t j = 0; j < modes.size(); ++j) {
    ModeEst e{};
    e.x.v[1] = modes[j].north_m;
    e.p.m[0][0] = modes[j].var_e;
    e.p.m[1][1] = modes[j].var_n;
    e.p.m[2][2] = modes[j].var_u;
    for (int a = 3; a < 6; ++a) e.p.m[a][a] = 1.0;
    if (c.model.kind[j] == sim::ModeId::CT) e.p.m[6][6] = 1e-4;
    st.m[j] = e;
    st.mu[j] = mu[j];
  }
  st.t_post = t;
  c.imm = st;
}

}  // namespace tt
