# SPDX-License-Identifier: MIT
# The part of the three editor screens (CH13 13.2.1 - 13.2.3) that they share, included by the unit files
# gui_panel_settings, gui_panel_scenario and gui_panel_policy (whichever comes first defines it):
#
#   pu_gui_editor_panels        the editor link, key rows and screen row groups, the 13.2.2 widgets, the headless parts
#                               of SCENARIO (lists, presets, templates, preview mapping) and POLICY (slots, verdict, rule
#                               11, PluginMeta rows)
#   pu_gui_editor_panels_tests  Catch2: REQ-GUI-029 widget table over every embedded schema element, REQ-GUI-037 on the
#                               TV-SCN-012 inputs, REQ-GUI-049 and TV-SCN-017 #1 through the screen edits, key rows
#   pu_gui_editor_panels_visual hidden-window frames of the three screens as PNG (ctest), once all three units exist;
#                               a Catch2 program, so that it can use the fixtures of the editor-model tests
#
# The tests reuse the fixtures of the editor-model tests (tests/unit/gui_editor/editor_test_util.*) and, when the
# scenario unit is configured, its stage-S3 adapter (world_stage.*) for the preview.
include_guard(GLOBAL)
target_compile_definitions(pu_gui_shell_app PRIVATE PHAROS_SETUP_EDITORS=1)

add_library(pu_gui_editor_panels STATIC
  src/gui/panels/editor/setup_inspector.cpp
  src/gui/panels/editor/editor_link.cpp
  src/gui/panels/editor/key_rows.cpp
  src/gui/panels/editor/screen_rows.cpp
  src/gui/panels/editor/field_input.cpp
  src/gui/panels/editor/ui_util.cpp
  src/gui/panels/editor/field_widgets.cpp
  src/gui/panels/editor/panel_common.cpp
  src/gui/panels/editor/scenario_model.cpp
  src/gui/panels/editor/policy_view.cpp)
target_link_libraries(pu_gui_editor_panels PUBLIC sim_api pu_gui_editor_core pu_gui_display_draw pu_gui_display pu_gui_shell)
target_include_directories(pu_gui_editor_panels PUBLIC "${CMAKE_SOURCE_DIR}/src")

# Test fixtures shared by the four test programs of the editor screens.
add_library(pu_gui_editor_panels_fixtures STATIC
  tests/unit/gui_editor/editor_test_util.cpp
  tests/unit/gui_editor_panels/panels_fixture.cpp)
target_link_libraries(pu_gui_editor_panels_fixtures PUBLIC pu_gui_editor_panels Catch2::Catch2)
target_include_directories(pu_gui_editor_panels_fixtures PUBLIC "${CMAKE_SOURCE_DIR}/tests")
target_compile_definitions(pu_gui_editor_panels_fixtures PUBLIC
  "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\""
  "GUI_EDITOR_SCRATCH_U8=u8\"${CMAKE_BINARY_DIR}/gui_editor_panels_scratch\"")
if(TARGET pu_scenario)
  target_sources(pu_gui_editor_panels_fixtures PRIVATE tests/unit/gui_editor/world_stage.cpp)
  target_link_libraries(pu_gui_editor_panels_fixtures PUBLIC pu_scenario)
  target_compile_definitions(pu_gui_editor_panels_fixtures PUBLIC GUI_EDITOR_HAVE_SCENARIO=1)
endif()

add_executable(pu_gui_editor_panels_tests
  tests/unit/gui_editor_panels/test_key_rows.cpp
  tests/unit/gui_editor_panels/test_widgets.cpp
  tests/unit/gui_editor_panels/test_highlight.cpp
  tests/unit/gui_editor_panels/test_scenario_model.cpp
  tests/unit/gui_editor_panels/test_policy_view.cpp)
target_link_libraries(pu_gui_editor_panels_tests PRIVATE pu_gui_editor_panels_fixtures pilot_test_main)
add_test(NAME pu_gui_editor_panels_tests COMMAND pu_gui_editor_panels_tests)

# The hidden-window check of the three screens, after the whole configuration (the shell links the screen units).
function(_gui_editor_panels_visual)
  if(NOT TARGET pu_gui_panel_scenario OR NOT TARGET pu_gui_panel_settings OR NOT TARGET pu_gui_panel_policy OR
     NOT TARGET pu_gui_shell_app OR TARGET pu_gui_editor_panels_visual)
    return()
  endif()
  target_compile_definitions(pu_gui_editor_panels_tests PRIVATE PHAROS_TEST_SETUP_RENDERERS=1)
  target_link_libraries(pu_gui_editor_panels_tests PRIVATE pu_gui_panel_scenario pu_gui_panel_settings pu_gui_panel_policy)
  add_executable(pu_gui_editor_panels_visual tests/unit/gui_editor_panels/visual_harness.cpp)
  target_link_libraries(pu_gui_editor_panels_visual PRIVATE pu_gui_editor_panels_fixtures pu_gui_shell_app
                                                            pilot_test_main)
  gui_skeleton_add_fonts(pu_gui_editor_panels_visual)
  get_filename_component(_gep_cfg "${CMAKE_BINARY_DIR}" NAME)
  get_filename_component(_gep_out "${CMAKE_BINARY_DIR}/.." ABSOLUTE)
  target_compile_definitions(pu_gui_editor_panels_visual PRIVATE
    "EDITOR_PANELS_VISUAL_OUT_U8=u8\"${_gep_out}/editor_panels_visual_${_gep_cfg}\"")
  add_test(NAME pu_gui_editor_panels_visual COMMAND pu_gui_editor_panels_visual)
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _gui_editor_panels_visual)
