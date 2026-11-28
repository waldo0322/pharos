// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: src/core/oracle_access.hpp is for src/control/plugin_host/ and src/app/ only (CH02 2.3.1). Remove this include from the plug-in dependency chain."
#endif
// src/core/oracle_access.hpp (sim_core) -- included only under src/control/plugin_host/ and src/app/ (CH02 2.3.1,
// checked by CH02 Algorithm 2.2). The one path from the evaluator's binding to the control software, open only when
// oracle.enabled = true (CH02 2.3.3).
#pragma once

#include <optional>

#include <pharos/types.hpp>

namespace sim::core {

class IOracleAccess {                                         // non-null only if oracle.enabled (2.3.3)
 public:
  virtual ~IOracleAccess() = default;
  virtual std::optional<Vec<3>> accel_enu_mps2(TrackId, Time t_us) const = 0;   // nullopt: no assigned target
};

}  // namespace sim::core
