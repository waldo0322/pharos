// SPDX-License-Identifier: MIT
// src/app/run_static.cpp (sim_app). See run_static.hpp.
#include "app/run_static.hpp"

#include <algorithm>
#include <cstddef>

#include <pharos/geo.hpp>

#include "app/unit_config.hpp"
#include "control/rrm/threshold.hpp"
#include "core/num/bw_table.hpp"
#include "log/level.hpp"
#include "world/scenario/resolver.hpp"

namespace sim::app {

RunStatic build_run_static(const core::config::ResolvedConfig& c, const world::scenario::ResolvedScenario& s,
                           const UnitConfigs& u) {
  RunStatic r;
  r.scenario_id = u.scenario_id;
  r.master_seed = u.master_seed;
  r.run_index = u.run_index;
  r.log_level = std::string(log::level_token(u.logging.level));
  r.t_end_us = u.t_end_us;
  r.t_d_us = u.rrm.dwell_us;
  r.k_max = u.rrm.max_dwells_per_look;
  r.t_min_us = u.rrm.min_revisit_us;
  r.t_sw_us = u.rrm.beam_switch_us;

  r.radar.tau_e_us = u.rrm.waveform_tau_e_s * 1.0e6;
  const std::pair<double, double> window = geo::range_window_m(u.geo, u.rrm.waveform_tau_e_s);
  r.radar.r_min_m = window.first;
  r.radar.r_max_m = window.second;
  const control::rrm::ThresholdTable eta(u.rrm.pfa, u.rrm.look_combine, u.rrm.max_dwells_per_look);
  for (int k = 1; k <= u.rrm.max_dwells_per_look; ++k) r.radar.eta.push_back(eta.track_threshold(k));
  r.radar.b_max_rad = u.geo.b_max_rad;
  r.radar.e_max_rad = u.geo.eb_max_rad;
  r.radar.e_b_rad = u.geo.site.tilt_rad;
  r.radar.alpha_f_rad = u.geo.site.face_az_rad;
  r.radar.gate_half_m = u.rrm.track_gate_half_m;
  if (s.env != nullptr && s.env->pattern != nullptr) {
    const world::radar::BeamwidthTable& one = s.env->pattern->one_way();
    const world::radar::BeamwidthTable& two = s.env->pattern->two_way();
    r.radar.bw_x.reserve(one.size());
    for (std::size_t i = 0; i < one.size(); ++i) r.radar.bw_x.push_back(static_cast<double>(i) * num::kBwTableStep);
    r.radar.bw_one_way_b.assign(one.begin(), one.end());
    r.radar.bw_two_way_b.assign(two.begin(), two.end());
    r.radar.bw_one_way_e = r.radar.bw_one_way_b;
    r.radar.bw_two_way_e = r.radar.bw_two_way_b;
  }

  r.site.lat_rad = u.geo.site.lla.lat_rad;
  r.site.lon_rad = u.geo.site.lla.lon_rad;
  r.site.h_m = u.geo.site.lla.h_m;

  r.search.variant = std::string(c.variant_of("MDL-RRM-SEARCH-v1"));
  r.search.rho_s = control::rrm::rho_search(u.rrm);

  for (std::size_t i = 0; i < u.classes.size() && i < c.classes.size(); ++i)
    r.classes.push_back(ClassStatic{c.classes[i], u.classes[i].weight, u.classes[i].dwells});
  r.tau_del = u.tracker.tau_del;

  const serial::TomlValue* elements = s.tree.find_path("target");
  for (const world::scenario::ScenarioTarget& t : s.targets) {
    TargetStatic x;
    x.target_id = static_cast<std::int64_t>(t.id);
    x.cls = t.track_class;
    if (elements != nullptr && elements->is_array() && t.element < elements->as_array().size()) {
      const serial::TomlValue* label = elements->as_array()[t.element].find_path("label");
      if (label != nullptr && label->is_string()) x.label = label->as_string();
    }
    x.t_spawn_us = t.t_spawn_us;
    x.t_end_us = t.t_stop_us;
    r.targets.push_back(std::move(x));
  }

  for (const PluginUnit& p : u.plugins) {
    PluginStatic x;
    x.alg_id = p.alg_id;
    x.variant = p.variant;
    x.short_name = p.short_name;
    for (const std::string& l : p.layers) {
      if (l == "L1") x.layers |= 1u;
      else if (l == "L2") x.layers |= 2u;
      else if (l == "L3") x.layers |= 4u;
    }
    r.plugins.push_back(std::move(x));
  }
  for (const std::string& id : c.used_items) r.models.push_back(ModelStatic{id, std::string(c.variant_of(id))});
  r.rt_quantiles = u.eval.rt_quantiles;
  r.maneuver_thr_mps2 = u.eval.maneuver_thr_mps2;
  if (const serial::TomlValue* gui = c.tree.find_path("gui")) r.gui = *gui;
  return r;
}

std::optional<RunStatic> build_run_static(const ResolvedRunFiles& files, const core::config::Schema& schema,
                                          const core::registry::Registry& registry,
                                          const core::config::RegistrationTable& plugins, std::string_view version,
                                          std::string* error) {
  namespace cfg = core::config;
  const auto refuse = [error](std::string why) -> std::optional<RunStatic> {
    if (error != nullptr) *error = std::move(why);
    return std::nullopt;
  };
  const auto first_error = [](const cfg::ValidationLog& log) {
    for (const cfg::Message& m : log.messages()) {
      if (m.error()) return m.line();
    }
    return std::string("rejected");
  };
  // S0 - S2 on the resolved file: it holds every key with M and r (CH10 10.1.8); the run folder is the deploy root.
  cfg::ResolveOptions opt;
  opt.deploy_root = files.run_folder;
  opt.plugins = plugins;
  const cfg::ResolveResult resolved =
      cfg::resolve_config(cfg::ScenarioInput{files.run_folder / "config.resolved.toml", std::string(files.config_resolved)},
                          opt, schema, registry, cfg::DiskFileSource());
  if (!resolved.config || resolved.log.has_error()) return refuse("config.resolved.toml: " + first_error(resolved.log));
  const cfg::ResolvedConfig& c = *resolved.config;
  cfg::ValidationLog log = resolved.log;
  world::scenario::ScenarioResolverOptions so;
  so.version = std::string(version);
  so.schema = &schema;
  const world::scenario::ResolvedScenario s =
      world::scenario::ScenarioResolver(so).resolve(c, c.master_seed, static_cast<std::uint32_t>(c.run_index), log);
  if (!s.ok) return refuse("stage S3: " + first_error(log));
  if (world::scenario::full_file_text(s, std::string(version)) != files.scenario_resolved) {
    return refuse("scenario.resolved.toml differs from stage S3 of config.resolved.toml");
  }
  UnitConfigs units;
  if (!build_unit_configs(c, s, registry, units, log)) return refuse("unit configurations: " + first_error(log));
  return build_run_static(c, s, units);
}

}  // namespace sim::app
