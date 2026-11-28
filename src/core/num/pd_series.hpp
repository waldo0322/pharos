// SPDX-License-Identifier: MIT
// src/core/num/pd_series.hpp (sim_base, internal). INF-NUM-v1 N5 PD-MIXTURE-SERIES (CH03 3.10.5,
// EQ-03-035 - EQ-03-039): look detection probability of Swerling 0-4 and chi^2_2m targets as Poisson
// and negative-binomial mixtures of P(m, eta), for NCI and BLAIR-OR combining.
// SPEC-GAP: the spec gives no file name for N5; it is placed next to N4 in src/core/num/.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "core/num/status.hpp"

namespace sim::num {

// RCS fluctuation of the look (MDL-TGT-RCSFLUCT-v1 chooses scan or pulse and m):
//   None  = SW0 (no fluctuation)
//   Scan  = all dwells of the look share one chi^2_2m sample (SW1: m = 1, SW3: m = 2)
//   Pulse = independent sample per dwell (SW2: m = 1, SW4: m = 2)
// The shape m is 1 or 2 (CH03 3.10.5); it is not read for None. The weights of EQ-03-036 use Gamma(j + a) with
// a = m (scan) or a = k m (pulse).
enum class Fluct : std::uint8_t { None, Scan, Pulse };

struct PdResult {
  Status status;
  double pd;            // detection probability
  double miss;          // the series sum (miss probability) before 1 - miss
  std::int64_t terms;   // series terms added (0 for the X > 700 rule)
};

// NCI look Pd, EQ-03-035 (None) and EQ-03-036 (Scan, Pulse), k dwells, threshold eta = eta_k.
// x is the X of the 3.10.5 computation rule: the look's mean SNR sum X-bar for None and Scan, the
// per-dwell mean SNR R-bar for Pulse (the pulse form needs the same R-bar on every dwell).
// None with X-bar > 700 returns Pd = 1 (an approximation, 3.10.5).
// Domain: k >= 1, m in {1, 2} (Scan, Pulse), 0 <= eta <= 700, x finite and >= 0.
[[nodiscard]] PdResult pd_nci(std::int64_t k, double eta, Fluct f, std::int64_t m, double x) noexcept;

// NCI from the per-dwell mean SNRs R-bar_i (size k): X-bar = sum_i R-bar_i (i ascending) for None
// and Scan; Pulse requires all R-bar_i equal (else OutOfDomain, the E-NUM of 3.10.5).
[[nodiscard]] PdResult pd_nci_dwells(double eta, Fluct f, std::int64_t m, std::span<const double> rbar) noexcept;

// mu(s): single-dwell miss probability, EQ-03-036 with k = 1, eta_1 = eta, X-bar = s (EQ-03-037).
// None: mu_0, with mu_0 = 0 for s > 700. Scan and Pulse are the same for one dwell (a = m).
[[nodiscard]] PdResult miss_one_dwell(double eta, Fluct f, std::int64_t m, double s) noexcept;

// BLAIR-OR with per-dwell decisions and independent dwells, EQ-03-037: P_miss = prod_i mu(R-bar_i),
// product in ascending i. f is None (SW0) or Pulse (mu_m); Scan uses the D table below.
[[nodiscard]] PdResult pd_blairor_product(double eta, Fluct f, std::int64_t m, std::span<const double> rbar) noexcept;

// D^(k)_n table of EQ-03-039 for one (k, eta) pair, built once at run start (3.10.5).
struct DTable {
  std::int64_t k = 0;
  double eta = 0.0;
  std::int64_t n1 = 0;     // N_1 = 1 + min{n > eta : P(1 + n, eta) < 1e-20}
  std::vector<double> d;   // D^(k)_0 .. D^(k)_{N_tr - 1}; N_tr = d.size()
  [[nodiscard]] std::int64_t n_tr() const noexcept { return static_cast<std::int64_t>(d.size()); }
};

// Domain: k >= 1, 0 <= eta <= 700.
[[nodiscard]] Status build_d_table(std::int64_t k, double eta, DTable& out);

// BLAIR-OR, scan-type fluctuation with the same R-bar on every dwell, EQ-03-038:
// P_miss = sum_{n < N_tr} D_n w_n, w_n negative binomial with a = m and X-bar = k R-bar.
// Domain: m in {1, 2}, rbar finite and >= 0.
[[nodiscard]] PdResult pd_blairor_scan(const DTable& table, std::int64_t m, double rbar) noexcept;

}  // namespace sim::num
