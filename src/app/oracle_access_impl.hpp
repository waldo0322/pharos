// SPDX-License-Identifier: MIT
// src/app/oracle_access_impl.hpp (sim_app). Member 7 of RunContext (CH02 2.4.6): the oracle path of CH02 2.3.3,
// built only when oracle.enabled = true. It joins the evaluator's binding pi(c) (CH11 EQ-11-003, not the swap
// counter's assignment) with the truth acceleration of the bound target.
#pragma once

#include <optional>

#include <pharos/types.hpp>

#include "core/oracle_access.hpp"
#include "eval/evaluator_api.hpp"
#include "world/target/target_api.hpp"

namespace sim::app {

class OracleAccessImpl final : public core::IOracleAccess {
 public:
  OracleAccessImpl(const eval::IEvalReadView& eval, const world::ITargetSim& targets) noexcept
      : eval_(eval), targets_(targets) {}

  // nullopt: the track has no bound target, or the target is not alive at t_us.
  std::optional<Vec<3>> accel_enu_mps2(TrackId track, Time t_us) const override;

 private:
  const eval::IEvalReadView& eval_;
  const world::ITargetSim& targets_;
};

}  // namespace sim::app
