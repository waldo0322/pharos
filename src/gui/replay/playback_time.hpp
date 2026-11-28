// SPDX-License-Identifier: MIT
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <pharos/types.hpp>
#include "gui/model/strings.hpp"

namespace sim::gui::replay {

// Convert typed seconds without losing microseconds. A rejected entry leaves the clock alone.
std::optional<Time> playback_time_input(std::string_view value, Time end, const Strings& strings,
                                        std::string& feedback);

}  // namespace sim::gui::replay
