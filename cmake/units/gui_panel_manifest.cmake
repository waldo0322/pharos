# SPDX-License-Identifier: MIT
# gui_panel_manifest: the MANIFEST screen of CH13 13.2.14, plugged into the shell
# (src/gui/app/panel.hpp: make_manifest_panel): manifest.json as a tree with path search, copy value and copy path, and
# the validation array as the 13.3.4 message table.
#
#   pu_gui_results_core, pu_gui_results_ui   shared with gui_panel_results and gui_panel_model_card
#   pu_gui_panel_manifest                    the screen
#   pu_gui_panel_manifest_tests              Catch2: the tree (paths, order, copy texts, search), the validation rows,
#                                            headless frames of the screen
#
# Units: as gui_panel_results (gui_replay, manifest and gui_panel_events before it).
include("${CMAKE_SOURCE_DIR}/src/gui/panels/results/results_core.cmake")

pilot_unit(gui_panel_manifest
  SOURCES src/gui/panels/results/manifest_panel.cpp
  TESTS   tests/unit/gui_results/test_json_tree.cpp
          tests/unit/gui_results/test_manifest_panel.cpp
  DEPS    pu_gui_results_ui gui_shell)
target_link_libraries(pu_gui_panel_manifest_tests PRIVATE pu_gui_results_fixture)
