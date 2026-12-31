// SPDX-License-Identifier: MIT
// Read optional display values into GuiParams. Missing fields retain their built-in values.
#pragma once

#include "core/serial/toml_tree.hpp"
#include "gui/model/gui_params.hpp"

namespace sim::gui::editor {

GuiParams gui_params_of(const serial::TomlValue& c);

}  // namespace sim::gui::editor
