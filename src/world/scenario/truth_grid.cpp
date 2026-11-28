// SPDX-License-Identifier: MIT
// src/world/scenario/truth_grid.cpp (sim_world). See truth_grid.hpp.
#include "world/scenario/truth_grid.hpp"

#include <algorithm>
#include <cmath>

#include "core/geo/geo_internal.hpp"
#include "core/time.hpp"

namespace sim::world::scenario {

TargetGrid build_target_grid(const ScenarioEnv& env, TargetId id, Time t_spawn_us, Time t_stop_us, const PositionFn& pos,
                             std::optional<double> r_cue_m) {
  TargetGrid g;
  g.id = id;
  g.grid_us = kCheckGridUs;
  g.t_spawn_us = t_spawn_us;
  g.t_stop_us = t_stop_us;
  g.m0 = core::ceil_div(t_spawn_us, kCheckGridUs);
  const std::int64_t m_end = core::ceil_div(t_stop_us, kCheckGridUs);  // first index with Delta_g m >= t_stop
  const std::size_t n = m_end > g.m0 ? static_cast<std::size_t>(m_end - g.m0) : 0;
  g.r_m.resize(n);
  g.b_rad.resize(n);
  g.e_rad.resize(n);
  g.cov.resize(n);
  for (std::size_t i = 0; i < n; ++i) {
    const std::int64_t t = g.time_at(i);
    const Vec<3> p = pos(t);
    const double r = std::sqrt((p.v[0] * p.v[0] + p.v[1] * p.v[1]) + p.v[2] * p.v[2]);
    if (r >= kRbeMinRangeM) {
      const geo::Rbe rbe = geo::enu_to_rbe(env.geo.site, p);
      g.r_m[i] = rbe.range_m;
      g.b_rad[i] = rbe.b_rad;
      g.e_rad[i] = rbe.e_rad;
    } else {
      g.r_m[i] = r;
      g.b_rad[i] = 0.0;
      g.e_rad[i] = 0.0;
    }
    const bool in = geo::coverage(env.geo, p, env.tau_e_s, 0.0).inside;
    g.cov[i] = in ? 1 : 0;
    if (in) g.covered = true;
    // EQ-05-060: inside the search coverage (same waveform, 10.2.3) and within R_cue (the BE range, CH05 5.9.2).
    if (r_cue_m && g.t_cue_us < 0 && in && g.r_m[i] <= *r_cue_m) g.t_cue_us = t;
  }
  return g;
}

IndexRange grid_indices(const TargetGrid& g, std::int64_t t0_us, std::int64_t t1_us) {
  IndexRange out;
  if (g.size() == 0 || t1_us < t0_us) return out;
  const std::int64_t m_a = std::max(core::ceil_div(t0_us, g.grid_us), g.m0);
  const std::int64_t m_b = std::min(core::floor_div(t1_us, g.grid_us), g.m0 + static_cast<std::int64_t>(g.size()) - 1);
  if (m_b < m_a) return out;
  out.first = static_cast<std::size_t>(m_a - g.m0);
  out.last = static_cast<std::size_t>(m_b - g.m0 + 1);
  return out;
}

}  // namespace sim::world::scenario
