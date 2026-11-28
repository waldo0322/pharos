// SPDX-License-Identifier: MIT
// B-SCOPE (CH13 13.2.6): B (deg) across [-B_max, B_max], slant range (km) up [0, gui.ppi.max_range_m]; the PPI layers,
// the B-scope ellipse EQ-13-030. The screen is the shared scope panel (scope_panel.cpp) on the B-scope axes.
#include <memory>

#include "gui/app/panel.hpp"
#include "gui/panels/geo/scope_panel.hpp"

namespace sim::gui::panels {

std::unique_ptr<Panel> make_b_scope_panel() { return geoview::make_scope_panel(geoview::GeoScreen::B_SCOPE); }

}  // namespace sim::gui::panels
