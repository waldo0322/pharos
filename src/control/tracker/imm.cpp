// SPDX-License-Identifier: MIT
// src/control/tracker/imm.cpp (sim_control). MDL-TRK-IMM-v1, CH07 7.4.
#include "control/tracker/imm.hpp"

#include <cmath>
#include <limits>

#include "core/linalg/linalg_var.hpp"
#include "core/num/expm.hpp"
#include "core/num/joseph.hpp"

namespace sim::control {

namespace {

using linalg::VarMat;
using linalg::VarVec;

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

VarVec est_x(ModeId m, const ModeEst& e) noexcept { return linalg::to_var(e.x, mode_dim(m)); }
VarMat est_p(ModeId m, const ModeEst& e) noexcept { return linalg::to_var(e.p, mode_dim(m), mode_dim(m)); }

ModeEst make_est(const VarVec& x, const VarMat& p) noexcept {
  ModeEst e{};
  e.x = linalg::to_vec<10>(x);
  e.p = linalg::to_mat<10, 10>(p);
  return e;
}

// Local index of union component u in mode m, or -1.
int local_of(ModeId m, int u) noexcept {
  for (int i = 0; i < mode_dim(m); ++i)
    if (union_index(m, i) == u) return i;
  return -1;
}

// EQ-07-024: estimate of mode i expressed in the space of mode j.
void to_mode(const ImmModel& model, int i, int j, const ImmState& st, VarVec& x, VarMat& p) noexcept {
  const ModeId mi = model.kind[static_cast<std::size_t>(i)];
  const ModeId mj = model.kind[static_cast<std::size_t>(j)];
  const ModeEst& ei = st.m[static_cast<std::size_t>(i)];
  const ModeEst& ej = st.m[static_cast<std::size_t>(j)];
  const int nj = mode_dim(mj);
  x = VarVec::zeros(nj);
  p = VarMat::zeros(nj, nj);
  int src[10];
  for (int a = 0; a < nj; ++a) src[a] = local_of(mi, union_index(mj, a));
  for (int a = 0; a < nj; ++a) {
    if (src[a] >= 0) {
      x.v[a] = ei.x.v[src[a]];
      for (int b = 0; b < nj; ++b)
        if (src[b] >= 0) p.m[a][b] = ei.p.m[src[a]][src[b]];  // P[C,C]; P[C,U] stays 0
    } else if (model.mixing == MixingRule::AUGMENT_OWN) {
      x.v[a] = ej.x.v[a];
      for (int b = 0; b < nj; ++b)
        if (src[b] < 0) p.m[a][b] = ej.p.m[a][b];  // P[U,U] of the destination's own posterior
    } else {
      x.v[a] = 0.0;
      p.m[a][a] = (union_index(mj, a) == 9) ? model.fill_var_omega : model.fill_var_acc;  // diag(varsigma_U)
    }
  }
}

}  // namespace

ImmModel make_imm_model(const TrackerConfig& cfg, const ClassNoise& cn, const geo::Site* site) noexcept {
  ImmModel m{};
  m.noise_time = cfg.noise;
  m.mixing = cfg.mixing;
  m.fill_var_omega = cfg.zero_fill_var_omega;
  m.fill_var_acc = cfg.zero_fill_var_acc;
  m.site = site;
  const ModeNoise cv{cn.sigma_v_cv, 0.0, 0.0};
  const ModeNoise ct{cn.sigma_v_ct, cn.sigma_omega, 0.0};
  const ModeNoise ca{0.0, 0.0, cn.sigma_a};
  switch (cfg.mode_set) {
    case ModeSet::CV_CT:
      m.n = 2;
      m.kind = {ModeId::CV, ModeId::CT, ModeId::NONE};
      m.noise = {cv, ct, ModeNoise{}};
      m.sojourn_s = {cfg.sojourn_cv_s, cfg.sojourn_ct_s, 0.0};
      break;
    case ModeSet::CV_CA:
      m.n = 2;
      m.kind = {ModeId::CV, ModeId::CA, ModeId::NONE};
      m.noise = {cv, ca, ModeNoise{}};
      m.sojourn_s = {cfg.sojourn_cv_s, cfg.sojourn_ca_s, 0.0};
      break;
    case ModeSet::CV_CT_CA:
      m.n = 3;
      m.kind = {ModeId::CV, ModeId::CT, ModeId::CA};
      m.noise = {cv, ct, ca};
      m.sojourn_s = {cfg.sojourn_cv_s, cfg.sojourn_ct_s, cfg.sojourn_ca_s};
      break;
    case ModeSet::CV:
      m.n = 1;
      m.kind = {ModeId::CV, ModeId::NONE, ModeId::NONE};
      m.noise = {ModeNoise{cfg.single_cv_sigma_mps2, 0.0, 0.0}, ModeNoise{}, ModeNoise{}};
      m.sojourn_s = {1.0, 0.0, 0.0};
      break;
  }
  return m;
}

void stationary_mu(const ImmModel& model, double* mu_out) noexcept {
  double s = 0.0;
  for (int i = 0; i < model.n; ++i) s = s + model.sojourn_s[static_cast<std::size_t>(i)];
  for (int j = 0; j < model.n; ++j) mu_out[j] = model.sojourn_s[static_cast<std::size_t>(j)] / s;
  if (model.n == 1) mu_out[0] = 1.0;
}

TransitionResult transition_matrix(const ImmModel& model, double dt) noexcept {
  TransitionResult out{num::Status::Ok, Mat<3, 3>{}};
  if (model.n == 1) {
    out.pi.m[0][0] = 1.0;
    return out;
  }
  if (model.n == 2) {
    const Mat<2, 2> p = num::ctmc2(1.0 / model.sojourn_s[0], 1.0 / model.sojourn_s[1], dt);  // EQ-07-020
    for (int i = 0; i < 2; ++i)
      for (int j = 0; j < 2; ++j) out.pi.m[i][j] = p.m[i][j];
    return out;
  }
  // n_M = 3: generator of EQ-07-019 and Pade 13 (EQ-03-032).
  // EQ-07-019: each off-diagonal rate is 1 / (2 T_i) for three modes.
  Mat<3, 3> g{};
  for (int i = 0; i < 3; ++i) {
    const double ti = model.sojourn_s[static_cast<std::size_t>(i)];
    for (int j = 0; j < 3; ++j) g.m[i][j] = (i == j) ? -1.0 / ti : 1.0 / (2.0 * ti);
  }
  const num::ExpmResult<3> e = num::expm_pade13(g, dt);
  out.status = e.status;
  out.pi = e.e;
  return out;
}

void imm_combine(const ImmModel& model, const double* w, const ModeEst* est, Vec<6>& x, Mat<6, 6>& p) noexcept {
  x = Vec<6>{};
  for (int a = 0; a < 6; ++a) {
    double s = 0.0;
    for (int j = 0; j < model.n; ++j) s = s + w[j] * est[j].x.v[a];
    x.v[a] = s;
  }
  p = Mat<6, 6>{};
  for (int a = 0; a < 6; ++a) {
    for (int b = 0; b < 6; ++b) {
      double s = 0.0;
      for (int j = 0; j < model.n; ++j) {
        const double da = est[j].x.v[a] - x.v[a];
        const double db = est[j].x.v[b] - x.v[b];
        s = s + w[j] * (est[j].p.m[a][b] + da * db);
      }
      p.m[a][b] = s;
    }
  }
}

ImmPrediction imm_predict(const ImmModel& model, const ImmState& st, Time t) {
  ImmPrediction pr{};
  if (t < st.t_post) {
    // CH07 7.12.2: prediction runs with dt = 0. The mean is the posterior mean.
    // Under DWNA the CA mode still adds the acceleration variance sigma_a^2.
    pr.backward = true;
    pr.dt = 0.0;
  } else {
    pr.dt = sim::to_seconds(t - st.t_post);
  }
  const TransitionResult tr = transition_matrix(model, pr.dt);
  if (tr.status != num::Status::Ok) {
    pr.status = tr.status;
    return pr;
  }
  const int n = model.n;
  // EQ-07-023
  for (int j = 0; j < n; ++j) {
    double s = 0.0;
    for (int i = 0; i < n; ++i) s = s + tr.pi.m[i][j] * st.mu[static_cast<std::size_t>(i)];
    pr.cbar[static_cast<std::size_t>(j)] = s;
  }
  for (int j = 0; j < n; ++j) {
    const ModeId mj = model.kind[static_cast<std::size_t>(j)];
    const int nj = mode_dim(mj);
    VarVec x0;
    VarMat p0;
    if (n == 1) {
      x0 = est_x(mj, st.m[0]);
      p0 = est_p(mj, st.m[0]);
    } else {
      // EQ-07-024, EQ-07-025: sums over i ascending, from 0.0.
      VarVec xt[kMaxModes];
      VarMat pt[kMaxModes];
      double w[kMaxModes];
      for (int i = 0; i < n; ++i) {
        to_mode(model, i, j, st, xt[i], pt[i]);
        w[i] = (tr.pi.m[i][j] * st.mu[static_cast<std::size_t>(i)]) / pr.cbar[static_cast<std::size_t>(j)];
      }
      x0 = VarVec::zeros(nj);
      for (int a = 0; a < nj; ++a) {
        double s = 0.0;
        for (int i = 0; i < n; ++i) s = s + w[i] * xt[i].v[a];
        x0.v[a] = s;
      }
      // EQ-07-025: add the spread term to each covariance entry before weighting.
      p0 = VarMat::zeros(nj, nj);
      for (int a = 0; a < nj; ++a) {
        for (int b = 0; b < nj; ++b) {
          double s = 0.0;
          for (int i = 0; i < n; ++i) {
            const double da = xt[i].v[a] - x0.v[a];
            const double db = xt[i].v[b] - x0.v[b];
            s = s + w[i] * (pt[i].m[a][b] + da * db);
          }
          p0.m[a][b] = s;
        }
      }
    }
    // EQ-07-026: x- = f_j(x0), P- = sym((F P0) F^T + Q).
    // EQ-07-026: propagate the covariance as (F P) F^T.
    VarVec xm;
    VarMat f;
    mode_transition(mj, x0, pr.dt, xm, f);
    VarMat pm = linalg::add(linalg::mul(linalg::mul(f, p0), linalg::transpose(f)),
                            mode_q(mj, pr.dt, model.noise[static_cast<std::size_t>(j)], model.noise_time));
    num::symmetrize(pm);
    pr.xm[static_cast<std::size_t>(j)] = make_est(xm, pm);
  }
  if (n == 1) pr.cbar[0] = 1.0;
  imm_combine(model, pr.cbar.data(), pr.xm.data(), pr.xc, pr.pc);
  return pr;
}

void mode_probabilities(int n, const double* cbar, const double* ln_lambda, double* mu_out) noexcept {
  double w[kMaxModes];
  double mx = -std::numeric_limits<double>::infinity();
  for (int j = 0; j < n; ++j) {
    w[j] = std::log(cbar[j]) + ln_lambda[j];
    if (w[j] > mx) mx = w[j];
  }
  double e[kMaxModes];
  double s = 0.0;
  for (int j = 0; j < n; ++j) {
    e[j] = std::exp(w[j] - mx);
    s = s + e[j];
  }
  double f[kMaxModes];
  double s2 = 0.0;
  for (int j = 0; j < n; ++j) {
    const double mt = e[j] / s;
    f[j] = mt > kMuFloor ? mt : kMuFloor;  // max(mu~, mu_floor)
    s2 = s2 + f[j];
  }
  for (int j = 0; j < n; ++j) mu_out[j] = f[j] / s2;
}

ModeUpdate mode_update(const ImmModel& model, ModeId mode, const ModeEst& pred, const MeasEntry& z) {
  ModeUpdate out{num::Status::Ok, pred, 0.0, 0.0};
  const int nj = mode_dim(mode);
  const Vec<3> pos{{pred.x.v[0], pred.x.v[1], pred.x.v[2]}};
  const Vec<3> zhat = h_rbe(*model.site, pos);  // H_j and h at x^-_j (EQ-07-028)
  const Mat<3, 3> hp = h_jac(pos);
  const UpdateTerms u = update_terms(z, zhat, hp, nj);
  const num::VarJosephResult j = num::joseph_update(est_x(mode, pred), est_p(mode, pred), u.h, u.r, u.nu);
  out.status = j.status;
  if (j.status != num::Status::Ok) return out;
  const linalg::VarInnovationStats s = linalg::innovation_stats_from_chol(j.l, u.nu);  // EQ-07-029, same factor
  out.status = s.status;
  if (s.status != num::Status::Ok) return out;
  out.est = make_est(j.x, j.p);
  out.ln_lambda = s.log_lik;
  out.nis = s.nis;
  return out;
}

ImmUpdateResult imm_update(const ImmModel& model, ImmState& st, Time t_meas, const MeasEntry& z) {
  ImmUpdateResult res{};
  const ImmPrediction pr = imm_predict(model, st, t_meas);
  res.backward = pr.backward;
  if (pr.status != num::Status::Ok) {
    res.status = pr.status;
    return res;
  }
  ImmState next = st;
  for (int j = 0; j < model.n; ++j) {
    const std::size_t uj = static_cast<std::size_t>(j);
    const ModeUpdate mu = mode_update(model, model.kind[uj], pr.xm[uj], z);
    if (mu.status != num::Status::Ok) {
      res.status = mu.status;
      return res;
    }
    next.m[uj] = mu.est;
    res.ln_lambda[uj] = mu.ln_lambda;
  }
  if (model.n == 1) {
    next.mu[0] = 1.0;
  } else {
    mode_probabilities(model.n, pr.cbar.data(), res.ln_lambda.data(), next.mu.data());
  }
  if (!pr.backward) next.t_post = t_meas;
  if (!imm_finite(model, next)) {
    res.status = num::Status::OutOfDomain;
    res.nonfinite = true;
    return res;
  }
  st = next;
  return res;
}

ImmState imm_initial_state(const ImmModel& model, const Vec<6>& x_ls, const Mat<6, 6>& p_ls, double a_m, double omega_m,
                           Time t_ref) noexcept {
  ImmState st{};
  Vec<10> su{};
  Mat<10, 10> pu{};
  for (int a = 0; a < 6; ++a) {
    su.v[a] = x_ls.v[a];
    for (int b = 0; b < 6; ++b) pu.m[a][b] = p_ls.m[a][b];
  }
  for (int a = 6; a < 9; ++a) pu.m[a][a] = a_m * a_m;
  pu.m[9][9] = omega_m * omega_m;
  for (int j = 0; j < model.n; ++j) {
    const ModeId mj = model.kind[static_cast<std::size_t>(j)];
    ModeEst e{};
    for (int a = 0; a < mode_dim(mj); ++a) {
      e.x.v[a] = su.v[union_index(mj, a)];
      for (int b = 0; b < mode_dim(mj); ++b) e.p.m[a][b] = pu.m[union_index(mj, a)][union_index(mj, b)];
    }
    st.m[static_cast<std::size_t>(j)] = e;
  }
  stationary_mu(model, st.mu.data());
  st.t_post = t_ref;
  return st;
}

Vec<3> accel_from_prediction(const ImmModel& model, const ImmPrediction& pr) noexcept {
  Vec<3> acc{};
  for (int a = 0; a < 3; ++a) {
    double s = 0.0;
    for (int j = 0; j < model.n; ++j) {
      const std::size_t uj = static_cast<std::size_t>(j);
      const ModeEst& e = pr.xm[uj];
      double aj = 0.0;
      if (model.kind[uj] == ModeId::CT) {
        const double w = e.x.v[6];
        aj = (a == 0) ? -w * e.x.v[4] : (a == 1 ? w * e.x.v[3] : 0.0);
      } else if (model.kind[uj] == ModeId::CA) {
        aj = e.x.v[6 + a];
      }
      s = s + pr.cbar[uj] * aj;
    }
    acc.v[a] = s;
  }
  return acc;
}

void to_union(ModeId mode, const ModeEst& est, Vec<10>& x, Mat<10, 10>& p) noexcept {
  for (int a = 0; a < 10; ++a) {
    x.v[a] = kNaN;
    for (int b = 0; b < 10; ++b) p.m[a][b] = kNaN;
  }
  const int n = mode_dim(mode);
  for (int a = 0; a < n; ++a) {
    x.v[union_index(mode, a)] = est.x.v[a];
    for (int b = 0; b < n; ++b) p.m[union_index(mode, a)][union_index(mode, b)] = est.p.m[a][b];
  }
}

bool imm_finite(const ImmModel& model, const ImmState& st) noexcept {
  for (int j = 0; j < model.n; ++j) {
    const std::size_t uj = static_cast<std::size_t>(j);
    if (!std::isfinite(st.mu[uj])) return false;
    const int n = mode_dim(model.kind[uj]);
    for (int a = 0; a < n; ++a) {
      if (!std::isfinite(st.m[uj].x.v[a])) return false;
      for (int b = 0; b < n; ++b)
        if (!std::isfinite(st.m[uj].p.m[a][b])) return false;
    }
  }
  return true;
}

}  // namespace sim::control
