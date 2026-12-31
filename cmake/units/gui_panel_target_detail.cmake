# SPDX-License-Identifier: MIT
# gui_panel_target_detail: the TARGET-DETAIL screen of CH13 13.2.11, plugged into the shell
# (src/gui/app/panel.hpp: make_target_detail_panel). List it after gui_display:
#   -Units "base;geo;serial;gui_skeleton;gui_shell;gui_display;gui_panel_target_detail"
#
#   pu_gui_panel_target_detail        plot and series tables, per-track history index, series decoding, decimation
#                                     (13.5.2), window rule, read-out and copy text (headless parts), and the screen
#                                     itself over Dear ImGui + ImPlot
#   pu_gui_panel_target_detail_tests  Catch2: the headless parts and the point tooltip, against synthetic record stores
#   gui_detail_visual                 hidden-window check: draws the screen from synthetic stores at several display
#                                     times, and writes PNG frames (ctest gui_detail_visual)
pilot_unit(gui_panel_target_detail
  SOURCES src/gui/panels/detail/detail_plots.cpp
          src/gui/panels/detail/history_index.cpp
          src/gui/panels/detail/track_series.cpp
          src/gui/panels/detail/decimate.cpp
          src/gui/panels/detail/detail_windows.cpp
          src/gui/panels/detail/detail_text.cpp
          src/gui/panels/detail/target_detail_panel.cpp
  TESTS   tests/unit/gui_detail/detail_fixture.cpp
          tests/unit/gui_detail/test_plots.cpp
          tests/unit/gui_detail/test_index.cpp
          tests/unit/gui_detail/test_decimate.cpp
          tests/unit/gui_detail/test_windows.cpp
          tests/unit/gui_detail/test_text.cpp
  DEPS    gui_display pu_gui_display_draw gui_shell)
target_include_directories(pu_gui_panel_target_detail_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")

# Hidden-window visual check from the shell's pieces (window, D3D11 host, fonts, style, PNG writer).
add_executable(gui_detail_visual tests/unit/gui_detail/visual_main.cpp tests/unit/gui_detail/detail_fixture.cpp)
target_link_libraries(gui_detail_visual PRIVATE pu_gui_panel_target_detail pu_gui_shell_app)
gui_skeleton_add_fonts(gui_detail_visual)
get_filename_component(_gpd_cfg "${CMAKE_BINARY_DIR}" NAME)
get_filename_component(_gpd_out "${CMAKE_BINARY_DIR}/.." ABSOLUTE)
add_test(NAME gui_detail_visual COMMAND gui_detail_visual "${_gpd_out}/gui_detail_visual_${_gpd_cfg}")
