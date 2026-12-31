# SPDX-License-Identifier: MIT
# gui_display: display foundation of the GUI (CH13 13.4).
#
#   pu_gui_display          headless: number text (EQ-13-020 - 022, 13.4.4 quantity kinds, summary.csv suffixes, cell
#                           fitting), exact copy and the record-store cell decoder (13.1.4, 13.4.4), the input fields
#                           (13.2.2, EQ-13-023), colour tokens with WCAG luminance and contrast (EQ-13-018, 019), display
#                           coordinates (EQ-13-014 - 017), display prediction and ellipses (EQ-13-024 - 028, 030), symbol
#                           tables and their pixel geometry (13.4.2), the ring column tables, the display string keys
#   pu_gui_display_draw     the shared symbol primitives over an ImDrawList, theme colours, fitted table text
#   pu_gui_display_tests    Catch2: TV-GUI-008 - TV-GUI-013 and the contract tests
#
# Dependencies: gui_shell (ring cells, record stores, string table, RunStatic, GuiParams, Theme), geo (enu_to_rbe,
# jac_rbe_wrt_enu, rad_to_deg), serial (EQ-12-001 and TOML number text), base; num's bw_table_read (CH06 6.4.5) is
# header-only and needs no library. The draw library adds the pinned Dear ImGui + ImPlot of gui_skeleton.
# Minimal unit list: "base;geo;serial;gui_skeleton;gui_shell;gui_display". The tests take the BLAIR-PI two-way
# beamwidth table of TV-GUI-008 from the radar unit when it is configured ("num;kernel;targets;eval_stats;radar" before
# gui_display); without it that one test case is not compiled.
pilot_unit(gui_display
  SOURCES src/gui/display/number_text.cpp
          src/gui/display/input_parse.cpp
          src/gui/display/colors.cpp
          src/gui/display/coords.cpp
          src/gui/display/predict.cpp
          src/gui/display/cell_text.cpp
          src/gui/display/geometry.cpp
          src/gui/display/display_labels.cpp
  TESTS   tests/unit/gui_display/test_number_text.cpp
          tests/unit/gui_display/test_input_parse.cpp
          tests/unit/gui_display/test_colors.cpp
          tests/unit/gui_display/test_coords.cpp
          tests/unit/gui_display/test_predict.cpp
          tests/unit/gui_display/test_cell_text.cpp
          tests/unit/gui_display/test_symbols.cpp
  DEPS    gui_shell geo serial base)

add_library(pu_gui_display_draw STATIC
  src/gui/display/draw/symbols.cpp
  src/gui/display/draw/theme_style.cpp
  src/gui/display/draw/text_cell.cpp)
target_link_libraries(pu_gui_display_draw PUBLIC pu_gui_display pu_gui_skeleton_imgui)

target_link_libraries(pu_gui_display_tests PRIVATE pu_gui_display_draw)
if(TARGET pu_radar)
  target_link_libraries(pu_gui_display_tests PRIVATE pu_radar)
  target_compile_definitions(pu_gui_display_tests PRIVATE GUI_DISPLAY_HAVE_RADAR=1)
endif()
