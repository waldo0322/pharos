// SPDX-License-Identifier: MIT
// Where the three editor screens (CH13 13.2.1 - 13.2.3) find the editor model besides the view model: the EditorLink
// of gui/model/editor_link.hpp behind the window's ShellActions (the shell implements it).
#pragma once

#include "gui/app/panel.hpp"
#include "gui/model/editor_link.hpp"

namespace sim::gui::editor_panels {

// The editor of the window the screen is drawn in; {} when its ShellActions has no link.
EditorScreens editor_screens(PanelContext& ctx);

}  // namespace sim::gui::editor_panels
