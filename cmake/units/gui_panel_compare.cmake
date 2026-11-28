# SPDX-License-Identifier: MIT
# gui_panel_compare: the COMPARE screen of CH13 13.2.13 and its logic, plugged into
# the application shell.
#
#   pu_gui_compare               headless: the folder check (CH12 12.11.4 (1) - (4) at any level), the open checks, the
#                                CRN test, the leaf difference of the resolved configurations over the EQ-12-013 keys,
#                                rules 1 - 3, the marks, the different-build fields, the verdicts, the summary difference,
#                                the 2 x 2 table, the report and its dump, the pair session (two replay indexes on one
#                                clock), CompareService (the shell's IReplayService for REPLAY and COMPARE), the screen
#                                text
#   pu_gui_panel_compare         the screen (sim::gui::panels::make_compare_panel); the time axis draws the PPI, GANTT
#                                and TRACKS screens of their units, one instance per run
#   pu_gui_panel_compare_tests   Catch2: TST-GUI-014 (a) - (h) on run folders, the logic, the session, the service in
#                                the shell, the screen drawn headless
#   gui_compare_visual           hidden-window frames of the screen over two twin runs, PNG next to the
#                                build tree (ctest gui_compare_visual)
#
# Dependencies: gui_replay (folder files, replay index, clock, the test helpers and twin run of its tests), config (the
# embedded configuration schema and its hash-exclusion set X for K_0 of EQ-12-013), gui_display (number text, colours,
# fitted text), gui_panel_ppi, gui_panel_gantt, gui_panel_tracks. Unit list:
#   "base;kernel;services;serial;records;platform;logs;registry;geo;config;gui_skeleton;gui_shell;gui_display;gui_replay;
#    gui_panel_ppi;gui_panel_gantt;gui_panel_tracks;gui_panel_compare"
add_library(pu_gui_compare STATIC
  src/gui/panels/compare/compare_folder.cpp
  src/gui/panels/compare/compare_logic.cpp
  src/gui/panels/compare/compare_report.cpp
  src/gui/panels/compare/compare_session.cpp
  src/gui/panels/compare/compare_text.cpp
  src/gui/panels/compare/compare_service.cpp)
target_link_libraries(pu_gui_compare PUBLIC sim_api pu_gui_replay pu_config pu_gui_display pu_gui_tables)
target_include_directories(pu_gui_compare PUBLIC "${CMAKE_SOURCE_DIR}/src")

set(_gcmp_t tests/unit/gui_compare)
set_property(SOURCE src/gui/app/workspaces/compare.cpp src/gui/app/workspaces/source.cpp
                    src/gui/app/workspaces/navigation.cpp APPEND PROPERTY COMPILE_DEFINITIONS PHAROS_COMPARE_PANEL)
set(_gcmp_r tests/unit/gui_replay)
pilot_unit(gui_panel_compare
  SOURCES src/gui/panels/compare/compare_panel.cpp
  TESTS   ${_gcmp_r}/replay_test_util.cpp
          ${_gcmp_t}/compare_fixtures.cpp
          ${_gcmp_t}/test_compare_logic.cpp
          ${_gcmp_t}/test_tst_gui_014.cpp
          ${_gcmp_t}/test_compare_session.cpp
          ${_gcmp_t}/test_compare_panel.cpp
  DEPS    gui_compare gui_panel_ppi gui_panel_gantt gui_panel_tracks gui_display_draw gui_shell)

# Test data: the gui_replay unit copies the TV-LOG-004 / TV-LOG-006 extracts to gui_replay_test_data; run folders are
# written under gui_compare_test_out. Both paths hold the tree's non-ASCII folder names (UTF-8 literals, CH02 2.10.4).
set(_gcmp_defs
  "GUI_REPLAY_DATA_DIR_U8=u8\"${CMAKE_BINARY_DIR}/gui_replay_test_data\""
  "GUI_REPLAY_OUT_DIR_U8=u8\"${CMAKE_BINARY_DIR}/gui_compare_test_out\"")
target_compile_definitions(pu_gui_panel_compare_tests PRIVATE ${_gcmp_defs})
target_include_directories(pu_gui_panel_compare_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests"
                           "${CMAKE_SOURCE_DIR}/${_gcmp_r}" "${CMAKE_SOURCE_DIR}/${_gcmp_t}")
target_link_libraries(pu_gui_panel_compare_tests PRIVATE pu_logs)

# Visual check: a hidden window (never shown, takes no focus), frames written as PNG next to the build tree.
add_executable(gui_compare_visual
  ${_gcmp_t}/visual_main.cpp
  ${_gcmp_t}/compare_fixtures.cpp
  ${_gcmp_r}/replay_test_util.cpp
  ${_gcmp_r}/twin_run.cpp)
target_link_libraries(gui_compare_visual PRIVATE pu_gui_panel_compare pu_gui_shell_app pu_logs)
target_compile_definitions(gui_compare_visual PRIVATE ${_gcmp_defs})
target_include_directories(gui_compare_visual PRIVATE "${CMAKE_SOURCE_DIR}/tests"
                           "${CMAKE_SOURCE_DIR}/${_gcmp_r}" "${CMAKE_SOURCE_DIR}/${_gcmp_t}")
gui_skeleton_add_fonts(gui_compare_visual)
get_filename_component(_gcmp_cfg "${CMAKE_BINARY_DIR}" NAME)
get_filename_component(_gcmp_out "${CMAKE_BINARY_DIR}/.." ABSOLUTE)
add_test(NAME gui_compare_visual COMMAND gui_compare_visual "${_gcmp_out}/gui_compare_${_gcmp_cfg}")
