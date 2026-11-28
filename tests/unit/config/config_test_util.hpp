// SPDX-License-Identifier: MIT
// tests/unit/config/config_test_util.hpp: shared fixtures of the config unit tests (the embedded registry and
// schema, fixture registries built from the embedded bytes, an in-memory file source over the tree, a test
// plug-in registration table and resolve helpers).
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/json.hpp"

namespace cfgtest {

namespace cfg = sim::core::config;
namespace reg = sim::core::registry;
namespace fs = std::filesystem;

const cfg::Schema& schema();
const reg::Registry& registry();

// The embedded registry with edits applied to its J form (fixture registries of the unit tests, CH14). The
// hash is recomputed, so the result is a valid registry of its own H_reg.
reg::Registry fixture_registry(const std::function<void(sim::serial::Value& files)>& edit);
// The entry object of an item in the J form of the registry files.
sim::serial::Value* find_entry(sim::serial::Value& files, std::string_view id);

fs::path repo_root();
std::string read_text(const fs::path& p);
fs::path scenario_path(std::string_view name);  // scenarios/<name>.toml of the tree

// Files of the tree, with in-memory overrides by path.
class MemoryFiles final : public cfg::FileSource {
 public:
  void put(const fs::path& p, std::string bytes);
  std::optional<std::string> read(const fs::path& p) const override;

 private:
  std::map<fs::path, std::string> files_;
};

// Registration entries for S2: stand-ins of the built-in ALG items (factories are never called at S2). The ALG-EDF-v1
// stand-in computes requires_may_change_of as CH09 9.1.3 says with class_dwells (CH02 2.7.2).
cfg::RegistrationTable test_plugins();

struct Run {
  cfg::ResolveResult result;
  std::vector<std::string> rules() const;          // rule tokens in message order
  std::string lines() const;                       // all message lines, for INFO
  bool has(std::string_view rule) const;
  const cfg::Message* first(std::string_view rule) const;
  std::size_t count(std::string_view rule) const;
};

struct Case {
  std::string scenario = "scn_arc_single";
  std::function<void(std::string&)> edit;          // edits the scenario bytes
  std::map<std::string, std::string> presets;      // preset name -> bytes override (presets/<name>.toml)
  std::vector<std::string> set_list;
  std::optional<cfg::CampaignCell> cell;
  std::optional<std::int64_t> seed;
  const reg::Registry* registry = nullptr;         // embedded registry when null
  const cfg::Schema* schema = nullptr;             // embedded schema when null
  cfg::RegistrationTable plugins = test_plugins();
  bool allow_unknown = false;
};
Run resolve(const Case& c);

// Replaces the first occurrence of from (which must occur).
void replace(std::string& s, std::string_view from, std::string_view to);

inline constexpr std::string_view kVersion = "0.0.0-pilot";

}  // namespace cfgtest
