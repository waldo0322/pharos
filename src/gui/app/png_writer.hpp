// SPDX-License-Identifier: MIT
// PNG file output of a captured frame through the Windows Imaging Component (operating system).
// Used by the skeleton's self-test only.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sim::gui {

// bgra: top-down rows of width x height pixels, 4 bytes each (B, G, R, A). path: UTF-8.
// Returns an empty string on success, else a short reason.
std::string write_png_bgra(const std::string& path_utf8, const std::vector<std::uint8_t>& bgra,
                           unsigned width, unsigned height);

}  // namespace sim::gui
