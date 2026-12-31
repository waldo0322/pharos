# SPDX-License-Identifier: MIT
# gui_engine: the GUI on the real engine (CH13 13.1.3 run observer, 13.1.4 GUI tap, Algorithm 13.5, Algorithm 13.4).
#
#   pu_gui_engine            src/app/gui_tap.*      GuiTap: rows into the tap rings, side tables, occupancy bins
#                            src/app/gui_observer.* GuiObserver: IRunObserver -> gui ObserverCore, snapshot content
#                            src/app/run_launcher.* RunLauncher (IRunLauncher on run_one), the editor's stage-S3 port,
#                                                   GuiEngineServices (the services of the GUI program)
#   pu_gui_engine_tests      Catch2: the tap, the content filler on a fake read view, the launcher, real runs through
#                            the observer (REQ-ARC-011, REQ-GUI-002 / 003 / 004 / 011 / 013 / 027, TV-GUI-004), the shell
#                            on the real editor and engine
#   pharos_gui_engine        the GUI program on the engine (no argument: the window; --self-test <dir>: the hidden
#                            window self-test on SCN-BLAIR-T1 with PNG frames); ctest pu_gui_engine_selftest
#
# Units: "base;num;geo;kernel;serial;records;registry;config;platform;services;targets;radar;tracker;rrm;logs;
# manifest;eval_core;eval_stats;scenario;runctx;gui_skeleton;gui_shell;gui_display;gui_editor_core;gui_replay;
# gui_panel_ppi;gui_panel_gantt;gui_panel_tracks;gui_panel_compare;gui_panel_resources;gui_engine" (replay and compare
# are services of the program: pu_gui_compare), and the other gui_panel_* units before gui_engine for the screens of
# the self-test frames.
if(NOT TARGET pu_app_occupancy)
  add_library(pu_app_occupancy STATIC src/app/occupancy.cpp)
  target_link_libraries(pu_app_occupancy PUBLIC sim_api)
  target_include_directories(pu_app_occupancy PUBLIC "${CMAKE_SOURCE_DIR}/src")
endif()

pilot_unit(gui_engine
  SOURCES src/app/gui_tap.cpp
          src/app/gui_observer.cpp
          src/app/run_launcher.cpp
  TESTS   tests/unit/gui_engine/engine_test_util.cpp
          tests/unit/app/app_test_util.cpp
          tests/unit/gui_engine/test_tap.cpp
          tests/unit/gui_engine/test_observer.cpp
          tests/unit/gui_engine/test_tv_gui_004.cpp
          tests/unit/gui_engine/test_launcher.cpp
          tests/unit/gui_engine/test_live_run.cpp
          tests/unit/gui_engine/test_shell_engine.cpp
          tests/unit/gui_engine/run_static_compare.cpp
          tests/unit/gui_engine/test_replay_static.cpp
          tests/unit/gui_engine/test_dwell_lengths.cpp
  DEPS    runctx gui_editor_core gui_shell scenario)
target_link_libraries(pu_gui_engine PUBLIC pu_app_occupancy pu_gui_compare)
add_dependencies(pu_gui_engine pharos_build_info)
target_include_directories(pu_gui_engine PRIVATE "${PHAROS_BUILD_INFO_INCLUDE_DIR}")
target_include_directories(pu_gui_engine_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
# test_dwell_lengths.cpp compares the timeline and the Resources page of a run with those of its replay.
target_link_libraries(pu_gui_engine_tests PRIVATE pu_gui_panel_gantt pu_gui_panel_resources)
# The tests read the scenario files of the tree and write run folders under the build tree; both paths hold the
# tree's non-ASCII folder names, so they are passed as UTF-8 literals (CH02 2.10.4). app_test_util.cpp (the run
# assembler's test fixtures) gives the --run runs the GUI runs are compared with.
target_compile_definitions(pu_gui_engine_tests PRIVATE
  "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\""
  "PILOT_APP_OUT_DIR_U8=u8\"${CMAKE_BINARY_DIR}/gui_engine_test_out\"")

# The GUI program on the engine and its hidden-window self-test. The window shell links the screen units configured
# before this one (cmake/units/gui_shell.cmake generates the screen table at the end of configuration).
add_executable(pharos_gui_engine
  tests/unit/gui_engine/program_main.cpp
  tests/unit/gui_engine/workflow.cpp
  # Inspect submitted widget bounds and labels only in the hidden acceptance executable.
  third_party/imgui/imgui.cpp
  third_party/imgui/imgui_widgets.cpp
  tests/unit/gui_engine/scene_accept.cpp
  tests/unit/gui_engine/engine_selftest.cpp
  tests/unit/gui_engine/integrate_selftest.cpp
  tests/unit/gui_engine/run_static_compare.cpp)
target_compile_definitions(pharos_gui_engine PRIVATE IMGUI_ENABLE_TEST_ENGINE)
target_link_libraries(pharos_gui_engine PRIVATE pu_gui_engine pu_gui_shell_app)
target_include_directories(pharos_gui_engine PRIVATE "${CMAKE_SOURCE_DIR}/tests" "${PHAROS_BUILD_INFO_INCLUDE_DIR}")
add_dependencies(pharos_gui_engine pharos_build_info)
# The program finds its root from its own location (platform::deploy_root); in the build tree that is the build
# folder, staged by sim_stage (CH02 2.10.2). No path of the build machine is compiled in.
include("${CMAKE_SOURCE_DIR}/cmake/SimStage.cmake")
add_dependencies(pharos_gui_engine sim_stage)
add_dependencies(pu_gui_engine_tests sim_stage)
gui_skeleton_add_fonts(pharos_gui_engine)
get_filename_component(_gen_cfg "${CMAKE_BINARY_DIR}" NAME)
get_filename_component(_gen_out "${CMAKE_BINARY_DIR}/../gui_engine_selftest_${_gen_cfg}" ABSOLUTE)
add_test(NAME pu_gui_engine_selftest COMMAND pharos_gui_engine --self-test "${_gen_out}")
# The whole application on SCN-BLAIR-T1: run, FINISHED screens, replay, COMPARE. The busy
# picture (SCN-OVERLOAD-DEMO, several minutes) is run by hand:
#   pharos_gui_engine --integrate <dir> scn_overload_demo.toml overload
get_filename_component(_gen_int "${CMAKE_BINARY_DIR}/../gui_integrate_selftest_${_gen_cfg}" ABSOLUTE)
add_test(NAME pu_gui_integrate_selftest COMMAND pharos_gui_engine --integrate "${_gen_int}" scn_blair_t1.toml blair --log-level L2)
add_test(NAME pu_gui_integrate_compact COMMAND pharos_gui_engine --integrate "${_gen_int}/compact" scn_blair_t1.toml blair --log-level L2 --1280)

function(_gui_scene_test)
  if(TARGET pharos AND TARGET pu_gui_panel_policy)
    add_executable(pharos_candidate_walkthrough tests/unit/gui_editor_panels/setup_candidate_walkthrough.cpp)
    target_link_libraries(pharos_candidate_walkthrough PRIVATE pu_gui_engine pu_gui_shell_app)
    target_include_directories(pharos_candidate_walkthrough PRIVATE "${PHAROS_BUILD_INFO_INCLUDE_DIR}")
    add_dependencies(pharos_candidate_walkthrough pharos_build_info sim_stage)
    gui_skeleton_add_fonts(pharos_candidate_walkthrough)
    add_test(NAME pu_gui_candidate_walkthrough COMMAND "${CMAKE_COMMAND}"
      "-DBIN=$<TARGET_FILE_DIR:pharos>" "-DOUT=${CMAKE_BINARY_DIR}/gui_accept"
      -P "${CMAKE_SOURCE_DIR}/tests/unit/gui_engine/candidate_check.cmake")
    add_test(NAME pu_gui_workspace_walkthrough COMMAND "${CMAKE_COMMAND}"
      "-DBIN=$<TARGET_FILE_DIR:pharos>" "-DOUT=${CMAKE_BINARY_DIR}/gui_accept"
      -P "${CMAKE_SOURCE_DIR}/tests/unit/gui_engine/workflow_check.cmake")
    add_test(NAME pu_gui_policy_rerun COMMAND "${CMAKE_COMMAND}"
      "-DBIN=$<TARGET_FILE_DIR:pharos>" "-DOUT=${CMAKE_BINARY_DIR}/gui_accept"
      -P "${CMAKE_SOURCE_DIR}/tests/unit/gui_engine/policy_scene_check.cmake")
  endif()
  if(TARGET pharos)
    add_test(NAME pu_gui_three_scenes COMMAND "${CMAKE_COMMAND}"
      "-DBIN=$<TARGET_FILE_DIR:pharos>" "-DOUT=${CMAKE_BINARY_DIR}/gui_accept"
      -P "${CMAKE_SOURCE_DIR}/tests/unit/gui_engine/scene_check.cmake")
  endif()
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _gui_scene_test)
