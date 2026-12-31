# SPDX-License-Identifier: MIT
# Unit "cli": the command line and the main program of pharos.exe (CH02 2.5, Algorithm 2.4, EQ-02-003).
#
#   pu_cli          src/app/cli.cpp (grammar of 2.5.3, the commands, SELF_CHECK, main procedure; --campaign and the
#                   campaign --validate on the campaign unit) and src/app/verify.cpp (--verify smoke, vectors, golden
#                   and all: the test-vector loader and binding table, the golden runs through run_one)
#   pharos          the executable: src/app/main.cpp (wmain, _set_FMA3_enable(0) first, console, interrupt signal)
#   sim_stage       cmake/SimStage.cmake: copies the deployment folders of the tree into the build folder, which is the
#                   deployment root of a source build (CH02 2.10.2): the parent of bin/ holds registry/, presets/, ...
#   pu_cli_tests    Catch2: TV-ARC-010, TV-ARC-003 (exit codes), TV-ARC-008 (EQ-02-010 of --verify smoke), the
#                   commands in-process, and pharos.exe end to end (--run, --campaign, --validate, --version, --verify)
#
# sim_app may depend on every engine library (CH02 2.1.3). Configure with
#   -Units "base;num;geo;kernel;serial;records;registry;config;platform;services;targets;radar;tracker;rrm;
#           policies_l2;policies_l1;logs;manifest;eval_core;eval_stats;scenario;runctx;campaign;tv_pipeline;cli"
# When the GUI on the engine is configured before this one (unit gui_engine: pu_gui_engine and the window shell
# pu_gui_shell_app), pharos links it and opens that window without arguments (app::GuiEngineServices); otherwise it
# answers CLI_NO_GUI (CH02 2.10.2, SIM_BUILD_GUI = OFF).
if(NOT TARGET pharos_build_info)
  include("${CMAKE_SOURCE_DIR}/cmake/BuildInfo.cmake")
endif()

pilot_unit(cli
  SOURCES
    src/app/cli.cpp
    src/app/verify.cpp
  TESTS
    tests/unit/cli/cli_test_util.cpp
    tests/unit/cli/test_grammar.cpp
    tests/unit/cli/test_exit_codes.cpp
    tests/unit/cli/test_verify.cpp
    tests/unit/cli/test_commands.cpp
    tests/unit/cli/test_self_check.cpp
    tests/unit/cli/test_pharos_exe.cpp
  DEPS
    campaign runctx tv_pipeline manifest registry pu_regtool config scenario platform kernel serial base)
add_dependencies(pu_cli pharos_build_info)
target_include_directories(pu_cli PRIVATE "${PHAROS_BUILD_INFO_INCLUDE_DIR}")

add_executable(pharos src/app/main.cpp)
target_link_libraries(pharos PRIVATE pu_cli)
if(TARGET pu_gui_engine AND TARGET pu_gui_shell_app)
  target_link_libraries(pharos PRIVATE pu_gui_engine pu_gui_shell_app)
  target_compile_definitions(pharos PRIVATE PHAROS_WITH_GUI)
  gui_skeleton_add_fonts(pharos)
  target_compile_definitions(pu_cli_tests PRIVATE PILOT_PHAROS_WITH_GUI)
endif()

# Deployment root of the build folder (CH02 2.10.2 sim_stage).
include("${CMAKE_SOURCE_DIR}/cmake/SimStage.cmake")
add_dependencies(pharos sim_stage)

# The tests read the tree, start pharos.exe and write under the build tree. These paths hold the tree's non-ASCII
# folder names, so they are passed as UTF-8 literals (CH02 2.10.4).
add_dependencies(pu_cli_tests pharos sim_stage)
# Only this integration-test executable links the pattern policy and adds its registry entry.
if(Python3_Interpreter_FOUND)
  sim_plugin_object(pu_pattern_policy ALG_ID ALG-EXT-PATTERN-v1 SYMBOL sim_reg_pattern
                    SOURCES tests/unit/cli/pattern_policy.cpp)
  add_executable(pu_pattern_driver tests/unit/cli/pattern_driver.cpp)
  target_link_libraries(pu_pattern_driver PRIVATE pu_cli pu_pattern_policy)
  target_include_directories(pu_pattern_driver PRIVATE "${PHAROS_BUILD_INFO_INCLUDE_DIR}")
  target_compile_definitions(pu_pattern_driver PRIVATE
    "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\"")
  add_dependencies(pu_pattern_driver pharos_build_info)
  foreach(check IN ITEMS pattern config campaign)
    add_test(NAME pu_policy_${check} COMMAND "${Python3_EXECUTABLE}" -I -B
      "${CMAKE_SOURCE_DIR}/tests/unit/cli/test_pattern.py" ${check}
      "$<TARGET_FILE:pu_pattern_driver>" "$<TARGET_FILE:pharos>")
  endforeach()
endif()
target_include_directories(pu_cli_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests" "${PHAROS_BUILD_INFO_INCLUDE_DIR}")
target_compile_definitions(pu_cli_tests PRIVATE
  "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\""
  "PILOT_REGISTRY_ROOT_U8=u8\"${_reg_disk}\""
  "PILOT_DEPLOY_ROOT_U8=u8\"${CMAKE_BINARY_DIR}\""
  "PILOT_CLI_OUT_DIR_U8=u8\"${CMAKE_BINARY_DIR}/cli_test_out\""
  "PILOT_PHAROS_EXE_U8=u8\"$<TARGET_FILE:pharos>\"")
