// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/world_api.hpp (sim_world). The world interfaces of the CH02 2.4.2 block as one include. Each interface is
// declared at the unit that implements it and this header only includes those declaration sites; it declares nothing
// of its own (CH02 2.4.2):
//   TargetId, TargetClass, TruthEndReason                         world/ids.hpp
//   TruthState, TruthStateEnu, Lifetime, CueEvent, ITargetSim     world/target/target_api.hpp
//   TruthSidecar                                                  world/radar/truth_sidecar.hpp
//   IRadarSensor                                                  world/radar/sensor_api.hpp
//   IScenarioResolver, ResolvedScenario                           world/scenario/scenario_api.hpp
//   Cue, DwellCommand, LookReturn (messages of the block)         core/messages.hpp

#include "core/messages.hpp"
#include "world/ids.hpp"
#include "world/radar/sensor_api.hpp"
#include "world/radar/truth_sidecar.hpp"
#include "world/scenario/scenario_api.hpp"
#include "world/target/target_api.hpp"
