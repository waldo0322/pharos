// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/run_static_compare.cpp: see run_static_compare.hpp.
#include "unit/gui_engine/run_static_compare.hpp"

namespace gtest {

namespace {

namespace gui = sim::gui;

template <class T>
void same(std::vector<std::string>& out, const char* what, const T& a, const T& b) {
  if (!(a == b)) out.emplace_back(what);
}

}  // namespace

std::vector<std::string> run_static_differences(const gui::RunStatic& a, const gui::RunStatic& b) {
  std::vector<std::string> d;
  same(d, "scenario_id", a.scenario_id, b.scenario_id);
  same(d, "master_seed", a.master_seed, b.master_seed);
  same(d, "run_index", a.run_index, b.run_index);
  same(d, "run_rel_path", a.run_rel_path, b.run_rel_path);
  same(d, "policy_name", a.policy_name, b.policy_name);
  same(d, "log_level", a.log_level, b.log_level);
  same(d, "exploratory_reasons", a.exploratory_reasons, b.exploratory_reasons);   // 13.2.0 EXPLORATORY indicator
  same(d, "t_end_us", a.t_end_us, b.t_end_us);
  same(d, "t_d_us", a.t_d_us, b.t_d_us);
  same(d, "k_max", a.k_max, b.k_max);
  same(d, "t_min_us", a.t_min_us, b.t_min_us);
  same(d, "t_sw_us", a.t_sw_us, b.t_sw_us);
  same(d, "radar.tau_e_us", a.radar.tau_e_us, b.radar.tau_e_us);
  same(d, "radar.r_min_m", a.radar.r_min_m, b.radar.r_min_m);
  same(d, "radar.r_max_m", a.radar.r_max_m, b.radar.r_max_m);
  same(d, "radar.r_max_long_m", a.radar.r_max_long_m, b.radar.r_max_long_m);
  same(d, "radar.eta", a.radar.eta, b.radar.eta);
  same(d, "radar.b_max_rad", a.radar.b_max_rad, b.radar.b_max_rad);
  same(d, "radar.e_max_rad", a.radar.e_max_rad, b.radar.e_max_rad);
  same(d, "radar.e_b_rad", a.radar.e_b_rad, b.radar.e_b_rad);
  same(d, "radar.alpha_f_rad", a.radar.alpha_f_rad, b.radar.alpha_f_rad);
  same(d, "radar.gate_half_m", a.radar.gate_half_m, b.radar.gate_half_m);
  same(d, "radar.bw_x", a.radar.bw_x, b.radar.bw_x);
  same(d, "radar.bw_two_way_b", a.radar.bw_two_way_b, b.radar.bw_two_way_b);
  same(d, "radar.bw_one_way_e", a.radar.bw_one_way_e, b.radar.bw_one_way_e);
  same(d, "site.lat_rad", a.site.lat_rad, b.site.lat_rad);
  same(d, "site.lon_rad", a.site.lon_rad, b.site.lon_rad);
  same(d, "site.h_m", a.site.h_m, b.site.h_m);
  same(d, "search.variant", a.search.variant, b.search.variant);
  same(d, "search.rho_s", a.search.rho_s, b.search.rho_s);
  same(d, "classes", a.classes.size(), b.classes.size());
  for (std::size_t i = 0; i < std::min(a.classes.size(), b.classes.size()); ++i) {
    same(d, "classes.name", a.classes[i].name, b.classes[i].name);
    same(d, "classes.weight", a.classes[i].weight, b.classes[i].weight);
    same(d, "classes.k_decl", a.classes[i].k_decl, b.classes[i].k_decl);
  }
  same(d, "tau_del", a.tau_del, b.tau_del);
  same(d, "targets", a.targets.size(), b.targets.size());
  for (std::size_t i = 0; i < std::min(a.targets.size(), b.targets.size()); ++i) {
    same(d, "targets.id", a.targets[i].target_id, b.targets[i].target_id);
    same(d, "targets.cls", a.targets[i].cls, b.targets[i].cls);
    same(d, "targets.label", a.targets[i].label, b.targets[i].label);
    same(d, "targets.t_spawn_us", a.targets[i].t_spawn_us, b.targets[i].t_spawn_us);
    same(d, "targets.t_end_us", a.targets[i].t_end_us, b.targets[i].t_end_us);
  }
  same(d, "target_range_max_m", a.target_range_max_m, b.target_range_max_m);
  same(d, "plugins", a.plugins.size(), b.plugins.size());
  for (std::size_t i = 0; i < std::min(a.plugins.size(), b.plugins.size()); ++i) {
    same(d, "plugins.alg_id", a.plugins[i].alg_id, b.plugins[i].alg_id);
    same(d, "plugins.variant", a.plugins[i].variant, b.plugins[i].variant);
    same(d, "plugins.short_name", a.plugins[i].short_name, b.plugins[i].short_name);
    same(d, "plugins.layers", a.plugins[i].layers, b.plugins[i].layers);
    same(d, "plugins.counter_names", a.plugins[i].counter_names, b.plugins[i].counter_names);
  }
  same(d, "models", a.models.size(), b.models.size());
  same(d, "rt_quantiles", a.rt_quantiles, b.rt_quantiles);
  same(d, "maneuver_thr_mps2", a.maneuver_thr_mps2, b.maneuver_thr_mps2);
  same(d, "gui", a.gui, b.gui);
  return d;
}

}  // namespace gtest
