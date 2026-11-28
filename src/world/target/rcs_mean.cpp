// SPDX-License-Identifier: MIT
// src/world/target/rcs_mean.cpp (sim_world). MDL-TGT-RCSMEAN-v1 (CH05 5.7).
#include "world/target/rcs_mean.hpp"

namespace sim::world::target {

double mean_rcs(const RcsMeanSpec& spec) { return spec.declared_m2; }

}  // namespace sim::world::target
