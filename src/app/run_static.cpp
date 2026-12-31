// SPDX-License-Identifier: MIT
// src/app/run_static.cpp (sim_app). See run_static.hpp.
#include "app/run_static.hpp"

#include <algorithm>
#include <cstddef>

#include <pharos/geo.hpp>

#include "app/unit_config.hpp"
#include "control/rrm/threshold.hpp"
#include "core/config/hash.hpp"
#include "core/config/writer.hpp"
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
  r.t_d_us = u.rrm.dwell.shortest_us;
  r.k_max = u.rrm.max_dwells_per_look;
  r.t_min_us = u.rrm.min_revisit_us;
  r.t_sw_us = u.rrm.beam_switch_us;

  r.radar.tau_e_us = u.rrm.waveform_tau_e_s * 1.0e6;
  const auto window = [&u](Time dwell_us) {
    geo::GeoConfig g = u.geo;
    g.td_s = to_seconds(dwell_us);
    return geo::range_window_m(g, u.rrm.waveform_tau_e_s);
  };
  r.radar.r_min_m = window(u.rrm.dwell.shortest_us).first;
  r.radar.r_max_m = window(u.rrm.dwell.shortest_us).second;
  r.radar.r_max_long_m = window(u.rrm.dwell.longest_us).second;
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
    r.target_range_max_m = std::max(r.target_range_max_m, t.covered_range_max_m);
    r.targets.push_back(std::move(x));
  }

  for (const PluginUnit& p : u.plugins) {
    PluginStatic x;
    x.alg_id = p.alg_id;
    x.variant = p.variant;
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

namespace {

// A saved scenario must agree with S3 on every stored value. Two differences are accepted: the declaration of an
// item's sole variant, and a setting that S2 supplies now although the saved configuration lacks it, as with the
// default of a later version. A value that only S3 computes, such as the motion of a target, must be present.
// config: the saved configuration, now: the same configuration after S2.
bool matches_scenario(const serial::TomlValue& saved, const serial::TomlValue& current,
                      const serial::TomlValue* config, const serial::TomlValue* now,
                      const core::registry::Registry& registry, const serial::TomlValue* models) {
  if (saved.kind() != current.kind()) return false;
  if (saved.is_table()) {
    for (const auto& m : saved.as_table()) {
      const auto* value = current.find(m.key);
      if (!value) {
        const auto* entry = &saved == models ? registry.find(m.key) : nullptr;
        if (!entry || entry->status != core::registry::Status::kActive || entry->variants.size() != 1 ||
            !m.value.is_string() || m.value.as_string() != entry->default_variant) return false;
      } else if (!matches_scenario(m.value, *value, config ? config->find(m.key) : nullptr,
                                   now ? now->find(m.key) : nullptr, registry, models)) {
        return false;
      }
    }
    for (const auto& m : current.as_table())
      if (!saved.find(m.key) && (!now || !now->find(m.key) || (config && config->find(m.key)))) return false;
    return true;
  }
  if (saved.is_array()) {
    if (saved.as_array().size() != current.as_array().size()) return false;
    const auto element = [](const serial::TomlValue* list, std::size_t i) {
      return list && list->is_array() && i < list->as_array().size() ? &list->as_array()[i] : nullptr;
    };
    for (std::size_t i = 0; i < saved.as_array().size(); ++i) {
      if (!matches_scenario(saved.as_array()[i], current.as_array()[i], element(config, i), element(now, i), registry,
                            models)) return false;
    }
    return true;
  }
  if (saved.is_string()) return saved.as_string() == current.as_string();
  if (saved.is_int()) return saved.as_int() == current.as_int();
  if (saved.is_float()) return saved.as_float() == current.as_float();
  return saved.as_bool() == current.as_bool();
}

}  // namespace

std::optional<RunStatic> build_run_static(const ResolvedRunFiles& files, const core::config::Schema& schema,
                                          const core::registry::Registry& registry,
                                          const core::config::RegistrationTable& plugins, std::string_view version,
                                          std::string* error) {
  namespace cfg = core::config;
  const auto refuse = [error](std::string why) -> std::optional<RunStatic> {
    if (error != nullptr) *error = std::move(why);
    return std::nullopt;
  };
  const auto refuse_setting = [&refuse](const cfg::ValidationLog& log) {
    std::string why = "rejected";
    for (const cfg::Message& m : log.messages()) {
      if (!m.error()) continue;
      why = m.text;
      // Give the reason without the number of the rule ("X28: ...").
      if (why.size() > 1 && why[0] == 'X' && why[1] >= '0' && why[1] <= '9')
        if (const auto end = why.find(": "); end != why.npos) why.erase(0, end + 2);
      if (m.path != "-") why = m.path + (m.value == "-" ? "" : " = " + m.value) + " is refused: " + why;
      break;
    }
    return refuse("config.resolved.toml: " + why);
  };
  const auto mismatch = "scenario.resolved.toml differs from stage S3 of config.resolved.toml";
  auto config = serial::parse_toml(files.config_resolved);
  auto saved = serial::parse_toml(files.scenario_resolved);
  if (!config.ok()) {
    const auto& issue = config.issues.front();
    return refuse("config.resolved.toml:" + std::to_string(issue.pos.line) + ": " + issue.detail);
  }
  if (!saved.ok()) return refuse(mismatch);
  const std::string source_hash = cfg::config_hash(config.root, cfg::hash_exclusions(schema));

  // An archived scheduling choice is display data only. Accept it only when both files and the
  // manifest agree, and keep it out of the resolver that sets up the current models.
  std::vector<ModelStatic> archived;
  if (files.models && files.models->is_array()) {
    for (const auto& model : files.models->as_array()) {
      const auto* id = model.find("id");
      const auto* variant = model.find("variant");
      if (!id || !id->is_string() || !variant || !variant->is_string()) continue;
      const auto& key = id->as_string();
      if (key != "MDL-RRM-OVERLOAD-v1" && key != "MDL-RRM-RELOOK-v1") continue;
      const auto* entry = registry.find(key);
      if (!entry || entry->find_variant(variant->as_string())) continue;
      for (auto* tree : {&config.root, &saved.root}) {
        auto* models = tree->find("models");
        const auto* v = models ? models->find(key) : nullptr;
        if (!v || !v->is_string() || v->as_string() != variant->as_string()) return refuse(mismatch);
        models->erase(key);
      }
      archived.push_back({key, variant->as_string()});
    }
  }
  const auto input = archived.empty() ? std::string(files.config_resolved) : cfg::write_canonical(config.root, version);
  // S0 - S2 on the resolved file: it holds every key with M and r (CH10 10.1.8); the run folder is the deploy root.
  cfg::ResolveOptions opt;
  opt.deploy_root = files.run_folder;
  opt.plugins = plugins;
  const cfg::ResolveResult resolved =
      cfg::resolve_config(cfg::ScenarioInput{files.run_folder / "config.resolved.toml", input},
                          opt, schema, registry, cfg::DiskFileSource());
  if (!resolved.config || resolved.log.has_error()) return refuse_setting(resolved.log);
  const cfg::ResolvedConfig& c = *resolved.config;
  cfg::ValidationLog log = resolved.log;
  world::scenario::ScenarioResolverOptions so;
  so.version = std::string(version);
  so.schema = &schema;
  world::scenario::ResolvedScenario s =
      world::scenario::ScenarioResolver(so).resolve(c, c.master_seed, static_cast<std::uint32_t>(c.run_index), log);
  if (!s.ok) return refuse_setting(log);
  // The saved configuration includes the model declarations used to compute its source hash.
  // A FULL input without assignments can also retain its own source hash.
  const auto* from = saved.root.find_path("meta.resolved_from");
  const auto* retained = c.find("meta.resolved_from");
  if (from && from->is_string() &&
      (from->as_string() == source_hash || (retained && retained->is_string() && !retained->as_string().empty() &&
                                           from->as_string() == retained->as_string()))) {
    s.tree.find("meta")->set("resolved_from", *from);
  }
  if (!matches_scenario(saved.root, s.tree, &config.root, &c.tree, registry, saved.root.find("models")))
    return refuse(mismatch);
  UnitConfigs units;
  if (!build_unit_configs(c, s, registry, units, log)) return refuse_setting(log);
  RunStatic result = build_run_static(c, s, units);
  for (const auto& choice : archived)
    for (auto& model : result.models)
      if (model.id == choice.id) model.variant = choice.variant;
  return result;
}

}  // namespace sim::app
