// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/scenario_api.hpp (sim_world). IScenarioResolver of the CH02 2.4.2 block (stage S3, CH10 10.3 -
// 10.5), declared at its unit as the other world interfaces are; world_api.hpp includes this header.
// core::ResolvedConfig and core::ValidationLog of the block are the config unit's core::config types.

#include <atomic>
#include <cstdint>

#include "core/config/messages.hpp"
#include "core/config/resolve.hpp"
#include "world/scenario/scenario.hpp"

namespace sim::world {

using ResolvedScenario = scenario::ResolvedScenario;  // stage S3 result (CH10 10.4.4); members implementation-defined

class IScenarioResolver {  // CH10 10.3 - 10.5 (stage S3)
 public:
  virtual ~IScenarioResolver() = default;
  virtual ResolvedScenario resolve(const core::config::ResolvedConfig& c, std::int64_t master_seed,  // M in [0, 2^63-1]
                                   std::uint32_t run_index, core::config::ValidationLog& log,
                                   const std::atomic<bool>* cancel = nullptr) const = 0;  // nullptr: never cancelled;
                                   // checked between stages and between S3 targets (CH10 Algorithm 10.1)
};

}  // namespace sim::world
