# SPDX-License-Identifier: MIT
# Unit "campaign": INF-CAMPAIGN-v1 (CH10 10.8) and its execution (CH03 Algorithm 3.9), part of sim_app:
#   src/app/campaign_file.*    campaign file S0 / S1, CFG_CAMPAIGN, CFG_CAMPAIGN_CONFLICT, cells (EQ-10-020), [[exclude]],
#                              run numbers and IDs (EQ-10-021), H_cdef, the t1_double rule (10.8.5)
#   src/app/campaign.*         every cell through S2, the campaign S2 rules, CFG_FAIRNESS, CFG_CAMPDUP, resume
#                              (CH12 Algorithm 12.2), the worker threads over run_one, the two-stage rule (EQ-10-022),
#                              the batch files and the campaign manifest (CH12 12.10), the exit code (CH02 EQ-02-003)
#   src/app/aggregate*         CH12 Algorithm 12.5 on MDL-EVL-STAT-v1 (src/eval/stats) and the run folder reads
#
#   pu_campaign          the library
#   pu_campaign_tests    Catch2: TV-SCN-005, TV-LOG-009, TV-LOG-010, TV-LOG-011, the campaign rules, the run-folder
#                        checks and comparison columns of the aggregation, a reduced SCN-BLAIR-ALL end to end, resume
#                        and thread-count invariance
#   pu_exp_edfcal_tests  tools/exp/test_edf_calibrate.py (CH15 TST-EXP-010): the author tool of the shared static
#                        period table (INF-EDFCAL-v1) against TV-EXP-015 and TV-EXP-016, and the committed table
#                        presets and the standard files that list them; Python 3.11 or later, standard library only
#
# Configure with
#   -Units "base;num;geo;kernel;serial;records;registry;config;platform;services;targets;radar;tracker;rrm;policies_l2;policies_l1;logs;manifest;eval_core;eval_stats;scenario;runctx;campaign"
if(NOT TARGET pharos_build_info)
  include("${CMAKE_SOURCE_DIR}/cmake/BuildInfo.cmake")
endif()

pilot_unit(campaign
  SOURCES
    src/app/campaign_file.cpp
    src/app/campaign.cpp
    src/app/aggregate.cpp
    src/app/aggregate_read.cpp
  TESTS
    tests/unit/campaign/campaign_test_util.cpp
    tests/unit/campaign/test_campaign_file.cpp
    tests/unit/campaign/test_aggregate_tv.cpp
    tests/unit/campaign/test_campaign_rules.cpp
    tests/unit/campaign/test_campaign_run.cpp
  DEPS
    runctx eval_stats manifest logs)

# generated/build_info.hpp: tool and build members of the campaign manifest (CH12 12.10.2, CH02 2.10.2).
add_dependencies(pu_campaign pharos_build_info)
target_include_directories(pu_campaign PRIVATE "${PHAROS_BUILD_INFO_INCLUDE_DIR}")

# The tests read the campaign, scenario and preset files of the tree and write campaign folders under the build tree.
# Both paths hold the tree's non-ASCII folder names, so they are passed as UTF-8 literals (CH02 2.10.4).
target_compile_definitions(pu_campaign_tests PRIVATE
  "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\""
  "PILOT_CAMPAIGN_OUT_DIR_U8=u8\"${CMAKE_BINARY_DIR}/campaign_test_out\"")
target_include_directories(pu_campaign_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")

# The calibration tool's tests. The tree is given relative to the build folder when the build folder lies inside it,
# so the command line stays ASCII (CH02 2.10.4).
find_package(Python3 3.11 COMPONENTS Interpreter)
if(Python3_FOUND AND Python3_Interpreter_FOUND AND NOT "${Python3_VERSION}" VERSION_LESS "3.11")
  file(RELATIVE_PATH _edfcal_root "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}")
  if(NOT _edfcal_root MATCHES "^[./]*$")
    set(_edfcal_root "${CMAKE_SOURCE_DIR}")
  elseif(_edfcal_root STREQUAL "")
    set(_edfcal_root ".")
  endif()
  add_test(NAME pu_exp_edfcal_tests
    COMMAND "${Python3_EXECUTABLE}" -I -B "${_edfcal_root}/tools/exp/test_edf_calibrate.py"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  if(NOT PILOT_REGISTRY_DOCS)
    set_tests_properties(pu_exp_edfcal_tests PROPERTIES ENVIRONMENT "PHAROS_SOURCE_ONLY=1")
  endif()
  add_test(NAME pu_exp_gate_confirm_tests
    COMMAND "${Python3_EXECUTABLE}" -I -B "${_edfcal_root}/tools/exp/test_gate_confirm.py"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  add_test(NAME pu_exp_mono_compare_tests
    COMMAND "${Python3_EXECUTABLE}" -I -B "${_edfcal_root}/tools/exp/test_mono_compare.py"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  add_test(NAME pu_exp_campaign_check_tests
    COMMAND "${Python3_EXECUTABLE}" -I -B "${_edfcal_root}/tools/exp/test_campaign_check.py"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  add_test(NAME pu_exp_paper_tables_tests
    COMMAND "${Python3_EXECUTABLE}" -I -B "${_edfcal_root}/tools/exp/test_paper_tables.py"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  add_test(NAME pu_exp_paper_rehash_tests
    COMMAND "${Python3_EXECUTABLE}" -I -B "${_edfcal_root}/tools/exp/test_paper_rehash.py"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
else()
  message(STATUS "pu_exp_gate_confirm_tests: not configured (needs Python 3.11 or later)")
  message(STATUS "pu_exp_edfcal_tests: not configured (needs Python 3.11 or later)")
endif()
