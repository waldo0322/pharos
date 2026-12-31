// SPDX-License-Identifier: MIT
// Run constants of CH13 13.3b.4 (RunStatic). build_run_static (sim_app) makes it from the resolved configuration and
// scenario, live and in replay (13.2.15). The GUI observer copies it once into storage owned by the render-side
// session, and every snapshot header points to that copy.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/gui_params.hpp"

namespace sim::gui {

struct RadarStatic {           // "Radar" row: values of the waveform radar.waveform.id
  double tau_e_us = 0.0;       // tau_e of the waveform
  double r_min_m = 0.0;        // R_min, R_max of CH04 EQ-04-037 for the shortest dwell
  double r_max_m = 0.0;
  double r_max_long_m = 0.0;   // R_max for the longest dwell
  std::vector<double> eta;     // eta table, index k - 1 (k = 1 .. k_max)
  double b_max_rad = 0.0;      // field-of-view limits B_max, E-bar_max, tilt e_b, alpha_f
  double e_max_rad = 0.0;
  double e_b_rad = 0.0;
  double alpha_f_rad = 0.0;
  double gate_half_m = 0.0;    // gate half length
  // Beamwidth table of CH06 EQ-06-027: 601 points per axis, one-way and two-way. Empty until build_run_static fills it.
  std::vector<double> bw_x;            // abscissa of the 601 points
  std::vector<double> bw_one_way_b, bw_two_way_b, bw_one_way_e, bw_two_way_e;
};

struct SiteStatic {
  double lat_rad = 0.0;
  double lon_rad = 0.0;
  double h_m = 0.0;
};

struct SearchStatic {
  std::string variant;                // search model variant token
  double rho_s = 0.0;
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

struct PluginStatic {                 // subset of PluginMeta (CH08 8.6.4) the screens show; full meta: 13.2.3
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
  std::uint32_t run_index = 0;        // rho
  std::string run_rel_path;           // run folder relative to out_root (EQ-13-006 below h<hash12>)
  std::string policy_name;            // CH08 8.6.2
  std::string log_level;              // L1, L2 or L3
  std::vector<std::string> exploratory_reasons;  // CH12 Algorithm 12.3; non-empty -> EXPLORATORY marker
  // time
  Time t_end_us = 0;                  // T_end
  Time t_d_us = 0;                    // radar.dwell_time_us, the shortest dwell
  std::int32_t k_max = 0;
  Time t_min_us = 0;                  // T_min
  Time t_sw_us = 0;                   // t_sw
  RadarStatic radar;
  SiteStatic site;
  SearchStatic search;
  std::vector<ClassStatic> classes;
  double tau_del = 0.0;               // track_mgmt.exist.tau_del (CH07 EQ-07-046)
  std::vector<TargetStatic> targets;  // TargetId order
  double target_range_max_m = 0.0;    // largest slant range of a target inside the coverage, for display scales
  std::vector<PluginStatic> plugins;  // plug-in order
  std::vector<ModelStatic> models;    // registry items used, with variants
  // Quantiles for resource metrics and maneuver thresholds for target detail labels.
  std::vector<double> rt_quantiles;              // evaluation.rt.quantiles
  std::vector<double> maneuver_thr_mps2;         // evaluation.acc.maneuver_thr_mps2
  // Built-in display values.
  GuiParams gui;
};

}  // namespace sim::gui
