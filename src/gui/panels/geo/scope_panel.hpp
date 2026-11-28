// SPDX-License-Identifier: MIT
// B-SCOPE and C-SCOPE (CH13 13.2.6): ImPlot screens on the EQ-13-016 axes. B-scope: B (deg) across, slant range (km)
// up; C-scope: B (deg) across, E (deg) up with the tilt line e_b, the beam footprints and the detections of the last
// 5 s. Both have the PPI layers that apply (layers.hpp); zoom and pan are ImPlot's, Home and F as on the PPI.
#pragma once

#include <memory>

#include "gui/app/panel.hpp"
#include "gui/panels/geo/layers.hpp"

namespace sim::gui::geoview {

std::unique_ptr<Panel> make_scope_panel(GeoScreen s);  // s = B_SCOPE or C_SCOPE

}  // namespace sim::gui::geoview
