// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace sim::core {

// char8_t selects UTF-8 conversion independently of the system code page.
inline std::filesystem::path path_from_utf8(std::string_view utf8) {
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

}  // namespace sim::core
