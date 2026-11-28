// SPDX-License-Identifier: MIT
// src/app/run_static.hpp (sim_app). RunStatic of CH13 13.3b.4: the run constants that an observer receives once at
// IRunObserver::on_run_start. build_run_static is a function of the resolved configuration and the resolved scenario
// only (CH13 13.2.15), so a live run and a replay of its two resolved files give the same constants.
//
// The members are those of the 13.3b.4 table (the GUI model src/gui/model/run_static.hpp has the same names), with
// one difference: the resolved gui.* keys are carried as the [gui] table of C, because the typed GUI parameter
// structure belongs to sim_gui, which sim_app cannot name (CH02 2.1.3).
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/toml_tree.hpp"
#include "world/scenario/scenario.hpp"

namespace sim::app {

struct UnitConfigs;

struct RadarStatic {           // values of the waveform radar.waveform.id
  double tau_e_us = 0.0;       // tau_e of the waveform
  double r_min_m = 0.0;        // R_min, R_max of CH04 EQ-04-037
  double r_max_m = 0.0;
  std::vector<double> eta;     // eta table, index k - 1 (k = 1 .. k_max)
  double b_max_rad = 0.0;      // field-of-view limits B_max, E-bar_max, tilt e_b, alpha_f
  double e_max_rad = 0.0;
  double e_b_rad = 0.0;
  double alpha_f_rad = 0.0;
  double gate_half_m = 0.0;    // track gate half length
  // Beamwidth table of CH06 EQ-06-027: 601 nodes, one-way and two-way. One table serves both axes (BE-SEPARABLE).
  std::vector<double> bw_x;    // abscissa of the 601 nodes (rad)
  std::vector<double> bw_one_way_b, bw_two_way_b, bw_one_way_e, bw_two_way_e;
};

struct SiteStatic {
  double lat_rad = 0.0;
  double lon_rad = 0.0;
  double h_m = 0.0;
};

struct SearchStatic {
  std::string variant;                // MDL-RRM-SEARCH-v1 variant token
  double rho_s = 0.0;                 // EQ-08-025
};

struct ClassStatic {
  std::string name;
  double weight = 0.0;
  std::int32_t k_decl = 0;
};

struct TargetStatic {                 // analyst view only
  std::int64_t target_id = 0;
  std::string cls;
  std::string label;
  Time t_spawn_us = -1;
  Time t_end_us = -1;
};

struct PluginStatic {
  std::string alg_id;
  std::string variant;
  std::string short_name;
  std::uint8_t layers = 0;            // bit mask L1 = 1, L2 = 2, L3 = 4
  std::vector<std::string> counter_names;
};

struct ModelStatic {
  std::string id;
  std::string variant;
};

struct RunStatic {
  // run identity
  std::string scenario_id;
  std::int64_t master_seed = 0;       // M
  std::uint32_t run_index = 0;        // r
  std::string run_rel_path;           // run folder relative to the output root (CH12 12.1.1); empty in a replay
  std::string policy_name;            // CH08 8.6.2
  std::string log_level;              // effective level token
  std::vector<std::string> exploratory_reasons;   // CH12 Algorithm 12.3 (filled by the manifest side)
  // time
  Time t_end_us = 0;
  Time t_d_us = 0;
  std::int32_t k_max = 0;
  Time t_min_us = 0;
  Time t_sw_us = 0;
  RadarStatic radar;
  SiteStatic site;
  SearchStatic search;
  std::vector<ClassStatic> classes;
  double tau_del = 0.0;               // track_mgmt.exist.tau_del
  std::vector<TargetStatic> targets;  // TargetId order
  std::vector<PluginStatic> plugins;  // plug-in order; counter_names are filled by the run (plug-in metadata)
  std::vector<ModelStatic> models;    // registry items used, with variants
  std::vector<double> rt_quantiles;         // evaluation.rt.quantiles
  std::vector<double> maneuver_thr_mps2;    // evaluation.acc.maneuver_thr_mps2
  serial::TomlValue gui;              // the [gui] table of C (every resolved gui.* key)
};

// The run constants from C, S and the unit configurations made from them (unit_config.hpp). policy_name,
// run_rel_path, log_level and the plug-ins' counter names are left for the caller: they come from the plug-in host
// and from the run specification.
RunStatic build_run_static(const core::config::ResolvedConfig& c, const world::scenario::ResolvedScenario& s,
                           const UnitConfigs& units);

// The two resolved files of a run folder (CH12 12.1.2) and the folder.
struct ResolvedRunFiles {
  std::filesystem::path run_folder;
  std::string_view config_resolved;     // bytes of config.resolved.toml
  std::string_view scenario_resolved;   // bytes of scenario.resolved.toml
};

// Replay form (CH13 13.2.15, CH02 2.4.5: replay calls the same function with the two resolved files of the run
// folder): C again from config.resolved.toml (stages S0 - S2 in memory with the M and r the file holds, CH10
// REQ-SCN-007: the resolved file gives the same run), S again by stage S3, which must reproduce scenario.resolved.toml
// byte for byte, the unit configurations, then build_run_static above. The fields the live run takes from the plug-in
// host and the run specification are left for the caller as above. nullopt and *error when a stage rejects or S
// differs.
std::optional<RunStatic> build_run_static(const ResolvedRunFiles& files, const core::config::Schema& schema,
                                          const core::registry::Registry& registry,
                                          const core::config::RegistrationTable& plugins, std::string_view version,
                                          std::string* error);

}  // namespace sim::app
