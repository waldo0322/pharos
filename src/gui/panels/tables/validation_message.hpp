// SPDX-License-Identifier: MIT
// The validation messages the EVENTS screen shows in EDIT and READY (CH13 13.2.10, 13.3.4): ViewModel::validation, which
// the shell fills in EDIT and READY from the editor's last finished validation (gui/model/validation_message.hpp).
#pragma once

#include <span>

#include "gui/model/validation_message.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui {

inline std::span<const ValidationMessage> validation_messages(const ViewModel& vm) noexcept { return vm.validation; }

}  // namespace sim::gui
