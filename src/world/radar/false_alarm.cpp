// SPDX-License-Identifier: MIT
// MDL-RAD-FA-v1 (CH06 6.7): FA_SAMPLE. The draw order and the functions are normative (CH03 3.5.3); one draw per
// statement (CH03 REQ-EXE-016).
#include "world/radar/false_alarm.hpp"

#include <algorithm>
#include <cmath>

#include "core/failure.hpp"
#include "core/num/gammainv.hpp"
#include "world/radar/detect.hpp"

namespace sim::world::radar {

void fa_draw_bin(rng::Stream& st, int k_t, double eta_t, double p0, FaCandidate& c, Time t_us) {
  c.k = k_t;
  const double u = 1.0 - st.uniform01();  // (0, 1]
  double z = 0.0;
  if (k_t == 1) {
    z = eta_t - std::log(u);  // exact: Q(1, Z) = u p0
  } else {
    const num::EtaResult e = num::q_inverse(k_t, u * p0);  // INF-NUM-v1 N4, target u p0
    core::require_ok(e.status, "FA_SAMPLE Q^-1(k_t, u p0)", t_us, core::Source::SENSOR);
    z = e.eta;
  }
  c.z = z;
  if (k_t > 1) {
    std::array<double, kMaxDwellsPerLook> x{};
    for (int l = 0; l < k_t; ++l) x[static_cast<std::size_t>(l)] = st.exponential();
    double xs = x[0];
    for (int l = 1; l < k_t; ++l) xs = xs + x[static_cast<std::size_t>(l)];  // left-to-right sum
    for (int l = 0; l < k_t; ++l) c.d[static_cast<std::size_t>(l)].r = z * (x[static_cast<std::size_t>(l)] / xs);
  } else {
    c.d[0].r = z;
  }
  for (int l = 0; l < k_t; ++l) {
    FaDwell& d = c.d[static_cast<std::size_t>(l)];
    const double psi = st.phase();
    const double amp = std::sqrt(2.0 * d.r);
    d.s = Cplx{amp * std::cos(psi), amp * std::sin(psi)};
    const double a1 = st.normal();
    const double b1 = st.normal();
    d.de = Cplx{a1, b1};
    const double a2 = st.normal();
    const double b2 = st.normal();
    d.db = Cplx{a2, b2};
  }
}

void fa_sample(rng::Stream& st, const GateBins& bins, std::span<const std::int32_t> computed, int k_t, double eta_t,
               const FaWindow& win, std::vector<FaCandidate>& out, std::vector<std::int32_t>& e_scratch,
               std::vector<std::int64_t>& idx_scratch, Time t_us) {
  // E <- bins of J not in computed_bins, ascending; then the receive-window filter.
  e_scratch.clear();
  std::size_t ci = 0;
  for (std::int32_t j = bins.j_min; j <= bins.j_max; ++j) {
    while (ci < computed.size() && computed[ci] < j) ++ci;
    if (ci < computed.size() && computed[ci] == j) continue;
    const double c = bin_range_m(win.range, j, win.r_hat_m, win.dr_m);
    if (!(win.rmin_m <= c && c <= win.rmax_m)) continue;
    e_scratch.push_back(j);
  }
  const std::int64_t n_e = static_cast<std::int64_t>(e_scratch.size());
  const double p0 = q_closed(k_t, eta_t);                 // EQ-06-044 closed form
  const std::int64_t n_fa = st.binomial(n_e, p0);         // n_e Bernoulli draws
  if (n_fa == 0) return;  // choose_sorted draws nothing for N = 0; not calling it keeps the usual case allocation-free
  idx_scratch.resize(static_cast<std::size_t>(n_fa));
  st.choose_sorted(n_e, n_fa, idx_scratch.data());        // ascending positions in E
  for (std::int64_t q = 0; q < n_fa; ++q) {
    FaCandidate c{};
    c.j = e_scratch[static_cast<std::size_t>(idx_scratch[static_cast<std::size_t>(q)])];
    fa_draw_bin(st, k_t, eta_t, p0, c, t_us);
    out.push_back(c);
  }
}

}  // namespace sim::world::radar
