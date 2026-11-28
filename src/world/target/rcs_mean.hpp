// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/rcs_mean.hpp (sim_world). MDL-TGT-RCSMEAN-v1 (CH05 5.7): the DECLARED mean RCS.

namespace sim::world::target {

struct RcsMeanSpec {         // per target: the declared value target.rcs_mean_m2 (5.7.1)
  double declared_m2 = 0.0;
};

// rcs_mean_m2 of TruthState (5.1.2): the declared value, independent of aspect and query time (5.7.1).
double mean_rcs(const RcsMeanSpec& spec);

}  // namespace sim::world::target
