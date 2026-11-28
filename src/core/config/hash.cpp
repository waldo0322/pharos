// SPDX-License-Identifier: MIT
// src/core/config/hash.cpp (sim_core). See hash.hpp.
#include "core/config/hash.hpp"

#include <algorithm>

#include "core/hash/sha256.hpp"
#include "core/serial/jcs.hpp"

namespace sim::core::config {

std::vector<std::string> hash_exclusions(const Schema& schema) {
  std::vector<std::string> x;
  for (const Element& e : schema.elements()) {
    if (!e.hash) x.push_back(e.path);
  }
  // CH10 10.1.9: the paths of X that have no schema element: origin.* and derived.* of resolved files.
  for (const char* p : {"target.origin.*", "target.derived.*"}) {
    x.emplace_back(p);
  }
  std::sort(x.begin(), x.end());
  x.erase(std::unique(x.begin(), x.end()), x.end());
  return x;
}

std::string canonical_json(const serial::TomlValue& tree, std::span<const std::string> exclusions) {
  serial::Value j = serial::to_json(tree);
  const std::vector<std::string_view> patterns(exclusions.begin(), exclusions.end());
  serial::prune_paths(j, patterns);
  std::string out;
  if (!serial::write_jcs(j, out).ok()) return {};
  return out;
}

std::string config_hash(const serial::TomlValue& tree, std::span<const std::string> exclusions) {
  return hash::to_hex(hash::sha256(canonical_json(tree, exclusions)));
}

std::string full_config_hash(const serial::TomlValue& tree) {
  return serial::jcs_sha256_hex(serial::to_json(tree));
}

}  // namespace sim::core::config
