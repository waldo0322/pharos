// SPDX-License-Identifier: MIT
// src/control/tracker/association.cpp (sim_control). MDL-TRK-ASSOC-v1, CH07 7.6.2 - 7.6.7.
#include "control/tracker/association.hpp"

#include <cmath>

#include "core/constants.hpp"
#include "core/num/gammainv.hpp"
#include "core/num/joseph.hpp"

namespace sim::control {

void gnn_assign(const GateMatrix& g, double gamma3, AssocCost cost, double fc, GnnWork& work, GnnResult& out) {
  out.status = num::Status::Ok;
  out.any_gated = false;
  out.pairs.clear();
  out.total_cost = 0.0;
  out.c0 = 0.0;
  out.l_max = 0.0;
  const int nt = g.n_t;
  const int nd = g.n_d;
  double l_max = 0.0;
  for (int i = 0; i < nt; ++i) {
    for (int j = 0; j < nd; ++j) {
      if (g.d2_at(i, j) <= gamma3) {
        if (cost == AssocCost::MAHAL_LOGDET && (!out.any_gated || g.ld_at(i, j) > l_max)) l_max = g.ld_at(i, j);
        out.any_gated = true;
      }
    }
  }
  if (!out.any_gated) return;
  out.l_max = (cost == AssocCost::MAHAL_LOGDET) ? l_max : 0.0;
  out.c0 = (cost == AssocCost::MAHAL) ? fc * gamma3 : 0.5 * (gamma3 + l_max);
  const int n = nt + nd;
  linalg::DynMat& cmat = work.cmat;
  cmat.resize(n, n, kCostBig);
  for (int i = 0; i < nt; ++i) {
    for (int j = 0; j < nd; ++j) {
      const double d2 = g.d2_at(i, j);
      if (d2 <= gamma3) cmat(i, j) = (cost == AssocCost::MAHAL) ? d2 : d2 + g.ld_at(i, j);
    }
    cmat(i, nd + i) = out.c0;
  }
  for (int j = 0; j < nd; ++j) {
    cmat(nt + j, j) = out.c0;
    for (int i = 0; i < nt; ++i) cmat(nt + j, nd + i) = 0.0;
  }
  out.status = num::munkres(cmat, work.row_to_col, work.ws);
  if (out.status != num::Status::Ok) return;
  double total = 0.0;
  for (int r = 0; r < n; ++r) total = total + cmat(r, work.row_to_col[static_cast<std::size_t>(r)]);
  out.total_cost = total;
  for (int i = 0; i < nt; ++i) {
    const int c = work.row_to_col[static_cast<std::size_t>(i)];
    if (c < nd && g.d2_at(i, c) <= gamma3) out.pairs.push_back(GnnPair{i, c});
  }
}

double logdet_ratio(const Mat<3, 3>& l_s, const Mat<3, 3>& l_r) noexcept {
  // 7.6.2: ln(|S_g| / |R_j|), each determinant the product from 1 of the squared Cholesky diagonal in ascending i.
  double ps = 1.0;
  double pr = 1.0;
  for (int i = 0; i < 3; ++i) {
    ps = ps * (l_s.m[i][i] * l_s.m[i][i]);
    pr = pr * (l_r.m[i][i] * l_r.m[i][i]);
  }
  const double q = ps / pr;
  const auto usable = [](double x) { return x != 0.0 && std::isfinite(x); };
  if (usable(ps) && usable(pr) && usable(q)) return std::log(q);
  // A product or the quotient zero or not finite: 2 sum ln L_S,ii - 2 sum ln L_R,ii, each sum in ascending i.
  double ls = 0.0;
  double lr = 0.0;
  for (int i = 0; i < 3; ++i) ls = ls + std::log(l_s.m[i][i]);
  for (int i = 0; i < 3; ++i) lr = lr + std::log(l_r.m[i][i]);
  return 2.0 * ls - 2.0 * lr;
}

FaDensity fa_density(std::int64_t k_st, double eta_st, double dr_m, double db, double de, double km_b,
                     double km_e) noexcept {
  FaDensity out{num::Status::Ok, 0.0, 0.0, 0.0, 0.0};
  if (k_st < 1 || !(eta_st >= 0.0) || !(dr_m > 0.0)) {
    out.status = num::Status::OutOfDomain;
    return out;
  }
  // Q(k, eta) = e^-eta S, S = sum_{i<k} eta^i / i!, t_last = eta^(k-1) / (k-1)! (INF-NUM-v1 N4 ln_q_parts).
  // SPEC-GAP: EQ-07-036 gives no order for eta^k e^-eta / ((k-1)! Q); it equals eta * t_last / S, used here
  // (exact eta for k = 1).
  const num::LnQParts q = num::ln_q_parts(k_st, eta_st);
  const double qv = (k_st == 1) ? std::exp(-eta_st) : std::exp(q.ln_q);
  const double kd_ = static_cast<double>(k_st);
  out.rbar_fa = kd_ + (eta_st * q.t_last) / q.s_sum;
  const double num_ = 1.0 + kd_ / (2.0 * out.rbar_fa);
  const double root = std::sqrt(2.0 * out.rbar_fa);
  out.sigma_b = num_ / (km_b * root);
  out.sigma_e = num_ / (km_e * root);
  const double c = std::sqrt(sim::constants::TWO_PI);
  // SPEC-GAP: the normal density is evaluated as exp(-0.5 (x/s)^2) / (s sqrt(2 pi)); no order is given.
  const double nb = std::exp(-0.5 * ((db / out.sigma_b) * (db / out.sigma_b))) / (out.sigma_b * c);
  const double ne = std::exp(-0.5 * ((de / out.sigma_e) * (de / out.sigma_e))) / (out.sigma_e * c);
  out.rho = ((qv / dr_m) * nb) * ne;
  return out;
}

void pda_mode(const linalg::VarVec& xm, const linalg::VarMat& pm, const linalg::VarMat& h, std::span<const PdaHypIn> hyp,
              double pd, double pg, PdaWork& work, PdaModeOut& out) {
  using linalg::VarMat;
  using linalg::VarVec;
  const std::size_t m = hyp.size();
  out.status = num::Status::Ok;
  out.d_out_of_range = false;
  out.d = 0.0;
  out.b0 = 0.0;
  out.beta.resize(m);
  out.d2.resize(m);
  out.n_ij.resize(m);
  out.x_hyp.resize(m);
  work.a.resize(m);
  work.p_hyp.resize(m);
  const double a0 = 1.0 - pd * pg;
  for (std::size_t e = 0; e < m; ++e) {
    const VarMat u = linalg::mul(pm, linalg::transpose(h));
    const VarMat s = linalg::add(linalg::mul(h, u), hyp[e].r);  // no symmetrisation
    VarMat lc;
    out.status = linalg::cholesky(s, lc);
    if (out.status != num::Status::Ok) return;
    const linalg::VarInnovationStats st = linalg::innovation_stats_from_chol(lc, hyp[e].nu);
    out.status = st.status;
    if (out.status != num::Status::Ok) return;
    const double ln_n = (-0.5 * st.nis - 0.5 * st.ln_det) - 1.5 * sim::constants::LN_2PI;
    out.d2[e] = st.nis;
    out.n_ij[e] = std::exp(ln_n);
    work.a[e] = (pd * out.n_ij[e]) / hyp[e].rho;
    if (hyp[e].domain_warn) {
      out.x_hyp[e] = xm;
      work.p_hyp[e] = pm;
    } else {
      const num::VarJosephResult j = num::joseph_update(xm, pm, h, hyp[e].r, hyp[e].nu);
      out.status = j.status;
      if (j.status != num::Status::Ok) return;
      out.x_hyp[e] = j.x;
      work.p_hyp[e] = j.p;
    }
  }
  double d = a0;
  for (std::size_t e = 0; e < m; ++e) d = d + work.a[e];
  out.d = d;
  if (!(d > 0.0 && std::isfinite(d))) {  // E-NUM unless 0 < D < inf
    out.status = num::Status::OutOfDomain;
    out.d_out_of_range = true;
    return;
  }
  out.b0 = a0 / d;
  for (std::size_t e = 0; e < m; ++e) out.beta[e] = work.a[e] / d;
  const int n = xm.n;
  out.x = VarVec::zeros(n);
  for (int i = 0; i < n; ++i) out.x.v[i] = out.b0 * xm.v[i];
  for (std::size_t e = 0; e < m; ++e)
    for (int i = 0; i < n; ++i) out.x.v[i] = out.x.v[i] + out.beta[e] * out.x_hyp[e].v[i];
  out.p = VarMat::zeros(n, n);
  {
    const VarVec dv = linalg::sub(xm, out.x);
    for (int i = 0; i < n; ++i)
      for (int j = 0; j < n; ++j) out.p.m[i][j] = out.b0 * (pm.m[i][j] + dv.v[i] * dv.v[j]);
  }
  for (std::size_t e = 0; e < m; ++e) {
    const VarVec dv = linalg::sub(out.x_hyp[e], out.x);
    for (int i = 0; i < n; ++i)
      for (int j = 0; j < n; ++j)
        out.p.m[i][j] = out.p.m[i][j] + out.beta[e] * (work.p_hyp[e].m[i][j] + dv.v[i] * dv.v[j]);
  }
  num::symmetrize(out.p);
}

}  // namespace sim::control
