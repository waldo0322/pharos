# SPDX-License-Identifier: MIT
# gui_panel_ppi: the PPI screen of CH13 13.2.5, plugged into the shell as pu_gui_panel_ppi with
# make_ppi_panel(). Shared code of the three geographic screens: src/gui/panels/geo/geo.cmake.
# Unit list: "base;geo;serial;gui_skeleton;gui_shell;gui_display;gui_panel_ppi;gui_panel_b_scope;gui_panel_c_scope"
# (put "num;kernel;targets;eval_stats;radar" before gui_display for the BLAIR-PI table in the tests).
include("${CMAKE_SOURCE_DIR}/src/gui/panels/geo/geo.cmake")
pilot_unit(gui_panel_ppi
  SOURCES src/gui/panels/geo/ppi_panel.cpp
  DEPS    gui_geo_common)
