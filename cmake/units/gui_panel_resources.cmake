# SPDX-License-Identifier: MIT
# gui_panel_resources: the RESOURCES screen of CH13 13.2.9, plugged into the
# application shell.
#
#   pu_app_occupancy                the EQ-13-005 occupancy bins (src/app/occupancy.*, sim_app): one function set for
#                                   the engine-side GUI tap and the replay; depends on the public API headers only
#   pu_gui_panel_resources          the screen: record log and metrics worker over eval::rt_metrics (per class by one
#                                   call per class), summary.csv rows and the REQ-GUI-015 comparison, the occupancy
#                                   columns, the headless screen model and the Dear ImGui / ImPlot panel
#                                   (sim::gui::panels::make_resources_panel)
#   pu_gui_panel_resources_tests    Catch2: TV-GUI-002 and the contract tests (one test draws the panel headless)
#   pu_gui_resources_visual         hidden-window visual check over synthetic and fake-run data, PNG frames
#                                   next to the build tree (ctest pu_gui_resources_visual)
#
# Units: "base;num;geo;kernel;records;targets;eval_stats;radar;services;eval_core;serial;platform;logs;registry;gui_skeleton;gui_shell;
# gui_display;gui_replay;gui_panel_resources" (eval_core brings sim_eval's rt_metrics; CH02 2.4.4: sim_app exports it to the
# GUI; gui_replay reads the run folder's summary.csv).
if(NOT TARGET pu_app_occupancy)
  add_library(pu_app_occupancy STATIC src/app/occupancy.cpp)
  target_link_libraries(pu_app_occupancy PUBLIC sim_api)
  target_include_directories(pu_app_occupancy PUBLIC "${CMAKE_SOURCE_DIR}/src")
endif()

pilot_unit(gui_panel_resources
  SOURCES src/gui/panels/resources/rt_feed.cpp
          src/gui/panels/resources/metrics_worker.cpp
          src/gui/panels/resources/summary_table.cpp
          src/gui/panels/resources/occ_series.cpp
          src/gui/panels/resources/resources_model.cpp
          src/gui/panels/resources/summary_source.cpp
          src/gui/panels/resources/resources_panel.cpp
  TESTS   tests/unit/gui_resources/scene.cpp
          tests/unit/gui_resources/test_occupancy.cpp
          tests/unit/gui_resources/test_rt_feed.cpp
          tests/unit/gui_resources/test_summary.cpp
          tests/unit/gui_resources/test_occ_series.cpp
          tests/unit/gui_resources/test_model.cpp
          tests/unit/gui_resources/test_panel.cpp
  DEPS    gui_display gui_shell gui_replay eval_core records base)
target_link_libraries(pu_gui_panel_resources PUBLIC pu_app_occupancy pu_gui_display_draw)
target_include_directories(pu_gui_panel_resources_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")

# Visual check: a hidden window (never shown, takes no focus), frames written as PNG next to the build tree.
add_executable(pu_gui_resources_visual tests/unit/gui_resources/visual_main.cpp tests/unit/gui_resources/scene.cpp)
target_link_libraries(pu_gui_resources_visual PRIVATE pu_gui_panel_resources pu_gui_shell_app)
target_include_directories(pu_gui_resources_visual PRIVATE "${CMAKE_SOURCE_DIR}/tests")
gui_skeleton_add_fonts(pu_gui_resources_visual)
get_filename_component(_grv_cfg "${CMAKE_BINARY_DIR}" NAME)
get_filename_component(_grv_out "${CMAKE_BINARY_DIR}/../gui_resources_visual_${_grv_cfg}" ABSOLUTE)
add_test(NAME pu_gui_resources_visual COMMAND pu_gui_resources_visual "${_grv_out}")
