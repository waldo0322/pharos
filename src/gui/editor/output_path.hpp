// SPDX-License-Identifier: MIT
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "app/platform/platform.hpp"

namespace sim::gui::editor {

// Relative session destinations are resolved against the installed simulator.
inline std::string full_output_path(std::string_view configured) {
  if (configured.empty()) return {};
  const std::u8string utf8(configured.begin(), configured.end());
  std::filesystem::path path(utf8);
  if (path.is_relative()) path = platform::deploy_root() / path;
  const auto bytes = path.lexically_normal().u8string();
  return {bytes.begin(),bytes.end()};
}

}  // namespace sim::gui::editor
