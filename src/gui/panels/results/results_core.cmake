# SPDX-License-Identifier: MIT
# Shared libraries of the units gui_panel_results, gui_panel_manifest and gui_panel_model_card (CH13 13.2.12, 13.2.14;
# CH13 13.2.12, 13.2.14). Each of the three unit files includes this file; it is read once.
#
#   pu_gui_results_core   headless: run-folder files (whole-file reads), CSV text tables, the RESULTS model
#                         (header, summary / target / track tables, cause counts, lifetime bands), the series export
#                         (CSV + JSON sidecar), the manifest tree and validation rows, the model-card Markdown reader and
#                         "make model card" (sim_log make_run_card), the run-folder source of the screens
#   pu_gui_results_ui     Dear ImGui pieces the three screens share
#
# Needs the units gui_replay (file readers, embedded manifest schema), manifest (model card function) and one of
# gui_panel_events / gui_panel_tracks (pu_gui_tables: message table, text helpers) configured before.
include_guard(GLOBAL)

foreach(_grs_need IN ITEMS pu_gui_replay pu_manifest pu_gui_tables_draw)
  if(NOT TARGET ${_grs_need})
    message(FATAL_ERROR "gui_panel_results / _manifest / _model_card need ${_grs_need}: list the units gui_replay, "
                        "manifest and gui_panel_events (or gui_panel_tracks) before them")
  endif()
endforeach()

add_library(pu_gui_results_core STATIC
  src/gui/panels/results/csv_text.cpp
  src/gui/panels/results/file_guide.cpp
  src/gui/panels/results/outcome_evidence.cpp
  src/gui/panels/results/run_files.cpp
  src/gui/panels/results/results_model.cpp
  src/gui/panels/results/series_export.cpp
  src/gui/panels/results/json_tree.cpp
  src/gui/panels/results/model_card_doc.cpp
  src/gui/panels/results/run_folder_source.cpp)
target_link_libraries(pu_gui_results_core PUBLIC pu_gui_replay pu_manifest pu_gui_tables pu_gui_display)

add_library(pu_gui_results_ui STATIC src/gui/panels/results/panel_widgets.cpp)
target_link_libraries(pu_gui_results_ui PUBLIC pu_gui_results_core pu_gui_tables_draw pu_gui_display_draw shell32)

# Test data shared by the three test programs: the TV-LOG-006 sample manifest (CH12 12.7.7) of the manifest unit's
# extracts, copied into the build tree; tests write run folders under gui_results_test_out. Both paths hold the tree's
# non-ASCII folder names, so they are passed as UTF-8 literals (CH02 2.10.4).
set(GUI_RESULTS_DATA_DIR "${CMAKE_BINARY_DIR}/gui_results_test_data")
configure_file("${CMAKE_SOURCE_DIR}/tests/unit/manifest/data/tv_log_006_manifest.json"
               "${GUI_RESULTS_DATA_DIR}/tv_log_006_manifest.json" COPYONLY)
configure_file("${CMAKE_SOURCE_DIR}/tests/unit/manifest/data/tv_log_008_model_card.md"
               "${GUI_RESULTS_DATA_DIR}/tv_log_008_model_card.md" COPYONLY)
set(GUI_RESULTS_TEST_DEFS
  "GUI_RESULTS_DATA_DIR_U8=u8\"${GUI_RESULTS_DATA_DIR}\""
  "GUI_RESULTS_OUT_DIR_U8=u8\"${CMAKE_BINARY_DIR}/gui_results_test_out\"")

# The fixture that writes a sample run folder (tests/unit/gui_results/results_fixture.*), shared by the test programs
# and the hidden-window visual check.
add_library(pu_gui_results_fixture STATIC tests/unit/gui_results/results_fixture.cpp)
target_link_libraries(pu_gui_results_fixture PUBLIC pu_gui_results_core)
target_include_directories(pu_gui_results_fixture PUBLIC "${CMAKE_SOURCE_DIR}/tests")
target_compile_definitions(pu_gui_results_fixture PUBLIC ${GUI_RESULTS_TEST_DEFS})
