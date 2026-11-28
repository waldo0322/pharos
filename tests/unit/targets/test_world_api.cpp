// SPDX-License-Identifier: MIT
// src/world/world_api.hpp, the aggregate include of the CH02 2.4.2 world interfaces: it compiles on its own and every
// type of the block is reachable through it, with the target simulation of this unit as an ITargetSim.
#include "world/world_api.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <type_traits>

#include "world/target/target_sim.hpp"

namespace sw = sim::world;

TEST_CASE("world_api.hpp reaches every interface of the CH02 2.4.2 block", "[targets][world_api]") {
  static_assert(std::is_same_v<sw::TargetId, std::uint32_t>);
  static_assert(std::is_abstract_v<sw::ITargetSim>);
  static_assert(std::is_abstract_v<sw::IRadarSensor>);
  static_assert(std::is_abstract_v<sw::IScenarioResolver>);
  static_assert(std::is_class_v<sw::TruthState> && std::is_class_v<sw::TruthStateEnu>);
  static_assert(std::is_class_v<sw::CueEvent> && std::is_class_v<sw::Lifetime>);
  static_assert(std::is_class_v<sw::TruthSidecar>);
  static_assert(std::is_class_v<sw::DwellCommand> && std::is_class_v<sw::LookReturn> && std::is_class_v<sw::Cue>);
  static_assert(std::is_base_of_v<sw::ITargetSim, sw::target::TargetSim>);
  SUCCEED();
}
