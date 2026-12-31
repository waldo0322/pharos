// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/world_stage.cpp: see world_stage.hpp.
#include "unit/gui_editor/world_stage.hpp"

#include <set>

#include <pharos/geo.hpp>

#include "world/scenario/resolver.hpp"

namespace edtest {

sim::app::ScenarioStageResult WorldScenarioStage::run(const sim::core::config::ResolvedConfig& c,
                                                      const sim::core::config::ScenarioInput& input,
                                                      const std::filesystem::path& deploy_root,
                                                      const sim::core::config::FileSource& files,
                                                      std::int64_t master_seed, std::uint32_t run_index,
                                                      const std::atomic<bool>& cancel,
                                                      sim::core::config::ValidationLog& log) const {
  namespace scn = sim::world::scenario;
  sim::app::ScenarioStageResult out;
  if (cancel.load(std::memory_order_acquire)) {
    out.cancelled = true;
    return out;
  }
  scn::ScenarioResolverOptions o;
  o.version = version_;
  o.schema = schema_;
  o.keep_grids = true;
  o.base_edf = scn::base_edf_tables(input, deploy_root, files);  // CH10 10.5.4, as the product stage
  const scn::ScenarioResolver resolver(o);
  const scn::ResolvedScenario s = resolver.resolve(c, master_seed, run_index, log, &cancel);
  if (s.cancelled || cancel.load(std::memory_order_acquire)) {
    out.cancelled = true;
    return out;
  }
  out.ok = s.ok;
  out.scenario_hash = s.scenario_hash;
  out.experimental_marks = s.experimental_marks;
  // The targets of a resolved file keep the name of their group in origin, but the file itself declares no group.
  std::set<std::string> declared;
  if (const auto* groups = c.tree.find("target_group"); groups && groups->is_array())
    for (const auto& group : groups->as_array())
      if (const auto* name = group.find("name"); name && name->is_string()) declared.insert(name->as_string());
  if (const auto* targets = s.tree.find("target"); targets && targets->is_array()) {
    for (const auto& target : targets->as_array()) {
      const auto* group = target.find_path("origin.group");
      const auto* id = target.find("id");
      if (group && group->is_string() && declared.contains(group->as_string()) && id && id->is_int())
        out.source_groups.emplace(id->as_int(), group->as_string());
    }
  }
  if (!s.ok || s.env == nullptr) return out;
  sim::app::PreviewInputs in;
  in.grid_us = scn::kCheckGridUs;
  in.t_end_us = s.env->t_end_us;
  in.load_estimated = s.load.has_value();
  if (in.load_estimated) in.u_scn = s.load_series.u;
  for (std::size_t i = 0; i < s.grids.size() && i < s.targets.size(); ++i) {
    const scn::TargetGrid& g = s.grids[i];
    const scn::ScenarioTarget& t = s.targets[i];
    sim::app::PreviewTargetInput p;
    p.target_id = static_cast<std::int64_t>(g.id);
    p.name = t.name;
    p.track_class = t.track_class;
    p.m0 = g.m0;
    p.t_stop_us = g.t_stop_us;
    p.visible = g.cov;  // on G_i the target is alive, so V(t) membership is the coverage flag (EQ-10-019)
    p.t_cue_us = g.t_cue_us;
    // Recover the trail's ENU positions from the grid's range and angles (CH04 EQ-04-010).
    p.p_enu.reserve(g.size());
    for (std::size_t j = 0; j < g.size(); ++j) {
      const sim::Vec<3> e = sim::geo::rbe_to_enu(s.env->geo.site, sim::geo::Rbe{g.r_m[j], g.b_rad[j], g.e_rad[j]});
      p.p_enu.push_back({e.v[0], e.v[1], e.v[2]});
    }
    in.targets.push_back(std::move(p));
  }
  out.preview = std::move(in);
  return out;
}

}  // namespace edtest
