// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/config_check.hpp (sim_world). The E-CFG conditions that CH06 puts on the radar keys and variants:
// the reference keys whose value CH06 fixes (6.2: radar.omega0_db; 6.3: radar.waveform.id, the three waveform-table
// arrays, 1 <= k_max <= 5), the gate bin count (6.5.3, CFG_BIN_COUNT), the pattern/monopulse combination (6.4.6, CH10
// combination rule 6), the calibrated inverse's reference array shape and the ranges of the SNR-GAUSS keys (6.6.2).
// S1 checks the schema ranges. A permitted departure from a reference value marks the run REFERENCE_CHANGED (6.2).
// At construction the sensor treats a failed check here as E-RES INTERNAL.
// Each finding pairs a CH10 10.5.2 rule token with the affected key or model pair.

#include <string>
#include <vector>

#include "world/radar/radar_params.hpp"

namespace sim::world::radar {

struct ConfigFinding {
  const char* rule;  // CH10 10.5.2 token
  std::string key;   // configuration key or model pair
  const char* hint = "";  // recovery for an incompatible selection
};

[[nodiscard]] std::vector<ConfigFinding> check_radar_config(const RadarConfig& c);

}  // namespace sim::world::radar
