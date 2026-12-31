// SPDX-License-Identifier: MIT
// src/core/config/writer.hpp (sim_core). The canonical form of the resolved files of CH10 10.1.8
// (config.resolved.toml, and the layout scenario.resolved.toml shares): one header comment, sections in the
// order of 10.2.1, direct values in key byte order, sub-tables depth first, [[target]] in TargetId order and
// [[target_group]] in file order with dotted element keys, value text of rule 4.
#pragma once

#include <string>
#include <string_view>

#include "core/serial/toml_tree.hpp"

namespace sim::core::config {

// File format version in the header and meta.generator, independent of the program version.
inline constexpr char kResolvedFileVersion[] = "1.0.0";

// The text of a resolved tree. version is the resolved-file version (rule 1, meta.generator). The tree is written
// as given: callers pass C (or S) with targets already in TargetId order.
std::string write_canonical(const serial::TomlValue& tree, std::string_view version);

// The tree of config.resolved.toml (Algorithm 10.1): C with meta.resolution = "CONFIG" and meta.generator =
// version. run.master_seed and run.index of C already hold M and r.
serial::TomlValue config_file_tree(const serial::TomlValue& c, std::string_view version);

}  // namespace sim::core::config
