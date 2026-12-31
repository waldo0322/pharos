// SPDX-License-Identifier: MIT
// src/world/scenario/load_estimate.cpp (sim_world). See load_estimate.hpp.
#include "world/scenario/load_estimate.hpp"

#include <algorithm>
#include <cmath>

#include "core/time.hpp"

namespace sim::world::scenario {

double search_occupancy(const ScenarioEnv& env) {
  switch (env.search) {
    case SearchVariant::SCHEDULED: {
      const std::int64_t td = env.ref.dwell_time_us;
      const std::int64_t tsw = env.beam_switch_us;
      const std::int64_t c_s = td + tsw;  // C_s = t_min + t_sw: a search look has the shortest dwell
      if (env.frame_us <= 0) return 0.0;
      return static_cast<double>(env.dwells_per_frame * c_s) / static_cast<double>(env.frame_us);
    }
    case SearchVariant::RESERVED:
      if (env.block_period_us <= 0) return 0.0;
      return static_cast<double>(env.block_us) / static_cast<double>(env.block_period_us);
    case SearchVariant::NONE:
      break;
  }
  return 0.0;
}

std::size_t band_of(const EdfClassTable& t, double range_m) {
  std::size_t j = 0;
  for (std::size_t i = 0; i < t.band_edges_m.size(); ++i)
    if (t.band_edges_m[i] <= range_m) j = i;
  return std::min(j, t.period_us.empty() ? std::size_t{0} : t.period_us.size() - 1);
}

LoadSeries load_series(double rho_s, const core::DwellRule& dwell, Time t_sw_us, std::int64_t grid_us, Time t_end_us,
                       std::vector<LoadTarget> targets) {
  std::sort(targets.begin(), targets.end(),
            [](const LoadTarget& a, const LoadTarget& b) { return a.grid->id < b.grid->id; });
  const auto n = static_cast<std::size_t>(core::ceil_div(t_end_us, grid_us));  // points Delta_g m < T_end
  LoadSeries s;
  s.u.assign(n, rho_s);
  s.n_visible.assign(n, 0);
  const std::int64_t tsw = t_sw_us;
  // Sum order of 10.5.4: start at rho_s, add the targets of V(t) one by one in ascending TargetId. Adding target by
  // target over the whole series gives the same per-time order.
  for (const LoadTarget& lt : targets) {
    const TargetGrid& g = *lt.grid;
    for (std::size_t i = 0; i < g.size(); ++i) {
      if (g.cov[i] == 0) continue;
      const auto m = static_cast<std::size_t>(g.m0 + static_cast<std::int64_t>(i));
      if (m >= n) break;
      const std::size_t b = band_of(*lt.table, g.r_m[i]);
      const std::int64_t k = lt.table->k[b];
      const std::int64_t period = lt.table->period_us[b];
      const std::int64_t td = core::dwell_length_us(dwell, g.r_m[i]);
      s.u[m] += static_cast<double>(k * td + tsw) / static_cast<double>(period);
      ++s.n_visible[m];
    }
  }
  return s;
}

LoadSummary load_summary(const LoadSeries& s, std::int64_t grid_us, Time t_end_us) {
  LoadSummary out;
  const std::size_t n = s.u.size();
  if (n == 0) return out;
  double sum = 0.0;
  out.max = s.u[0];
  out.t_max_us = 0;
  for (std::size_t m = 0; m < n; ++m) {
    sum += s.u[m];
    if (s.u[m] > out.max) {
      out.max = s.u[m];
      out.t_max_us = grid_us * static_cast<std::int64_t>(m);
    }
  }
  out.mean = sum / static_cast<double>(n);
  std::vector<double> sorted = s.u;
  std::sort(sorted.begin(), sorted.end());
  // CH11 EQ-11-041 nearest rank: the ceil(p n)-th smallest value (1-based), no interpolation.
  const auto rank = [&](double p) {
    const auto r = static_cast<std::size_t>(std::ceil(p * static_cast<double>(n)));
    return sorted[std::clamp<std::size_t>(r, 1, n) - 1];
  };
  out.q10 = rank(0.1);
  out.q50 = rank(0.5);
  out.q90 = rank(0.9);
  const std::int64_t t_last = grid_us * ((t_end_us - 1) / grid_us);
  const std::int64_t times[3] = {60000000, 120000000, std::min<std::int64_t>(180000000, t_last)};
  for (std::size_t q = 0; q < 3; ++q) {
    if (times[q] >= t_end_us) continue;  // null
    out.n_cov[q] = s.n_visible[static_cast<std::size_t>(times[q] / grid_us)];
  }
  return out;
}

bool high_load(double u_max) noexcept { return u_max >= 1.0; }

}  // namespace sim::world::scenario
