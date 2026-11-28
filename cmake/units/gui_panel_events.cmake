# SPDX-License-Identifier: MIT
# gui_panel_events: the EVENTS screen of CH13 13.2.10, plugged into the shell,
# with the validation-message mode in EDIT and READY (13.3.4).
#
#   pu_gui_tables, pu_gui_tables_draw   shared with gui_panel_tracks (defined here when that unit is not listed first)
#   pu_gui_panel_events                 the screen (make_events_panel)
#   pu_gui_panel_events_tests           Catch2: EVENTS view rules and filters, validation messages, headless frames
#   gui_tables_visual                   hidden-window frames of both table screens as PNG (needs gui_panel_tracks too)
#
# Units: "base;geo;serial;gui_skeleton;gui_shell;gui_display;gui_panel_events" (gui_panel_tracks may come first).
if(NOT TARGET pu_gui_tables)
  add_library(pu_gui_tables STATIC
    src/gui/panels/tables/table_common.cpp
    src/gui/panels/tables/look_index.cpp
    src/gui/panels/tables/track_table.cpp
    src/gui/panels/tables/event_table.cpp
    src/gui/panels/tables/validation_table.cpp)
  target_link_libraries(pu_gui_tables PUBLIC pu_gui_display)
  add_library(pu_gui_tables_draw STATIC src/gui/panels/tables/table_draw.cpp)
  target_link_libraries(pu_gui_tables_draw PUBLIC pu_gui_tables pu_gui_display_draw)
endif()

pilot_unit(gui_panel_events
  SOURCES src/gui/panels/tables/events_panel.cpp
  TESTS   tests/unit/gui_tables/table_fixtures.cpp
          tests/unit/gui_tables/test_event_table.cpp
          tests/unit/gui_tables/test_validation_table.cpp
          tests/unit/gui_tables/test_events_panel.cpp
  DEPS    pu_gui_tables_draw gui_shell)
target_include_directories(pu_gui_panel_events_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")

if(NOT _gui_tables_visual_deferred)
  set(_gui_tables_visual_deferred TRUE)
  cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _gui_tables_visual)
endif()
function(_gui_tables_visual)
  if(NOT TARGET pu_gui_panel_tracks OR NOT TARGET pu_gui_panel_events OR TARGET gui_tables_visual)
    return()
  endif()
  add_executable(gui_tables_visual tests/unit/gui_tables/visual_main.cpp tests/unit/gui_tables/table_fixtures.cpp)
  target_link_libraries(gui_tables_visual PRIVATE pu_gui_shell_app pu_gui_panel_tracks pu_gui_panel_events)
  target_include_directories(gui_tables_visual PRIVATE "${CMAKE_SOURCE_DIR}/tests")
  gui_skeleton_add_fonts(gui_tables_visual)
  get_filename_component(_cfg "${CMAKE_BINARY_DIR}" NAME)
  get_filename_component(_out "${CMAKE_BINARY_DIR}/.." ABSOLUTE)
  add_test(NAME gui_tables_visual COMMAND gui_tables_visual "${_out}/gui_tables_${_cfg}")
endfunction()
