# SPDX-License-Identifier: MIT
# gui_panel_gantt: the GANTT screen of CH13 (13.2.7 beam timeline with the 13.4.2 timeline table),
# plugged into the application shell.
#
#   pu_gui_panel_gantt        the screen: column math (EQ-13-001 - 004, Algorithm 13.2), window rules, record index,
#                             frame builder (row modes, queue lane, markers), layout, read-out, and the Dear ImGui panel
#                             (sim::gui::panels::make_gantt_panel)
#   pu_gui_panel_gantt_tests  Catch2: TV-GUI-001 and the contract tests (headless; one test draws the panel into a
#                             headless Dear ImGui context)
#   pu_gui_gantt_visual       hidden-window visual check: draws the screen over synthetic and fake-run data in English
#                             and writes PNG frames next to the build tree (ctest pu_gui_gantt_visual)
#
# Dependencies: gui_display (number text, cell decoder, colours, the timeline table and the ImDrawList primitives),
# gui_shell (view model, record stores, strings, panel interface; the visual check also links its window shell).
# Unit list: "base;geo;serial;gui_skeleton;gui_shell;gui_display;gui_panel_gantt".
pilot_unit(gui_panel_gantt
  SOURCES src/gui/panels/gantt/gantt_math.cpp
          src/gui/panels/gantt/gantt_view.cpp
          src/gui/panels/gantt/gantt_index.cpp
          src/gui/panels/gantt/gantt_frame.cpp
          src/gui/panels/gantt/gantt_layout.cpp
          src/gui/panels/gantt/gantt_readout.cpp
          src/gui/panels/gantt/gantt_panel.cpp
  TESTS   tests/unit/gui_gantt/scene.cpp
          tests/unit/gui_gantt/test_gantt_math.cpp
          tests/unit/gui_gantt/test_gantt_view.cpp
          tests/unit/gui_gantt/test_gantt_index.cpp
          tests/unit/gui_gantt/test_gantt_frame.cpp
          tests/unit/gui_gantt/test_gantt_panel.cpp
  DEPS    gui_display gui_shell base)
target_link_libraries(pu_gui_panel_gantt PUBLIC pu_gui_display_draw)
target_include_directories(pu_gui_panel_gantt_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")

# Visual check: a hidden window (never shown, takes no focus), frames written as PNG next to the build tree.
add_executable(pu_gui_gantt_visual tests/unit/gui_gantt/visual_main.cpp tests/unit/gui_gantt/scene.cpp)
target_link_libraries(pu_gui_gantt_visual PRIVATE pu_gui_panel_gantt pu_gui_shell_app)
target_include_directories(pu_gui_gantt_visual PRIVATE "${CMAKE_SOURCE_DIR}/tests")
gui_skeleton_add_fonts(pu_gui_gantt_visual)
get_filename_component(_ggv_cfg "${CMAKE_BINARY_DIR}" NAME)
get_filename_component(_ggv_out "${CMAKE_BINARY_DIR}/../gui_gantt_visual_${_ggv_cfg}" ABSOLUTE)
add_test(NAME pu_gui_gantt_visual COMMAND pu_gui_gantt_visual "${_ggv_out}")
