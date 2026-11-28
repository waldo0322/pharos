// SPDX-License-Identifier: MIT
// src/app/oracle_access_impl.cpp (sim_app). See oracle_access_impl.hpp.
#include "app/oracle_access_impl.hpp"

namespace sim::app {

std::optional<Vec<3>> OracleAccessImpl::accel_enu_mps2(TrackId track, Time t_us) const {
  const std::optional<world::TargetId> target = eval_.bound_target(track);
  if (!target) return std::nullopt;
  const world::TruthStateEnu s = targets_.query_enu(*target, t_us);
  // SPEC-GAP: CH02 2.3.3 gives nullopt for "no target assigned to the track" only. A bound target whose truth has
  // ended has no acceleration either; the same result is returned.
  if (!s.alive) return std::nullopt;
  return s.a_enu_mps2;
}

}  // namespace sim::app
