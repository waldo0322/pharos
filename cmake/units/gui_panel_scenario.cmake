# SPDX-License-Identifier: MIT
# gui_panel_scenario: the SCENARIO screen of CH13 13.2.1, plugged into the shell as
# pu_gui_panel_scenario (the shell links it and calls make_scenario_panel()).
#
#   pu_gui_editor_panels             shared by the three editor screens (src/gui/panels/editor/editor_panels.cmake)
#   pu_gui_panel_scenario            the screen: section tree with key rows, target and group lists, presets, unknown
#                                    keys, new from template, preview (Algorithm 13.7 products)
#   pu_gui_panel_scenario_tests      Catch2: the screen drawn headless over the real editor model
#
# Units: see cmake/units/gui_panel_settings.cmake.
include("${CMAKE_SOURCE_DIR}/src/gui/panels/editor/editor_panels.cmake")

pilot_unit(gui_panel_scenario
  SOURCES src/gui/panels/editor/scenario_panel.cpp
  TESTS   tests/unit/gui_editor_panels/test_scenario_panel.cpp
  DEPS    pu_gui_editor_panels gui_shell)
target_link_libraries(pu_gui_panel_scenario_tests PRIVATE pu_gui_editor_panels_fixtures)
