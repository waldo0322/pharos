// SPDX-License-Identifier: MIT
// MDL-RAD-PDCALC-v1 (CH06 6.10), ORACLE implementation for the tests.
#include "pdcalc_oracle.hpp"

#include <array>
#include <cmath>
#include <stdexcept>

#include "core/num/gammainv.hpp"

namespace radar_oracle {
namespace {

// 16-point Gauss-Legendre and 32-point Gauss-Laguerre (alpha = 0) nodes and weights, binary64, computed offline by
// numpy (Golub-Welsch type eigen method), as EQ-06-068 asks.
inline constexpr std::array<double, 16> kGl16X{{
    -0x1.fa92c264d787ep-1, -0x1.e39f56616f9b0p-1, -0x1.bb3403514e483p-1, -0x1.82c45dda4726bp-1,
    -0x1.3c5a466d5e8b8p-1, -0x1.d50259a43a772p-2, -0x1.205cae642337cp-2, -0x1.852bd6676a9fap-4,
    0x1.852bd6676a9fap-4, 0x1.205cae642337cp-2, 0x1.d50259a43a772p-2, 0x1.3c5a466d5e8b8p-1,
    0x1.82c45dda4726bp-1, 0x1.bb3403514e483p-1, 0x1.e39f56616f9b0p-1, 0x1.fa92c264d787ep-1}};
inline constexpr std::array<double, 16> kGl16W{{
    0x1.bcddab4b7c200p-6, 0x1.fdfb1a2c12642p-5, 0x1.85c4ee79cc24ap-4, 0x1.fe7af2bad3875p-4,
    0x1.325f61bca3cc0p-3, 0x1.5a6ebbb5a75ffp-3, 0x1.75f8c77e0c010p-3, 0x1.83feae80e4dffp-3,
    0x1.83feae80e4dffp-3, 0x1.75f8c77e0c010p-3, 0x1.5a6ebbb5a75ffp-3, 0x1.325f61bca3cc0p-3,
    0x1.fe7af2bad3875p-4, 0x1.85c4ee79cc24ap-4, 0x1.fdfb1a2c12642p-5, 0x1.bcddab4b7c200p-6}};
inline constexpr std::array<double, 32> kGla32Y{{
    0x1.6c74f668c1d96p-5, 0x1.e04f39938f1a7p-3, 0x1.275d6c10d557cp-1, 0x1.128c006448926p+0,
    0x1.b8efc8152c522p+0, 0x1.43a08985b0049p+1, 0x1.bf00d83324aecp+1, 0x1.277407185e468p+2,
    0x1.79da74c517a53p+2, 0x1.d6eb8c63b6ed2p+2, 0x1.1f7440866c947p+3, 0x1.590e7d175d5ecp+3,
    0x1.987036c2a297fp+3, 0x1.ddcbe599bf31cp+3, 0x1.14ade4993c402p+4, 0x1.3db19b3dcaacbp+4,
    0x1.6a181f13f15fbp+4, 0x1.9a0ee4a558cccp+4, 0x1.cdcb2b462ee78p+4, 0x1.02c5e58180f31p+5,
    0x1.20cdd03880fb1p+5, 0x1.412a6f20a923dp+5, 0x1.6412dba445089p+5, 0x1.89cb8f995f040p+5,
    0x1.b2ab761727568p+5, 0x1.df23dbd7f5f7cp+5, 0x1.07e6c94dc3c4dp+6, 0x1.22c0219404d44p+6,
    0x1.40bff219bf7d9p+6, 0x1.62f0fd1419197p+6, 0x1.8b5173af87a39p+6, 0x1.bf016e80c3ad1p+6}};
inline constexpr std::array<double, 32> kGla32W{{
    0x1.bf5bbb6cf1b55p-4, 0x1.aefccbd2202d4p-3, 0x1.e1b7794825e9ep-3, 0x1.9135c4a972433p-3,
    0x1.0a34f078df0ffp-3, 0x1.21170d14cc870p-4, 0x1.042f7610939dap-5, 0x1.86893b789e56dp-7,
    0x1.ea0ddb6c1656fp-9, 0x1.011c9880bcae6p-10, 0x1.c29ab993f192ep-13, 0x1.48dcb3e4af951p-15,
    0x1.8e42a609150f1p-18, 0x1.8e2a49d3620d4p-21, 0x1.469d1baaace40p-24, 0x1.b468f9d247e28p-28,
    0x1.d6be379ad52a1p-32, 0x1.95a87b1ddbbb5p-36, 0x1.13d3f82e99dd1p-40, 0x1.23a29f8886582p-45,
    0x1.d712d41b443ecp-51, 0x1.1c793615bcb40p-56, 0x1.f48594e313feap-63, 0x1.3674e6023545dp-69,
    0x1.048b58d82fb9fp-76, 0x1.18556dd48f8a5p-84, 0x1.67a5d7e2628c7p-93, 0x1.f0bd9d1a628dbp-103,
    0x1.3cf43efa715c0p-113, 0x1.22e6dd1e55537p-125, 0x1.dda26da471a08p-140, 0x1.a5e5e26a8fc5fp-158}};

double clamp01(double x) { return std::fmin(std::fmax(x, 0.0), 1.0); }

double eta_or_throw(int k, double p) {
  const auto r = sim::num::q_inverse(k, p);
  if (r.status != sim::num::Status::Ok) throw std::runtime_error("eta");
  return r.eta;
}

}  // namespace

double gamma_k(Case c, int k) {
  switch (c) {
    case Case::SW0: return 0.0;
    case Case::SW1: return 1.0;
    case Case::SW2: return static_cast<double>(k);
    case Case::SW3: return 2.0;
    case Case::SW4: return 2.0 * k;
  }
  return 0.0;
}

double pd_nci_series(double xbar, int k, double eta, double K) {
  if (!(eta <= 39.24)) throw std::runtime_error("E-NUM: eta_k outside the 6.10.2 domain");  // Pfa >= 1e-12, k <= 5
  const int m_max = static_cast<int>(std::ceil(eta + 12.0 * std::sqrt(eta) + 30.0));
  double pm = std::exp(-eta);
  const bool inf = K == 0.0;
  double pj = 0.0;
  double q = 0.0;
  if (inf) {
    pj = xbar < 745.0 ? std::exp(-xbar) : 0.0;
  } else {
    q = xbar / (K + xbar);
    pj = std::pow(K / (K + xbar), K);
  }
  double fj = 0.0;
  int jcur = -1;
  double total = 0.0;
  for (int m = 0; m <= m_max; ++m) {
    // SPEC-GAP: EQ-06-065 writes pi_m = pi_{m-1} eta / m without parentheses; the order of the generator script
    // ch06_detection.py (pm *= eta / m) is used. ORACLE only, no bit rule.
    if (m > 0) pm = pm * (eta / m);
    const int j = m - k;
    double s = 1.0;
    if (j >= 0) {
      while (jcur < j) {
        jcur = jcur + 1;
        if (jcur > 0) {
          const int i = jcur - 1;
          pj = inf ? pj * xbar / (i + 1) : pj * (K + i) / (i + 1) * q;
        }
        fj = fj + pj;
      }
      s = std::fmax(0.0, 1.0 - fj);
    }
    total = total + pm * s;
  }
  return clamp01(total);
}

double p0_steady(double x, double eta) { return pd_nci_series(x, 1, eta, 0.0); }

double p1_sw1(double s, double eta) { return std::exp(-eta / (1.0 + s)); }

double p3_sw3(double s, double eta) {
  const double h = s / 2.0;
  return std::exp(-eta / (1.0 + h)) * (1.0 + eta * h / ((1.0 + h) * (1.0 + h)));
}

double pd_blair_or(double s, int k, double eta, Case c) {
  if (s == 0.0) return 1.0 - std::pow(1.0 - std::exp(-eta), k);
  switch (c) {
    case Case::SW0: return 1.0 - std::pow(1.0 - p0_steady(s, eta), k);
    case Case::SW2: return 1.0 - std::pow(1.0 - p1_sw1(s, eta), k);
    case Case::SW4: return 1.0 - std::pow(1.0 - p3_sw3(s, eta), k);
    case Case::SW1:
    case Case::SW3: break;
  }
  // EQ-06-068: 11 geometric panels of 16-point Gauss-Legendre on [0, x_c], 32-point Gauss-Laguerre tail.
  const double K = c == Case::SW1 ? 1.0 : 2.0;
  const double th = s / K;
  const double xc = eta + 10.0 * std::sqrt(eta) + 10.0;
  auto f = [&](double x) { return 1.0 - std::pow(1.0 - p0_steady(x, eta), k); };
  auto g = [&](double x) {
    if (x <= 0.0) return K == 1.0 ? 1.0 / th : 0.0;
    return std::exp((K - 1.0) * std::log(x) - x / th - K * std::log(th));  // lgamma(1) = lgamma(2) = 0
  };
  double tot = 0.0;
  double a = 0.0;
  for (int p = 1; p <= 11; ++p) {
    const double b = xc * std::ldexp(1.0, p - 11);
    for (std::size_t v = 0; v < 16; ++v) {
      const double x = 0.5 * (b - a) * kGl16X[v] + 0.5 * (b + a);
      tot = tot + 0.5 * (b - a) * kGl16W[v] * f(x) * g(x);
    }
    a = b;
  }
  const double pref = std::exp(-xc / th - K * std::log(th)) * th;
  for (std::size_t v = 0; v < 32; ++v) {
    const double x = xc + th * kGla32Y[v];
    tot = tot + pref * kGla32W[v] * f(x) * (K == 1.0 ? 1.0 : x);
  }
  return clamp01(tot);
}

double pd_look(double s, int k, double pfa, Case c, Comb comb) {
  if (comb == Comb::NCI) return pd_nci_series(k * s, k, eta_or_throw(k, pfa), gamma_k(c, k));
  const sim::num::Scalar eta = sim::world::radar::threshold_dwell(pfa);
  if (!eta.ok()) throw std::domain_error("threshold_dwell: Pfa outside (0, 1)");
  return pd_blair_or(s, k, eta.value, c);
}

double req_snr_db(double pd, int k, double pfa, Case c, Comb comb) {
  auto f = [&](double sdb) { return pd_look(std::pow(10.0, sdb / 10.0), k, pfa, c, comb); };
  double lo = -30.0;
  double hi = 80.0;
  if (f(lo) >= pd || f(hi) <= pd) throw std::runtime_error("E-NUM: no bracket");
  while (hi - lo > 1e-9) {
    const double mid = lo + 0.5 * (hi - lo);
    if (f(mid) < pd) lo = mid; else hi = mid;
  }
  return lo + 0.5 * (hi - lo);
}

}  // namespace radar_oracle
