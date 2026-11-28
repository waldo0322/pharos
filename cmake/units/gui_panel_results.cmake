# SPDX-License-Identifier: MIT
# gui_panel_results: the RESULTS screen of CH13 13.2.12, plugged into the shell
# (src/gui/app/panel.hpp: make_results_panel), with the series export (CSV + JSON sidecar) any screen can use.
#
#   pu_gui_results_core, pu_gui_results_ui   shared with gui_panel_manifest and gui_panel_model_card
#                                            (src/gui/panels/results/results_core.cmake)
#   pu_gui_panel_results                     the screen
#   pu_gui_panel_results_tests               Catch2: CSV text tables, run-folder files, the RESULTS model (header,
#                                            tables, exact copy = CSV bytes, operator view, causes, bands, series),
#                                            the export files, headless frames of the screen
#   gui_results_visual                       hidden-window frames of RESULTS, MANIFEST and MODEL-CARD as PNG (when
#                                            the three units are configured)
#
# Units: "base;kernel;services;serial;records;platform;logs;registry;geo;config;manifest;gui_skeleton;gui_shell;
#         gui_display;gui_replay;gui_panel_events;gui_panel_results;gui_panel_manifest;gui_panel_model_card"
include("${CMAKE_SOURCE_DIR}/src/gui/panels/results/results_core.cmake")

pilot_unit(gui_panel_results
  SOURCES src/gui/panels/results/results_panel.cpp
  TESTS   tests/unit/gui_results/test_csv_text.cpp
          tests/unit/gui_results/test_run_files.cpp
          tests/unit/gui_results/test_results_model.cpp
          tests/unit/gui_results/test_series_export.cpp
          tests/unit/gui_results/test_results_panel.cpp
  DEPS    pu_gui_results_ui gui_shell)
target_link_libraries(pu_gui_panel_results_tests PRIVATE pu_gui_results_fixture)

# Visual check: one hidden-window program draws the three screens once all three units exist.
if(NOT _gui_results_visual_deferred)
  set(_gui_results_visual_deferred TRUE)
  cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _gui_results_visual)
endif()
function(_gui_results_visual)
  if(NOT TARGET pu_gui_panel_results OR NOT TARGET pu_gui_panel_manifest OR NOT TARGET pu_gui_panel_model_card
     OR TARGET gui_results_visual)
    return()
  endif()
  add_executable(gui_results_visual tests/unit/gui_results/visual_main.cpp)
  target_link_libraries(gui_results_visual PRIVATE pu_gui_shell_app pu_gui_panel_results pu_gui_panel_manifest
                                                   pu_gui_panel_model_card pu_gui_results_fixture)
  if(TARGET pu_gui_compare)
    target_link_libraries(gui_results_visual PRIVATE pu_gui_compare)
    target_compile_definitions(gui_results_visual PRIVATE PHAROS_RESULTS_RECORDING_CAPTURE)
  endif()
  gui_skeleton_add_fonts(gui_results_visual)
  get_filename_component(_cfg "${CMAKE_BINARY_DIR}" NAME)
  get_filename_component(_out "${CMAKE_BINARY_DIR}/.." ABSOLUTE)
  add_test(NAME gui_results_visual COMMAND gui_results_visual "${_out}/gui_results_${_cfg}")
endfunction()
