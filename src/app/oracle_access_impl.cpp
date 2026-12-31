// SPDX-License-Identifier: MIT
// src/app/oracle_access_impl.cpp (sim_app). See oracle_access_impl.hpp.
#include "app/oracle_access_impl.hpp"

namespace sim::app {

std::optional<Vec<3>> OracleAccessImpl::accel_enu_mps2(TrackId track, Time t_us) const {
  const std::optional<world::TargetId> target = eval_.bound_target(track);
  if (!target) return std::nullopt;
  const world::TruthStateEnu s = targets_.query_enu(*target, t_us);
  // A bound target supplies acceleration only during its lifetime (CH08 8.7).
  if (!s.alive) return std::nullopt;
  return s.a_enu_mps2;
}

}  // namespace sim::app
