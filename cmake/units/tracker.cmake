# SPDX-License-Identifier: MIT
# Unit "tracker": the sim_control tracker and track management of CH07:
# measurement model, motion models, IMM, gating and association (GNN, IPDA-PDA), initiation and confirmation,
# existence probability, P_D estimation, operational deletion, coverage exit, TrackView and the planning functions,
# plus the public header include/pharos/track_view.hpp (sim_api). TrackManagement implements control::ITrackManager,
# control::ITracker and core::IPredictService (CH02 2.4.3, 2.4.4; src/control/control_api.hpp of the unit services).
#
#   pu_tracker               sim_control part (SIM_CONTROL_TU)
#   pu_tracker_tests         Catch2: the CH07 7.14.1 vectors (test_gate: the MDL-TRK-GATE-v1 forms, TV-TRK-029 - 033,
#                            and the random cases of the reference implementation), the track-manager rules, a run through the CH02
#                            interfaces with test doubles, and the CSV row parts of CH12 12.4.2 - 12.6.1 (test_rows)
#   pu_tracker_alloc_tests   CH02 REQ-ARC-005 for the look processing: a counting global operator new, so it is a
#                            program of its own
#   pu_tracker_th            the same sources with PHAROS_TEST_HOOKS defined: the test-build copy of CH14 14.1.2 with
#                            the hooks of src/core/test_hooks.hpp (CH07 7.6 gate_bypass, the exhaustive-gating
#                            comparison of TST-TRK-013), as pu_radar_th is for the sensor. The macro is PUBLIC so that
#                            every translation unit that sees TrackManager through this copy sees the same layout. No
#                            target links both pu_tracker and pu_tracker_th.
#   pu_tracker_th_tests      Catch2 against pu_tracker_th: the gate_bypass seam through the TrackManager
#
# Allowed dependencies of sim_control (CH02 2.1.3): sim_core (kernel, records, the services headers), sim_base (base,
# num, geo) and sim_api. records gives the track/1 encoders, the row builders and the column handles of the CSV logs
# (header-only: core/records/row_builder.hpp, log_columns.hpp). Nothing from src/world/
# is included (REQ-TRK-001). Configure with
#   -Units "base;num;geo;kernel;records;services;tracker"
pilot_unit(tracker
  SOURCES
    src/control/tracker/measurement.cpp
    src/control/tracker/motion.cpp
    src/control/tracker/imm.cpp
    src/control/tracker/gate.cpp
    src/control/tracker/association.cpp
    src/control/trackmgmt/initiation.cpp
    src/control/trackmgmt/confirmation.cpp
    src/control/trackmgmt/existence.cpp
    src/control/trackmgmt/pd_estimator.cpp
    src/control/trackmgmt/deletion.cpp
    src/control/trackmgmt/coverage_exit.cpp
    src/control/trackmgmt/track_manager.cpp
    src/control/trackmgmt/track_management.cpp
    src/control/plan/expected_snr.cpp
    src/control/plan/plan_pd.cpp
  TESTS
    tests/unit/tracker/test_basic.cpp
    tests/unit/tracker/test_imm.cpp
    tests/unit/tracker/test_assoc.cpp
    tests/unit/tracker/test_gate.cpp
    tests/unit/tracker/test_exist.cpp
    tests/unit/tracker/test_pdest.cpp
    tests/unit/tracker/test_init.cpp
    tests/unit/tracker/test_delete.cpp
    tests/unit/tracker/test_pda.cpp
    tests/unit/tracker/test_manager.cpp
    tests/unit/tracker/test_manager_rules.cpp
    tests/unit/tracker/test_management.cpp
    tests/unit/tracker/test_rows.cpp
  DEPS
    base num geo kernel records services)
target_compile_definitions(pu_tracker PRIVATE SIM_CONTROL_TU)

add_executable(pu_tracker_alloc_tests tests/unit/tracker/test_alloc.cpp)
target_link_libraries(pu_tracker_alloc_tests PRIVATE pu_tracker pilot_test_main)
add_test(NAME pu_tracker_alloc_tests COMMAND pu_tracker_alloc_tests)

get_target_property(_tracker_sources pu_tracker SOURCES)
get_target_property(_tracker_links pu_tracker LINK_LIBRARIES)
add_library(pu_tracker_th STATIC ${_tracker_sources})
target_link_libraries(pu_tracker_th PUBLIC ${_tracker_links})
target_include_directories(pu_tracker_th PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(pu_tracker_th PUBLIC PHAROS_TEST_HOOKS PRIVATE SIM_CONTROL_TU)

add_executable(pu_tracker_th_tests tests/unit/tracker/test_gate_bypass.cpp)
target_link_libraries(pu_tracker_th_tests PRIVATE pu_tracker_th pilot_test_main)
add_test(NAME pu_tracker_th_tests COMMAND pu_tracker_th_tests)
