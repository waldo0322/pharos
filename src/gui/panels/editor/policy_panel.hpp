// SPDX-License-Identifier: MIT
// The POLICY screen of CH13 13.2.3: the L1, L2 and L3 slots (items that take several layers fill and
// lock them), the policy-name preview of CH08 8.6.2, the messages that decide whether the combination is allowed with
// the "add that item" button of combination rule 11, the PluginMeta table, the common variants shown with the
// policy, and the plug-in parameter forms [alg.<s>]. Plugged into the shell by the unit gui_panel_policy;
// the data source besides the view model is the editor model (editor_link.hpp).
#pragma once

#include <memory>

#include "gui/app/panel.hpp"

namespace sim::gui::panels {

std::unique_ptr<Panel> make_policy_panel();

}  // namespace sim::gui::panels
