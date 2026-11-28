// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string_view>

#include "gui/app/gui_main.hpp"

namespace gtest {

std::unique_ptr<sim::gui::IGuiScript> workflow(const std::filesystem::path& dir, bool keys, bool reopen);

void collect_widgets();
std::optional<std::array<float, 2>> widget_center(std::string_view label, unsigned occurrence = 0, bool include_disabled = false);
bool select_drawn_tab(std::string_view id);

std::unique_ptr<sim::gui::IGuiScript> scene_accept(const std::filesystem::path& dir,
    std::array<std::string, 4> partners, bool default_pace, std::chrono::steady_clock::time_point launched,
    bool busy = false, bool policy_rerun = false);

}  // namespace gtest
