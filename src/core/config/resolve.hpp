// SPDX-License-Identifier: MIT
// src/core/config/resolve.hpp (sim_core). Stages S0 - S2 of CH10 Algorithm 10.1 RESOLVE: the scenario file, its
// presets (two search roots, 10.1.2), the campaign cell (L4) and --set (L5) to the resolved configuration C and
// H_cfg, with every validation message of those stages (10.5). Stage S3 (templates, groups, truth checks, S) is
// IScenarioResolver of sim_world (CH02 2.1.1); sim_app sequences the two and writes the files (CH02 Algorithm 2.3).
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/config/context.hpp"
#include "core/config/exploratory.hpp"
#include "core/config/layers.hpp"
#include "core/config/messages.hpp"
#include "core/config/model_rules.hpp"
#include "core/config/plugin_views.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::core::config {

// Where configuration bytes come from: the disk for the program, memory for tests and the GUI editor.
class FileSource {
 public:
  virtual ~FileSource() = default;
  // The bytes of a file, or nothing when it does not exist or cannot be read.
  virtual std::optional<std::string> read(const std::filesystem::path& p) const = 0;
};

class DiskFileSource final : public FileSource {
 public:
  std::optional<std::string> read(const std::filesystem::path& p) const override;
};

struct ScenarioInput {
  std::filesystem::path path;                // scenario file; base of the preset search and of message positions
  std::optional<std::string> unsaved_bytes;  // CH10 10.1.5 write_files = false: bytes not saved to path
};

// L4: the values of one campaign cell (CH10 10.8.2), applied in order.
struct CampaignCell {
  std::int64_t cell = 0;
  std::vector<Assignment> values;
};

struct ResolveOptions {
  std::filesystem::path deploy_root;          // parent of bin/ (10.1.2); the build folder of a source build
  std::vector<std::string> set_list;          // --set arguments, left to right (L5)
  std::optional<CampaignCell> campaign_cell;  // L4
  std::optional<std::int64_t> master_seed;    // M: --seed or campaign.master_seed; else run.master_seed
  std::optional<std::int64_t> run_index;      // r: --run-index or the campaign run number; else run.index or 0
  bool allow_unknown_keys = false;            // --allow-unknown-keys (W-CFGUNKNOWN)
  RegistrationTable plugins;                  // the plug-in registration table of the build (or a test table)
};

// One configuration file read (manifest config.files, CH10 10.1.2).
struct InputFile {
  LayerRole role = LayerRole::kScenario;
  std::string rel_path;  // the <source> spelling of 10.5.3
  std::string sha256;    // of the file bytes, 64 lower-case hexadecimal digits
};

// The resolved configuration of a run (CH02 2.4.5 core::ResolvedConfig).
struct ResolvedConfig {
  serial::TomlValue tree;                // C: every active key, run.master_seed = M, run.index = r; [models] holds
                                         // the items of U that have two or more variants (CH10 10.1.4)
  std::vector<std::string> used_items;   // U, ID byte order
  VariantMap variants;                   // run variant of every item of U
  std::vector<std::string> classes;      // track classes of the run, byte order (class_names())
  std::vector<std::string> plugins;      // policy.plugins in plug-in order
  std::string config_hash;               // H_cfg (EQ-10-003)
  std::int64_t master_seed = 0;          // M
  std::int64_t run_index = 0;            // r
  Resolution resolution = Resolution::kNone;  // of the scenario file read (10.1.8 re-reading)
  std::vector<InputFile> files;          // scenario first, then the presets in meta.presets order
  ExploratoryMarks exploratory;          // the reasons of CH10 10.1.6 found at S2 (S3 may add SCN_BLAIRGEO)

  const serial::TomlValue* find(std::string_view dotted) const { return tree.find_path(dotted); }
  // Run variant of an item of U (an item of one variant included); empty for items outside U.
  std::string_view variant_of(std::string_view item_id) const;
};

struct ResolveResult {
  std::optional<ResolvedConfig> config;  // present when no message is E-CFG
  ValidationLog log;                     // sorted by the key of 10.5.1
};

// A FULL scenario or the resolved configuration of a run on one (CH10 10.1.8).
bool has_expanded_targets(Resolution resolution, const serial::TomlValue& tree);

ResolveResult resolve_config(const ScenarioInput& input, const ResolveOptions& opt, const Schema& schema,
                             const registry::Registry& reg, const FileSource& files);

// The <rel_path> of CH10 10.5.3: relative to the deploy root when the file is below it, else relative to the
// scenario folder, else the file name; '/' separators.
std::string relative_source_path(const std::filesystem::path& file, const std::filesystem::path& deploy_root,
                                 const std::filesystem::path& scenario_dir);

}  // namespace sim::core::config
