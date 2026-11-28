// SPDX-License-Identifier: MIT
// src/core/num/pd_series.cpp (sim_base). INF-NUM-v1 N5 PD-MIXTURE-SERIES (CH03 3.10.5).
#include "core/num/pd_series.hpp"

#include <cmath>
#include <cstddef>
#include <utility>

#include "core/num/gammainv.hpp"
#include "core/num/params.hpp"

namespace sim::num {
namespace {

// D table threshold of N_1 (3.10.5, table construction).
constexpr double kDTableP1Tol = 1e-20;

bool finite_nonneg(double x) noexcept { return std::isfinite(x) && x >= 0.0; }
bool eta_ok(double eta) noexcept { return eta >= 0.0 && eta <= kExpArgMax; }
bool shape_ok(std::int64_t m) noexcept { return m == 1 || m == 2; }  // SW1 - SW4 (CH03 3.10.5)

// sum_{j >= 0} w_j P(k + j, eta), j ascending, up to and including the first j with
// P(k + j, eta) < 1e-17 (3.10.5 computation rules). Poisson weights when poisson is true:
// w_0 = e^-X, w_{j+1} = w_j X / (j + 1). Otherwise negative binomial with shape a:
// w_0 = pow(m / (m + X), a), w_{j+1} = w_j varpi (j + a) / (j + 1), varpi = X / (m + X) (EQ-03-036 writes
// the weights with Gamma(j + a)); m and a are integers held exactly as binary64.
PdResult mixture_miss(std::int64_t k, double eta, bool poisson, double m, double a, double x) noexcept {
  double w = 0.0;
  double varpi = 0.0;
  if (poisson) {
    w = std::exp(-x);
  } else {
    const double denom = m + x;  // the denominator first
    w = std::pow(m / denom, a);
    varpi = x / denom;
  }
  double s = 0.0;
  std::int64_t j = 0;
  for (;;) {
    const double p = p_lower_unchecked(k + j, eta);
    s = s + w * p;
    const std::int64_t terms = j + 1;
    if (p < kSeriesTailTol) return {Status::Ok, 1.0 - s, s, terms};
    if (terms == kSeriesMaxTerms) return {Status::TooManyTerms, 0.0, 0.0, terms};
    const double jd = static_cast<double>(j);
    if (poisson) {
      w = w * x / (jd + 1.0);
    } else {
      w = w * varpi * (jd + a) / (jd + 1.0);
    }
    j = j + 1;
  }
}

}  // namespace

PdResult pd_nci(std::int64_t k, double eta, Fluct f, std::int64_t m, double x) noexcept {
  if (k < 1 || !eta_ok(eta) || !finite_nonneg(x)) return {Status::OutOfDomain, 0.0, 0.0, 0};
  if (f == Fluct::None) {
    if (x > kExpArgMax) return {Status::Ok, 1.0, 0.0, 0};  // SW0 cut (approximation, 3.10.5)
    return mixture_miss(k, eta, true, 0.0, 0.0, x);
  }
  if (!shape_ok(m)) return {Status::OutOfDomain, 0.0, 0.0, 0};
  const double md = static_cast<double>(m);
  const double a = (f == Fluct::Scan) ? md : static_cast<double>(k) * md;  // exact for integer k m
  return mixture_miss(k, eta, false, md, a, x);
}

PdResult pd_nci_dwells(double eta, Fluct f, std::int64_t m, std::span<const double> rbar) noexcept {
  const auto k = static_cast<std::int64_t>(rbar.size());
  if (k < 1) return {Status::OutOfDomain, 0.0, 0.0, 0};
  if (f == Fluct::Pulse) {
    for (std::size_t i = 1; i < rbar.size(); ++i)
      if (!(rbar[i] == rbar[0])) return {Status::OutOfDomain, 0.0, 0.0, 0};  // EQ-03-036 needs one R-bar
    return pd_nci(k, eta, f, m, rbar[0]);
  }
  // X-bar starts at 0.0 and adds R-bar_i in ascending i, also when every R-bar_i is equal (CH03 3.10.5).
  double xbar = 0.0;
  for (const double r : rbar) {
    if (!finite_nonneg(r)) return {Status::OutOfDomain, 0.0, 0.0, 0};
    xbar = xbar + r;
  }
  return pd_nci(k, eta, f, m, xbar);
}

PdResult miss_one_dwell(double eta, Fluct f, std::int64_t m, double s) noexcept {
  if (!eta_ok(eta) || !finite_nonneg(s)) return {Status::OutOfDomain, 0.0, 0.0, 0};
  // mu is the series sum itself, not 1 - (1 - sum), which would add a rounding (CH03 EQ-03-037).
  if (f == Fluct::None) {
    if (s > kExpArgMax) return {Status::Ok, 1.0, 0.0, 0};  // mu_0 = 0 (3.10.5)
    return mixture_miss(1, eta, true, 0.0, 0.0, s);
  }
  if (!shape_ok(m)) return {Status::OutOfDomain, 0.0, 0.0, 0};
  const double md = static_cast<double>(m);
  return mixture_miss(1, eta, false, md, md, s);
}

PdResult pd_blairor_product(double eta, Fluct f, std::int64_t m, std::span<const double> rbar) noexcept {
  if (rbar.empty() || f == Fluct::Scan) return {Status::OutOfDomain, 0.0, 0.0, 0};
  double miss = 1.0;
  std::int64_t terms = 0;
  for (const double r : rbar) {  // i ascending
    const PdResult mu = miss_one_dwell(eta, f, m, r);
    if (mu.status != Status::Ok) return mu;
    miss = miss * mu.miss;
    terms = terms + mu.terms;
  }
  return {Status::Ok, 1.0 - miss, miss, terms};
}

Status build_d_table(std::int64_t k, double eta, DTable& out) {
  if (k < 1 || !eta_ok(eta)) return Status::OutOfDomain;
  // N_1 = 1 + min{n > eta : P(1 + n, eta) < 1e-20}
  auto n = static_cast<std::int64_t>(std::floor(eta)) + 1;  // smallest integer n > eta
  while (!(p_lower_unchecked(1 + n, eta) < kDTableP1Tol)) n = n + 1;
  const std::int64_t n1 = 1 + n;
  const std::int64_t nn = k * n1;
  const auto un = static_cast<std::size_t>(nn);

  std::vector<double> p1(un);
  for (std::size_t a = 0; a < un; ++a) p1[a] = p_lower_unchecked(1 + static_cast<std::int64_t>(a), eta);
  std::vector<double> d = p1;  // D^(1)_n = P(1 + n, eta)
  std::vector<double> dn(un);
  for (std::int64_t l = 2; l <= k; ++l) {
    const double ld = static_cast<double>(l);
    const double q = 1.0 / ld;
    const double rho = (1.0 / ld) / (1.0 - 1.0 / ld);  // once per l
    for (std::size_t ni = 0; ni < un; ++ni) {
      const double nd = static_cast<double>(ni);
      double beta = std::pow(1.0 - q, nd);
      double s = 0.0;
      for (std::size_t a = 0; a <= ni; ++a) {  // a ascending
        s = s + (beta * p1[a]) * d[ni - a];
        if (a < ni) {
          const double ad = static_cast<double>(a);
          beta = beta * (nd - ad) / (ad + 1.0) * rho;  // left to right
        }
      }
      dn[ni] = s;
    }
    d.swap(dn);
  }
  std::size_t n_tr = un;  // N_tr = min{n : D_n < 1e-17}, else k N_1
  for (std::size_t i = 0; i < un; ++i) {
    if (d[i] < kSeriesTailTol) {
      n_tr = i;
      break;
    }
  }
  d.resize(n_tr);
  out.k = k;
  out.eta = eta;
  out.n1 = n1;
  out.d = std::move(d);
  return Status::Ok;
}

PdResult pd_blairor_scan(const DTable& table, std::int64_t m, double rbar) noexcept {
  if (table.k < 1 || !shape_ok(m) || !finite_nonneg(rbar)) return {Status::OutOfDomain, 0.0, 0.0, 0};
  const double md = static_cast<double>(m);
  const double x = static_cast<double>(table.k) * rbar;  // X-bar = k R-bar, one product (CH03 3.10.5)
  const double denom = md + x;
  double w = std::pow(md / denom, md);
  const double varpi = x / denom;
  double s = 0.0;
  for (std::size_t n = 0; n < table.d.size(); ++n) {
    s = s + table.d[n] * w;
    const double nd = static_cast<double>(n);
    w = w * varpi * (nd + md) / (nd + 1.0);
  }
  return {Status::Ok, 1.0 - s, s, table.n_tr()};
}

}  // namespace sim::num
