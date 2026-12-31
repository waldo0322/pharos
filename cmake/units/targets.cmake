# SPDX-License-Identifier: MIT
# Pilot unit "targets": the sim_world target truth models of CH05 for aircraft (CH02 2.1.3 target sim_world, files
# under src/world/target/ as CH05 names them): truth state, query and the policy-independent truth grid (5.1, 5.1a),
# aircraft segment motion (5.2), the Blair T1-T6 reconstruction (5.3), random aircraft maneuvers (5.4), mean RCS
# (5.7), RCS fluctuation and correlation (5.8), lifetime and cue (5.9) and the domain rules (5.10).
# Not here: population generation (5.11).
# The unit also owns src/world/world_api.hpp, the header-only aggregate of the CH02 2.4.2 world interfaces; its test
# (test_world_api.cpp) only compiles the radar and scenario declaration headers it includes and links nothing of them.
# Allowed dependencies of sim_world: sim_core (unit kernel), sim_base (units base, num, geo) and sim_api.
pilot_unit(targets
  SOURCES
    src/world/target/truth_grid.cpp
    src/world/target/aircraft_seg.cpp
    src/world/target/blair6.cpp
    src/world/target/aircraft_rand.cpp
    src/world/target/rcs_mean.cpp
    src/world/target/rcs_fluct.cpp
    src/world/target/cue.cpp
    src/world/target/target_sim.cpp
  TESTS
    tests/unit/targets/test_truth_grid.cpp
    tests/unit/targets/test_aircraft_seg.cpp
    tests/unit/targets/test_blair6.cpp
    tests/unit/targets/test_aircraft_rand.cpp
    tests/unit/targets/test_rcs.cpp
    tests/unit/targets/test_cue_sim.cpp
    tests/unit/targets/test_world_api.cpp
  DEPS
    base num geo kernel)

# Vector data of CH05 5.12 (tests/unit/targets/data/ of the public tree: the digitized Blair XY paths of TV-TGT-009),
# copied to the ASCII build tree so the tests open them by a plain path (CH02 2.10.4: the source folder name is not
# ASCII).
set(_targets_data_dir "${CMAKE_BINARY_DIR}/targets_test_data")
foreach(_f IN ITEMS blair_XY_T1.csv blair_XY_T2.csv blair_XY_T3.csv blair_XY_T4.csv blair_XY_T5.csv blair_XY_T6.csv)
  configure_file("${CMAKE_SOURCE_DIR}/tests/unit/targets/data/${_f}" "${_targets_data_dir}/${_f}" COPYONLY)
endforeach()
target_compile_definitions(pu_targets_tests PRIVATE "PILOT_TARGETS_DATA_DIR=\"${_targets_data_dir}\"")
