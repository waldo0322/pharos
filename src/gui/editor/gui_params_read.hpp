// SPDX-License-Identifier: MIT
// The 40 gui.* keys of CH13 13.6.1 read from a resolved configuration C (or the tree of a run's config.resolved.toml):
// the values the shell applies to the display state at the two moments of 13.3.1. A key missing from the tree keeps
// the 13.6.1 default of GuiParams; the resolver has already checked types and ranges.
#pragma once

#include "core/serial/toml_tree.hpp"
#include "gui/model/gui_params.hpp"

namespace sim::gui::editor {

GuiParams gui_params_of(const serial::TomlValue& c);

}  // namespace sim::gui::editor
