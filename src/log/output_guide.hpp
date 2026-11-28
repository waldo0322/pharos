// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <span>
#include <string>
#include <string_view>

namespace sim::log {

// Include README.txt itself and the files produced by this run or campaign.
std::string output_guide(std::span<const std::string_view> files);

}  // namespace sim::log
