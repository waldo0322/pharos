# SPDX-License-Identifier: MIT
# gui_panel_tracks: the TRACKS screen of CH13 13.2.8, plugged into the shell.
#
#   pu_gui_tables            headless table models shared with gui_panel_events: TRACKS rows, sort and filters, the
#                            per-track LOOK index, EVENTS view rules and filters, validation messages, refresh clock
#   pu_gui_tables_draw       Dear ImGui helpers of the two table screens
#   pu_gui_panel_tracks      the screen (make_tracks_panel)
#   pu_gui_panel_tracks_tests  Catch2: TRACKS model, LOOK index, headless frames of the screen
#
# Units: "base;geo;serial;gui_skeleton;gui_shell;gui_display;gui_panel_tracks" (gui_panel_events may follow). Both table
# units define the shared libraries when the other has not, so either can be listed alone or first.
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

pilot_unit(gui_panel_tracks
  SOURCES src/gui/panels/tables/tracks_panel.cpp
  TESTS   tests/unit/gui_tables/table_fixtures.cpp
          tests/unit/gui_tables/test_table_common.cpp
          tests/unit/gui_tables/test_look_index.cpp
          tests/unit/gui_tables/test_track_table.cpp
          tests/unit/gui_tables/test_tracks_panel.cpp
  DEPS    pu_gui_tables_draw gui_shell)
target_include_directories(pu_gui_panel_tracks_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")

# Visual check: one hidden-window program draws both table screens once both units exist.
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
