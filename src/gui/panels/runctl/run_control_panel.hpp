// SPDX-License-Identifier: MIT
// The RUN-CONTROL screen of CH13 13.2.4, plugged into the shell by the unit gui_panel_run_control.
// It draws the headless model of run_control_model.hpp and acts only through ShellActions,
// except for session.out_root (run_control_source.hpp).
#pragma once

#include <memory>

#include "gui/app/panel.hpp"

namespace sim::gui::panels {

std::unique_ptr<Panel> make_run_control_panel();

}  // namespace sim::gui::panels
