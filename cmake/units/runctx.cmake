# SPDX-License-Identifier: MIT
# Unit "runctx": the run assembler of sim_app (CH02 2.2 - 2.4, Algorithm 2.3). RunContext owns the objects of one run
# in the CH02 2.4.6 member order and implements the engine handlers; run_one resolves the configuration and the
# scenario, opens the record bus, runs the engine and finalises the run folder with the manifest.
#
#   pu_runctx          src/app/ except platform/ (unit platform) and the command-line programs
#   pu_runctx_tests    Catch2: closed-loop runs of the standard scenario files through run_one, determinism, the
#                      CH14 14.5 checks that need a whole run, the code binding table
#   pu_runctx_th       the test-build copy of the run assembly (CH14 14.1.2: the engine library with PHAROS_TEST_HOOKS),
#                      made at the end of the configure step (see below)
#   pu_runctx_th_tests Catch2 against pu_runctx_th: TST-TRK-013 in the 300-target SCN-VV-OVERLOAD under MODE-UNION
#                      and COMBINED (two 30 s runs, about a minute)
#
# sim_app may depend on every engine library (CH02 2.1.3). Configure with
#   -Units "base;num;geo;kernel;serial;records;registry;config;platform;services;targets;radar;tracker;rrm;logs;manifest;eval_core;eval_stats;scenario;runctx"
if(NOT TARGET pharos_build_info)
  include("${CMAKE_SOURCE_DIR}/cmake/BuildInfo.cmake")
endif()

pilot_unit(runctx
  SOURCES
    src/app/bindings/model_bindings.cpp
    src/app/unit_config.cpp
    src/app/radar_view_impl.cpp
    src/app/oracle_access_impl.cpp
    src/app/engine_read_view.cpp
    src/app/world_records.cpp
    src/app/run_static.cpp
    src/app/run_context.cpp
    src/app/run_manifest.cpp
    src/app/plugin_naming.cpp
    src/app/run.cpp
  TESTS
    tests/unit/app/app_test_util.cpp
    tests/unit/app/test_bindings.cpp
    tests/unit/app/test_closed_loop.cpp
    tests/unit/app/test_l2_checks.cpp
    tests/unit/app/test_harness_vv.cpp
    tests/unit/app/test_multi_target.cpp
    tests/unit/app/test_integration.cpp
    tests/unit/app/test_run_assembly.cpp
    tests/unit/app/test_dwell_runs.cpp
  DEPS
    base num geo kernel serial records registry config platform services targets radar tracker rrm logs manifest
    eval_core scenario)

# generated/build_info.hpp: the constants of the executable for the manifest (CH02 2.10.2).
add_dependencies(pu_runctx pharos_build_info)
target_include_directories(pu_runctx PRIVATE "${PHAROS_BUILD_INFO_INCLUDE_DIR}")

# The plug-in registration table of the build (CH02 2.7a.1): generated/plugin_table.cpp, written at the end of the
# configure step from every sim_add_plugin call (cmake/SimPlugins.cmake) and compiled into this library with the
# plug-in targets. ALG-EDF-v1 (unit rrm) is always in it; the plug-ins of the units policies_l2 and policies_l1 when
# those units are configured (list them between rrm and runctx in -Units); an extension plug-in of a user's copy of
# the tree when CMakeLists.txt at the repository root names it (CH02 2.7a.5).
include("${CMAKE_SOURCE_DIR}/cmake/SimPlugins.cmake")
sim_plugin_table(pu_runctx)
# The test cases that run the plug-ins of the units policies_l2 and policies_l1 (test_multi_target.cpp,
# test_integration.cpp, test_run_assembly.cpp) are compiled when those units are configured before this one.
if(TARGET sim_plugin_wmdd)
  target_compile_definitions(pu_runctx_tests PRIVATE PHAROS_PLUGINS_POLICIES_L2)
endif()
if(TARGET sim_plugin_vkb)
  target_compile_definitions(pu_runctx_tests PRIVATE PHAROS_PLUGINS_POLICIES_L1)
endif()

# The tests read the scenario files of the tree and write run folders under the build tree. Both paths hold the
# tree's non-ASCII folder names, so they are passed as UTF-8 literals (CH02 2.10.4).
target_compile_definitions(pu_runctx_tests PRIVATE
  "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\""
  "PILOT_APP_OUT_DIR_U8=u8\"${CMAKE_BINARY_DIR}/app_test_out\"")
target_include_directories(pu_runctx_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
# INF-VVSTAT-v1 (tests/vvstat, built by the unit eval_stats): the Jonckheere-Terpstra test of TST-VV-014 and
# the multi-cell test of TST-VV-012.
target_link_libraries(pu_runctx_tests PRIVATE pu_eval_stats_vvstat)

# The Monte Carlo tests at the spec sample sizes (CH14 14.5.2, 14.5.4) are hidden Catch2 tests ("[.mc]"); they get
# their own ctest entry so that the default entry stays short.
add_test(NAME pu_runctx_tests_mc COMMAND pu_runctx_tests "[mc]")
# SCN-LOAD-BASE at level L3 to T_end (tests/unit/app/test_integration.cpp, hidden "[.long]"): about a minute.
add_test(NAME pu_runctx_tests_long COMMAND pu_runctx_tests "[long]")

# Test-build copy of the run assembly. CH14 14.1.2 links one PHAROS_TEST_HOOKS copy of the engine library into
# pharos_tests.exe; this tree builds per-unit copies (pu_radar_th, pu_tracker_th), so pu_runctx_th is the run assembler
# on those two, with copies of the two other units that link the sensor library (eval_core, scenario), so that no
# target links a library and its copy. Each copy has the sources, links, definitions and include folders of its
# product library. It is made at the end of the configure step, after the plug-in table was added to pu_runctx
# (cmake/SimPlugins.cmake), whose deferred call runs first.
function(_runctx_th_copy unit)
  get_target_property(src pu_${unit} SOURCES)
  get_target_property(links pu_${unit} LINK_LIBRARIES)
  get_target_property(defs pu_${unit} COMPILE_DEFINITIONS)
  get_target_property(incs pu_${unit} INCLUDE_DIRECTORIES)
  list(TRANSFORM links REPLACE "^pu_(radar|tracker|eval_core|scenario)$" "pu_\\1_th")
  add_library(pu_${unit}_th STATIC ${src})
  target_link_libraries(pu_${unit}_th PUBLIC ${links})
  target_include_directories(pu_${unit}_th PUBLIC "${CMAKE_SOURCE_DIR}/src")
  if(incs)
    target_include_directories(pu_${unit}_th PRIVATE ${incs})
  endif()
  if(defs)
    target_compile_definitions(pu_${unit}_th PRIVATE ${defs})
  endif()
  target_compile_definitions(pu_${unit}_th PUBLIC PHAROS_TEST_HOOKS)
endfunction()

function(_runctx_th_targets)
  foreach(t IN ITEMS pu_radar_th pu_tracker_th pu_eval_core pu_scenario)
    if(NOT TARGET ${t})
      message(STATUS "pu_runctx_th: not configured (needs ${t})")
      return()
    endif()
  endforeach()
  _runctx_th_copy(eval_core)
  _runctx_th_copy(scenario)
  _runctx_th_copy(runctx)
  add_dependencies(pu_runctx_th pharos_build_info)
  if(TARGET sim_plugin_list_check)
    add_dependencies(pu_runctx_th sim_plugin_list_check)
  endif()
  add_executable(pu_runctx_th_tests tests/unit/tracker/test_candidate_reduction.cpp)
  target_link_libraries(pu_runctx_th_tests PRIVATE pu_runctx_th pilot_test_main)
  target_include_directories(pu_runctx_th_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
  target_compile_definitions(pu_runctx_th_tests PRIVATE
    "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\""
    "PILOT_APP_OUT_DIR_U8=u8\"${CMAKE_BINARY_DIR}/app_th_test_out\"")
  add_test(NAME pu_runctx_th_tests COMMAND pu_runctx_th_tests)
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _runctx_th_targets)
