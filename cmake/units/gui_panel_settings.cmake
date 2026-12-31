# SPDX-License-Identifier: MIT
# gui_panel_settings: the SETTINGS screen of CH13 13.2.2, plugged into the shell as
# pu_gui_panel_settings (the shell links it and calls make_settings_panel()).
#
#   pu_gui_editor_panels             shared by the three editor screens (src/gui/panels/editor/editor_panels.cmake)
#   pu_gui_panel_settings            the screen: the form generated from the embedded schema, class tables, [models]
#   pu_gui_panel_settings_tests      Catch2: the screen drawn headless over the real editor model
#
# Units: "base;geo;serial;registry;config;platform;gui_skeleton;gui_shell;gui_display;gui_editor_core;
#         gui_panel_settings;gui_panel_scenario;gui_panel_policy" (the three screens in any order; with
#         "num;kernel;targets;eval_stats;radar;scenario" before gui_editor_core the preview of SCENARIO is drawn too).
include("${CMAKE_SOURCE_DIR}/src/gui/panels/editor/editor_panels.cmake")

pilot_unit(gui_panel_settings
  SOURCES src/gui/panels/editor/settings_panel.cpp
  TESTS   tests/unit/gui_editor_panels/test_settings_panel.cpp
  DEPS    pu_gui_editor_panels gui_shell)
target_link_libraries(pu_gui_panel_settings_tests PRIVATE pu_gui_editor_panels_fixtures)
