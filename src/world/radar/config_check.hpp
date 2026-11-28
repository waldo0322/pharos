// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/config_check.hpp (sim_world). The E-CFG conditions that CH06 puts on the radar keys and variants:
// the reference keys whose value CH06 fixes (6.2: radar.omega0_db; 6.3: radar.waveform.id, the three waveform-table
// arrays, 1 <= k_max <= 5), the gate bin count (6.5.3, CFG_BIN_COUNT), the pattern/monopulse combination (6.4.6, CH10
// combination rule 6), the calibrated inverse's reference array shape and the ranges of the SNR-GAUSS keys (6.6.2).
// Another value of any other reference key is not
// refused: the resolver marks the run REFERENCE_CHANGED (6.2). The sensor refuses at construction a configuration this
// check refuses (E-RES INTERNAL: the configuration stage has to have refused it first).
// SPEC-GAP: CH10 validates through the registry; no per-model check function is specified. This one reports CH10
// rule tokens (CFG_RANGE, CFG_BIN_COUNT, CFG_COMBINATION) with the key, for the validator to log.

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
