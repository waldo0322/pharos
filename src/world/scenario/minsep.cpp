// SPDX-License-Identifier: MIT
// src/world/scenario/minsep.cpp (sim_world). See minsep.hpp.
#include "world/scenario/minsep.hpp"

#include <algorithm>
#include <cmath>

#include <pharos/geo.hpp>

#include "core/num/bw_table.hpp"
#include "core/time.hpp"

namespace sim::world::scenario {

MinsepParams minsep_params(const ScenarioEnv& env) {
  MinsepParams p;
  p.table = &env.minsep_table();
  p.tilt_rad = env.geo.site.tilt_rad;
  // Delta r of the run's waveform, the same for every target and job (10.5).
  p.range_sep_m = static_cast<double>(env.range_bins) * env.dr_m;
  return p;
}

bool too_close(const MinsepParams& p, double r_i, double b_i, double e_i, double r_j, double b_j, double e_j) {
  if (!(std::fabs(r_i - r_j) < p.range_sep_m)) return false;
  const double theta_b = std::max(num::bw_table_read(*p.table, b_i), num::bw_table_read(*p.table, b_j));
  if (!(std::fabs(geo::wrap_pi(b_i - b_j)) < theta_b)) return false;
  const double theta_e =
      std::max(num::bw_table_read(*p.table, e_i - p.tilt_rad), num::bw_table_read(*p.table, e_j - p.tilt_rad));
  return std::fabs(e_i - e_j) < theta_e;
}

PairViolation pair_violation(const MinsepParams& p, const TargetGrid& a, const TargetGrid& b) {
  PairViolation out;
  const std::int64_t m_first = std::max(a.m0, b.m0);
  const std::int64_t m_end =
      std::min(a.m0 + static_cast<std::int64_t>(a.size()), b.m0 + static_cast<std::int64_t>(b.size()));
  for (std::int64_t m = m_first; m < m_end; ++m) {
    const auto i = static_cast<std::size_t>(m - a.m0);
    const auto j = static_cast<std::size_t>(m - b.m0);
    if (a.cov[i] == 0 || b.cov[j] == 0) continue;
    if (!too_close(p, a.r_m[i], a.b_rad[i], a.e_rad[i], b.r_m[j], b.b_rad[j], b.e_rad[j])) continue;
    const std::int64_t t = a.time_at(i);
    if (out.first_us < 0) out.first_us = t;
    out.last_us = t;
  }
  return out;
}

MinsepIndex::MinsepIndex(MinsepParams p, std::int64_t grid_us, Time t_end_us) : p_(p), grid_us_(grid_us) {
  slots_.resize(static_cast<std::size_t>(core::ceil_div(t_end_us, grid_us)));
}

void MinsepIndex::add(const TargetGrid& g) {
  const auto idx = static_cast<std::uint32_t>(grids_.size());
  grids_.push_back(&g);
  for (std::size_t i = 0; i < g.size(); ++i) {
    if (g.cov[i] == 0) continue;
    const auto m = static_cast<std::size_t>(g.m0 + static_cast<std::int64_t>(i));
    if (m >= slots_.size()) break;
    std::vector<Entry>& slot = slots_[m];
    const double r = g.r_m[i];
    const auto at = std::upper_bound(slot.begin(), slot.end(), r, [](double x, const Entry& e) { return x < e.r; });
    slot.insert(at, Entry{r, idx});
  }
}

std::optional<Conflict> MinsepIndex::first_conflict(const TargetGrid& x) const {
  std::optional<Conflict> best;
  for (std::size_t i = 0; i < x.size(); ++i) {
    if (x.cov[i] == 0) continue;
    const auto m = static_cast<std::size_t>(x.m0 + static_cast<std::int64_t>(i));
    if (m >= slots_.size()) break;
    const std::vector<Entry>& slot = slots_[m];
    const double r = x.r_m[i];
    // Candidates with |R_i - R_k| < n_r Delta r lie in the closed window [r - D, r + D]; too_close is exact.
    auto it = std::lower_bound(slot.begin(), slot.end(), r - p_.range_sep_m,
                               [](const Entry& e, double v) { return e.r < v; });
    for (; it != slot.end() && it->r <= r + p_.range_sep_m; ++it) {
      const TargetGrid& k = *grids_[it->target];
      if (best && k.id >= best->id) continue;  // only a smaller TargetId can replace the conflict found so far
      const auto j = static_cast<std::size_t>(static_cast<std::int64_t>(m) - k.m0);
      if (too_close(p_, r, x.b_rad[i], x.e_rad[i], k.r_m[j], k.b_rad[j], k.e_rad[j]))
        best = Conflict{k.id, x.time_at(i)};  // times ascend, so this is k's first violation (no smaller id seen)
    }
  }
  return best;
}

}  // namespace sim::world::scenario
