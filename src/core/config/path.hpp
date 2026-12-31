// SPDX-License-Identifier: MIT
// src/core/config/path.hpp (sim_core). Configuration paths and selectors of CH10 10.1.3 and the --set argument:
//   path     := segment ( "." segment )*
//   segment  := name [ "[" selector "]" ]
//   name     := [A-Za-z0-9_-]+                    ; one TOML bare key
//   selector := [A-Za-z][A-Za-z0-9_-]{0,31}       ; value of the 'name' field of an array element
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/toml_tree.hpp"

namespace sim::core::config {

struct PathSegment {
  std::string name;
  std::string selector;  // empty when the segment has none
};

struct ConfigPath {
  std::vector<PathSegment> segments;
  // The dotted path without selectors ("target.segments.alt_m" of "target[a1].segments.alt_m").
  std::string plain() const;
};

// Parses a path. On a grammar error returns nothing and sets *why (English).
std::optional<ConfigPath> parse_path(std::string_view text, std::string* why = nullptr);

// One value of a layer L4 (campaign cell) or L5 (--set): a path and the value it sets (CH10 10.1.3, 10.8.2).
struct Assignment {
  std::string path;  // path text (10.1.3)
  serial::TomlValue value;
  bool dropped = false;  // An unknown key in warning mode still needs a valid path and selector.
};

// --set <path>=<text> (CH10 10.1.3): the path is the text before the first '=', and <text> is read as the TOML
// line "x = <text>". issues holds the S0 issues of that line; path is empty when the argument has no '='.
struct ParsedSet {
  Assignment assignment;
  std::vector<serial::TomlIssue> issues;
  bool has_equals = false;
};
ParsedSet parse_set(std::string_view argument);

}  // namespace sim::core::config
