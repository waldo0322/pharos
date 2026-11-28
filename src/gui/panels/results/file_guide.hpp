// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace sim::gui::results {

struct GuideColumn {
  std::string name;
  std::string_view unit, meaning;
};
std::string_view file_role(std::string_view file);
GuideColumn guide_column(std::string_view file, std::string_view name);
std::vector<GuideColumn> read_csv_header(const std::filesystem::path& path);

}  // namespace sim::gui::results
