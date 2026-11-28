# SPDX-License-Identifier: MIT
# gui_panel_run_control: the RUN-CONTROL screen of CH13 13.2.4, plugged into the
# shell as pu_gui_panel_run_control (the shell links it and calls make_run_control_panel()).
#
#   pu_gui_panel_run_control        run folder of EQ-13-006 and EQ-13-007 with the start target of the existing-folder
#                                   question (run_folder), the headless screen model (run_control_model), the facts
#                                   source (run_control_source) and the Dear ImGui screen (run_control_panel)
#   pu_gui_panel_run_control_tests  Catch2: TV-GUI-003, the 13.2.4 control table in all 12 states, intents, boxes,
#                                   speed list, meters, texts in English, and the screen drawn headless over a run
#   pu_gui_runctl_visual            hidden-window check: frames of the screen at several times of a fake run, written as PNG next to the build tree (ctest pu_gui_runctl_visual)
#
# Units: "base;geo;serial;gui_skeleton;gui_shell;gui_display;gui_panel_run_control".
pilot_unit(gui_panel_run_control
  SOURCES src/gui/panels/runctl/run_control_model.cpp
          src/gui/panels/runctl/run_control_source.cpp
          src/gui/panels/runctl/run_control_panel.cpp
  TESTS   tests/unit/gui_runctl/test_run_folder.cpp
          tests/unit/gui_runctl/test_run_control_model.cpp
          tests/unit/gui_runctl/test_run_control_panel.cpp
  DEPS    gui_display_draw gui_display gui_shell base)

add_executable(pu_gui_runctl_visual tests/unit/gui_runctl/visual_harness.cpp)
target_link_libraries(pu_gui_runctl_visual PRIVATE pu_gui_panel_run_control pu_gui_shell_app)
gui_skeleton_add_fonts(pu_gui_runctl_visual)
get_filename_component(_grc_cfg "${CMAKE_BINARY_DIR}" NAME)
get_filename_component(_grc_out "${CMAKE_BINARY_DIR}/.." ABSOLUTE)
add_test(NAME pu_gui_runctl_visual COMMAND pu_gui_runctl_visual "${_grc_out}/runctl_visual_${_grc_cfg}")
