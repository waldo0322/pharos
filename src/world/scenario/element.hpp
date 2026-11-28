// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/element.hpp (sim_world). The TOML forms of target elements (CH10 10.3.1, 10.3.3): breakpoint
// arrays, the macro list, and the run form of an aircraft element of S. Checks and the run read a target only through
// aircraft_from_element, so the truth they build comes from the written field values (10.4.1 last bullet, 10.1.8
// rule 6): deg fields are converted to rad once (EQ-04-012) and in-memory intermediates are never used.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/serial/toml_tree.hpp"
#include "world/scenario/env.hpp"
#include "world/scenario/scenario.hpp"
#include "world/target/aircraft_seg.hpp"
#include "world/target/findings.hpp"

namespace sim::world::scenario {

// [[t_us, value], ...] (10.3.3): t_us an integer, the value a real.
serial::TomlValue channel_toml(const target::Channel& c);
std::optional<target::Channel> channel_from_toml(const serial::TomlValue* v);

struct MacroList {
  std::vector<target::Macro> macros;
  std::vector<std::string> errors;  // SCN_MACRO texts (10.3.3 field rules)
};
// The macro list of 10.3.3 (inline tables with type TURN, PITCH-TRI, PITCH-TRAP). n_g plateaus use the run's
// MDL-TGT-AIRSEG-v1 variant (EQ-05-016); angles are converted once (EQ-04-012).
MacroList macros_from_toml(const serial::TomlValue* list, target::AirsegVariant variant);

// The run form of an AIRCRAFT-SEGMENTS or AIRCRAFT-RANDOM element of S: TargetId, name, class, times, segments.*
// in rad, the written channels, and for AIRCRAFT-RANDOM the run's SINGER-LAT samples (TRAJECTORY stream, CH05 5.4.3)
// or the WEAVE term. Macros left in the element are expanded (SCN_MACRO findings).
ScenarioTarget aircraft_from_element(const ScenarioEnv& env, const serial::TomlValue& el, std::uint64_t master,
                                     std::uint64_t run, target::Findings& findings);

// The truth of a run-form target (MDL-TGT-TRUTHGRID-v1 grid and the node checks of CH05 5.2.3, 5.2.8, 5.10).
std::unique_ptr<target::AircraftTruth> make_truth(const ScenarioEnv& env, const ScenarioTarget& t);

}  // namespace sim::world::scenario
