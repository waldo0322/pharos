// SPDX-License-Identifier: MIT
// src/core/config/layers.hpp (sim_core). The configuration layers L2 - L5 of CH10 EQ-10-001 and the merged tree
// D of Algorithm 10.1 with the source of every declared value (CH10 10.5.1 / 10.5.3 <source>, the "declared"
// atom of 10.1.6a, CFG_LAMBDA "declared by any layer").
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/config/messages.hpp"
#include "core/config/path.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::core::config {

// meta.resolution of a scenario file (CH10 10.2.2).
enum class Resolution : std::uint8_t { kNone, kConfig, kFull };

enum class LayerRole : std::uint8_t { kPreset, kScenario, kCampaignCell, kCli };

struct Layer {
  LayerRole role = LayerRole::kScenario;
  std::uint8_t file_bit = 0;  // kFilePreset, kFileScenario, kFileCampaignSet or kFileCli (schema.hpp)
  Source source;              // rank, number and where of the layer; line and column are per value
  serial::TomlValue tree;     // file layers (L2, L3)
  std::vector<Assignment> assignments;  // L4 (campaign cell) and L5 (one --set)
  Resolution resolution = Resolution::kNone;  // L3 only
  int format_minor = 0;                       // MINOR of meta.format_version (file layers)

  bool is_file() const noexcept { return role == LayerRole::kPreset || role == LayerRole::kScenario; }
  // The source of a value of this layer at a parsed position.
  Source at(serial::SourcePos p) const;
};

// Map from a concrete tree position to the source that declared it. Keys are dotted paths with [i] for elements
// of the arrays of tables target and target_group ("target[0].arc.alt_m"); an array value is one entry.
using Origins = std::map<std::string, Source, std::less<>>;

// The merged tree D (layers 2 - 5, Algorithm 10.1) with the sources of its values. meta is the meta table of L3
// (10.1.4: [meta] is not merged).
struct Merged {
  serial::TomlValue tree;
  Origins origins;
  // Class keys a child class received from its parent (10.2.5): no declarations of the child, so dropping them
  // with an unused child warns nothing (the parent's own declarations are warned where they stand).
  std::set<std::string, std::less<>> inherited;
  // The parent of every class that declared inherit (child -> parent), kept after inherit is removed: the
  // REFERENCE_CHANGED comparison of an inheriting class uses the parent's registry values (CH10 10.1.6).
  std::map<std::string, std::string, std::less<>> class_parents;

  // Source of the value or table at key; the registry when no layer set it (CH10 10.5.3).
  Source source_of(std::string_view key) const;
};

// EQ-10-001 for a file layer: tables merge key by key, every other value (arrays included) replaces; [meta] is
// taken from L3 only; target and target_group come from L3 only (S1 refuses them elsewhere).
void merge_file(Merged& d, const Layer& layer);

// A layer L4 / L5 value: the path selects an existing target or target_group element by name; arrays of tables
// gain no element (CFG_PATH, CH10 10.1.3).
void merge_assignment(Merged& d, const Layer& layer, const Assignment& a, ValidationLog& log);

// "target[<name>]" for element i of target or target_group (the element's name when it is a valid selector,
// otherwise its index) followed by the rest of an origin key; the <path> field of messages (CH10 10.5.3).
std::string display_path(const serial::TomlValue& tree, std::string_view key);
// Origin key of field f of element i of section ("target", "target_group").
std::string element_key(std::string_view section, std::size_t i, std::string_view field = {});
std::string join_key(std::string_view prefix, std::string_view name);

}  // namespace sim::core::config
