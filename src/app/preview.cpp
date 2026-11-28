// SPDX-License-Identifier: MIT
// src/app/preview.cpp (sim_app). See preview.hpp.
#include "app/preview.hpp"

#include <algorithm>

namespace sim::app {

Preview build_preview(const PreviewInputs& in, std::int64_t truth_trail_every) {
  Preview out;
  const std::int64_t dg = in.grid_us > 0 ? in.grid_us : 1;
  const std::int64_t every = truth_trail_every > 0 ? truth_trail_every : 1;
  out.load_estimated = in.load_estimated;
  if (in.load_estimated) {
    out.u_scn.reserve(in.u_scn.size());
    for (std::size_t m = 0; m < in.u_scn.size(); ++m) {
      const Time t = dg * static_cast<std::int64_t>(m);
      if (t >= in.t_end_us) break;  // G = {Delta_g m : 0 <= Delta_g m < T_end}
      out.u_scn.emplace_back(t, in.u_scn[m]);
    }
  }
  out.targets.reserve(in.targets.size());
  for (const PreviewTargetInput& ti : in.targets) {
    PreviewTarget pt;
    pt.target_id = ti.target_id;
    pt.label = ti.name;
    pt.cls = ti.track_class;
    for (std::size_t j = 0; j < ti.p_enu.size(); ++j) {
      const std::int64_t m = ti.m0 + static_cast<std::int64_t>(j);
      if (m % every == 0) pt.trail.emplace_back(dg * m, ti.p_enu[j]);
    }
    // Maximal runs c_0 < ... < c_1 of consecutive grid times of G_i with i in V(t): [c_0, min(c_1 + Delta_g, t_stop)).
    std::size_t j = 0;
    while (j < ti.visible.size()) {
      if (ti.visible[j] == 0) {
        ++j;
        continue;
      }
      const std::size_t first = j;
      while (j < ti.visible.size() && ti.visible[j] != 0) ++j;
      const Time c0 = dg * (ti.m0 + static_cast<std::int64_t>(first));
      const Time c1 = dg * (ti.m0 + static_cast<std::int64_t>(j - 1));
      pt.coverage.emplace_back(c0, std::min<Time>(c1 + dg, ti.t_stop_us));
    }
    if (ti.t_cue_us >= 0) pt.t_cue_us = ti.t_cue_us;
    out.targets.push_back(std::move(pt));
  }
  std::sort(out.targets.begin(), out.targets.end(),
            [](const PreviewTarget& a, const PreviewTarget& b) { return a.target_id < b.target_id; });
  return out;
}

LoadStats load_stats(const std::vector<std::pair<Time, double>>& u_scn) {
  LoadStats s;
  if (u_scn.empty()) return s;
  double sum = 0.0;
  s.max = u_scn.front().second;
  s.t_max_us = u_scn.front().first;
  for (const auto& [t, u] : u_scn) {
    sum += u;  // grid-ordered sum (CH10 10.5.4)
    if (u > s.max) {
      s.max = u;
      s.t_max_us = t;
    }
  }
  s.mean = sum / static_cast<double>(u_scn.size());
  return s;
}

}  // namespace sim::app
