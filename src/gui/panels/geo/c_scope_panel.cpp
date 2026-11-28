// SPDX-License-Identifier: MIT
// C-SCOPE (CH13 13.2.6): B (deg) across [-B_max, B_max], E (deg) up [e_b - E_max, e_b + E_max]; the tilt line e_b, the
// beam footprints (EQ-13-017), the detections of the last 5 s with their +-1 sigma cross and the C-scope ellipse
// EQ-13-027. The screen is the shared scope panel (scope_panel.cpp) on the C-scope axes.
#include <memory>

#include "gui/app/panel.hpp"
#include "gui/panels/geo/scope_panel.hpp"

namespace sim::gui::panels {

std::unique_ptr<Panel> make_c_scope_panel() { return geoview::make_scope_panel(geoview::GeoScreen::C_SCOPE); }

}  // namespace sim::gui::panels
