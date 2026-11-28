// SPDX-License-Identifier: MIT
// The SETTINGS screen of CH13 13.2.2: the form generated from the embedded configuration schema,
// one input per element with the widget of the 13.2.2 type table, in the section order of the CH10 10.2.1 table;
// track-class tables that can be added and deleted (inherited values with the "inherited" mark); the [models]
// variant lists with the registry "info" window. Plugged into the shell by the unit gui_panel_settings;
// the data source besides the view model is the editor model (editor_link.hpp).
#pragma once

#include <memory>

#include "gui/app/panel.hpp"

namespace sim::gui::panels {

std::unique_ptr<Panel> make_settings_panel();

}  // namespace sim::gui::panels
