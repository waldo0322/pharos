# SPDX-License-Identifier: MIT
# Pilot unit "scenario": stage S3 of the configuration resolution, the scenario side of sim_world (CH02 2.1.3
# "scenario resolver and generator"; files under src/world/scenario/, CH02 2.10.8): the per-target truth on the
# absolute check grid, the S3 rules of CH10 10.5.2 for explicit and generated aircraft, the arc template (10.3.4),
# BLAIR-PRESET expansion (10.3.2), PD-LEVEL (10.3.8), minimum separation (10.5, EQ-10-017), the generator (10.4,
# aircraft path), the load estimate (10.5.4), the resolved scenario file with origin.* / derived.* (10.4.4) and the
# run's target list. Stages S0 - S2 are the config unit's (sim_core).
# Allowed dependencies of sim_world: sim_core (units kernel, serial, registry, config), sim_base (base, num, geo),
# sim_api, and the target and radar models of the same library.
pilot_unit(scenario
  SOURCES
    src/world/scenario/tree_access.cpp
    src/world/scenario/env.cpp
    src/world/scenario/truth_grid.cpp
    src/world/scenario/minsep.cpp
    src/world/scenario/cue_level.cpp
    src/world/scenario/arc.cpp
    src/world/scenario/load_estimate.cpp
    src/world/scenario/element.cpp
    src/world/scenario/s3_messages.cpp
    src/world/scenario/target_defaults.cpp
    src/world/scenario/s3_checks.cpp
    src/world/scenario/generator.cpp
    src/world/scenario/resolver.cpp
  TESTS
    tests/unit/scenario/scenario_test_util.cpp
    tests/unit/scenario/test_cue_arc.cpp
    tests/unit/scenario/test_minsep.cpp
    tests/unit/scenario/test_generator.cpp
    tests/unit/scenario/test_load.cpp
    tests/unit/scenario/test_resolver.cpp
    tests/unit/scenario/test_rules.cpp
  DEPS
    base num geo kernel serial registry config targets radar)
# The tests read scenarios/ and presets/ of the tree; the root is passed as UTF-8 so that std::filesystem::path does
# not convert it through the ANSI code page (the tree path is not ASCII, CH02 2.10.4).
target_compile_definitions(pu_scenario_tests PRIVATE "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\"")
target_include_directories(pu_scenario_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
