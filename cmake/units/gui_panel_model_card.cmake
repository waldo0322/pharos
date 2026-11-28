# SPDX-License-Identifier: MIT
# gui_panel_model_card: the MODEL-CARD screen of CH13 13.2.14, plugged into the shell
# (src/gui/app/panel.hpp: make_model_card_panel): the tables of model_card.md drawn as tables, and the hint to make the
# card when the file is absent.
#
#   pu_gui_results_core, pu_gui_results_ui   shared with gui_panel_results and gui_panel_manifest
#   pu_gui_panel_model_card                  the screen
#   pu_gui_panel_model_card_tests            Catch2: the Markdown reader on the TV-LOG-008 card and on a run's card,
#                                            "make model card" (missing files only, never a replacement), headless
#                                            frames of the screen
#
# Units: as gui_panel_results (gui_replay, manifest and gui_panel_events before it).
include("${CMAKE_SOURCE_DIR}/src/gui/panels/results/results_core.cmake")

pilot_unit(gui_panel_model_card
  SOURCES src/gui/panels/results/model_card_panel.cpp
  TESTS   tests/unit/gui_results/test_model_card.cpp
          tests/unit/gui_results/test_model_card_panel.cpp
  DEPS    pu_gui_results_ui gui_shell)
target_link_libraries(pu_gui_panel_model_card_tests PRIVATE pu_gui_results_fixture)
