// SPDX-License-Identifier: MIT
// The SCENARIO screen of CH13 13.2.1: the section tree in the order of the CH10 10.2.1 table with the
// key rows (path, value input, unit, resolved value with its layer, revert), the target group and target lists (add,
// duplicate, delete, reorder after a confirmation) with the form of the chosen element's kind, the preset list in
// meta.presets order (drag or move buttons), the unknown keys, "new from template", and the preview of Algorithm 13.7.
// Plugged into the shell by the unit gui_panel_scenario; the data source besides the view model
// is the editor model (editor_link.hpp).
#pragma once

#include <memory>

#include "gui/app/panel.hpp"

namespace sim::gui::panels {

std::unique_ptr<Panel> make_scenario_panel();

}  // namespace sim::gui::panels
