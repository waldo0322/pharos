# SPDX-License-Identifier: MIT
# gui_panel_policy: the POLICY screen of CH13 13.2.3, plugged into the shell as
# pu_gui_panel_policy (the shell links it and calls make_policy_panel()).
#
#   pu_gui_editor_panels             shared by the three editor screens (src/gui/panels/editor/editor_panels.cmake)
#   pu_gui_panel_policy              the screen: L1 / L2 / L3 slots, name preview, combination verdict with the rule-11
#                                    button, PluginMeta table, common variants, plug-in parameter forms
#   pu_gui_panel_policy_tests        Catch2: the screen drawn headless over the real editor model
#
# Units: see cmake/units/gui_panel_settings.cmake.
include("${CMAKE_SOURCE_DIR}/src/gui/panels/editor/editor_panels.cmake")

pilot_unit(gui_panel_policy
  SOURCES src/gui/panels/editor/policy_panel.cpp
  TESTS   tests/unit/gui_editor_panels/test_policy_panel.cpp
  DEPS    pu_gui_editor_panels gui_shell)
target_link_libraries(pu_gui_panel_policy_tests PRIVATE pu_gui_editor_panels_fixtures)
