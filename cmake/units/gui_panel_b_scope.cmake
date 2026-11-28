# SPDX-License-Identifier: MIT
# gui_panel_b_scope: the B-SCOPE screen of CH13 13.2.6, plugged into the shell as
# pu_gui_panel_b_scope with make_b_scope_panel(). Shared code: src/gui/panels/geo/geo.cmake.
include("${CMAKE_SOURCE_DIR}/src/gui/panels/geo/geo.cmake")
pilot_unit(gui_panel_b_scope
  SOURCES src/gui/panels/geo/b_scope_panel.cpp
  DEPS    gui_geo_common)
