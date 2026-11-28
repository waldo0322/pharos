// SPDX-License-Identifier: MIT
// src/core/serial/toml_bridge.hpp (sim_serial). The one place where toml++ (CH02 2.10.7, pinned copy in
// third_party/tomlplusplus) is included, and the function that moves its parser output into the own tree
// (CH02 2.1.3, 2.8.5). Every translation unit that needs toml++ includes it through this header, so the toml++
// configuration below is the same in all of them (toml++ encodes it in inline namespaces).
#pragma once

#include <string_view>
#include <vector>

// SPEC-GAP: toml++ enables its Windows wide-string helpers by default on Windows, which declare and call the
// Win32 functions WideCharToMultiByte and MultiByteToWideChar (toml++/impl/std_string.inl). CH02 REQ-ARC-003 allows
// the Win32 API only in sim_platform and sim_gui, so the helpers are switched off here.
#ifndef TOML_ENABLE_WINDOWS_COMPAT
#define TOML_ENABLE_WINDOWS_COMPAT 0
#endif
#include <toml++/toml.hpp>

#include "core/serial/toml_tree.hpp"

namespace sim::serial {

// Moves a toml++ table into the own tree. Date-time values, inf and nan are reported as CFG_FORBIDDEN_TYPE issues
// and left out of the tree (a real that overflows binary64 never reaches a toml::table: toml++ refuses the parse,
// and parse_toml handles that). source: the parsed bytes, used to turn toml++ code-point columns into the UTF-8 byte
// columns of CH10 10.5.1 (empty: columns stay code-point columns). line1_offset: bytes removed before the source
// on line 1 (a stripped BOM), added to the line-1 columns.
TomlValue from_toml(const toml::table& t, std::string_view source, std::vector<TomlIssue>& issues,
                    std::uint32_t line1_offset = 0);

}  // namespace sim::serial
