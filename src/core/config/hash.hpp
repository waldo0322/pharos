// SPDX-License-Identifier: MIT
// src/core/config/hash.hpp (sim_core). The configuration hashes: H_cfg and H_scn of CH10 EQ-10-003 / EQ-10-004
// (J of EQ-10-002, the exclusion set X of 10.1.9, pruning of emptied tables, RFC 8785, SHA-256) and h_cfg of
// CH02 EQ-02-002 (the whole tree, manifest config.hash).
#pragma once

#include <span>
#include <string>
#include <vector>

#include "core/config/schema.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::core::config {

// X of CH10 10.1.9 as prune patterns: every hash = false element of the schema, plus the target fields 10.1.9
// lists that have no schema row (target.origin.*, target.derived.*). Byte order, no duplicates.
std::vector<std::string> hash_exclusions(const Schema& schema);

// UTF8(JCS(J(tree \ X))): the text H_cfg and H_scn hash; tables emptied by the removal are deleted.
std::string canonical_json(const serial::TomlValue& tree, std::span<const std::string> exclusions);

// EQ-10-003 / EQ-10-004: SHA-256 of canonical_json, 64 lower-case hexadecimal digits.
std::string config_hash(const serial::TomlValue& tree, std::span<const std::string> exclusions);

// EQ-02-002: SHA-256 of JCS(J(tree)) without exclusion (the tree of config.resolved.toml).
std::string full_config_hash(const serial::TomlValue& tree);

}  // namespace sim::core::config
