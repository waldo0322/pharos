// SPDX-License-Identifier: MIT
// Runs the production CLI commands with a test-only registry entry and factory table.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "app/cli.hpp"
#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/schema.hpp"
#include "generated/build_info.hpp"

extern const sim::plugin::detail::Registration sim_reg_pattern;

namespace {
using namespace sim;
namespace fs = std::filesystem;

std::string read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("unable to open test input");
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

serial::Value json(std::string_view bytes) {
  auto parsed = serial::parse_json(bytes);
  if (!parsed.ok) throw std::runtime_error("invalid test input JSON");
  return std::move(parsed.value);
}

core::registry::Registry pattern_registry() {
  const auto bytes = core::registry::embedded::registry_jcs();
  auto root = json({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
  root.find("registry/alg.toml")->find("entry")->push_back(json(R"({
    "id":"ALG-EXT-PATTERN-v1","version":"1","title":"Beam-end policy example","area":"ALG",
    "role":"CONTROL","result_impact":"RESULT","status":"ACTIVE","basis":"DESIGN","deviation":[],
    "adr":["EXT:pattern"],"default_variant":"STANDARD","used_if":"plugin ALG-EXT-PATTERN-v1",
    "layers":["L1","L3"],"chapter":"EXT","domain":"Confirmed tracks","numeric":["NONE"],"rng":[],
    "validation":{"tv":[],"tst":[]},"approx":"None","code":["tests/unit/cli/pattern_policy.cpp"],
    "equations":[],"citations":[],
    "variant":[{"name":"STANDARD","source":"EXT:pattern","tag":"A","implemented":true,"class":"STANDARD"}]
  })"));
  std::string jcs;
  if (!serial::write_jcs(root, jcs).ok()) throw std::runtime_error("test registry serialization failed");
  core::registry::LoadError error;
  auto reg = core::registry::Registry::from_jcs(jcs, hash::to_hex(hash::sha256(jcs)), &error);
  if (!reg) throw std::runtime_error(error.path + " " + error.message);
  return std::move(*reg);
}
}  // namespace

// The test supplies ASCII arguments relative to its temporary directory.
int main(int argc, char** argv) {
#ifdef _WIN32
  if (_set_FMA3_enable(0) != 0) return 1;
#endif
  try {
    const fs::path repo(PILOT_REPO_ROOT_U8);
    const std::vector<std::string> args(argv + 1, argv + argc);
    if (args.size() == 2 && args.front() == "--check-manifest") {
      const auto schema = serial::JsonSchema::compile(json(read(repo / "schemas/manifest.schema.json")));
      if (!schema) throw std::runtime_error("invalid manifest schema");
      const auto valid = schema->validate(json(read(args.back())));
      if (!valid.ok) throw std::runtime_error(valid.failure.instance_path + " " + valid.failure.detail);
      return 0;
    }
    const auto reg = pattern_registry();
    const auto builtins = app::registration_table();
    std::vector<const plugin::detail::Registration*> table(builtins.begin(), builtins.end());
    table.push_back(&sim_reg_pattern);
    std::sort(table.begin(), table.end(), [](auto* a, auto* b) { return a->alg_id < b->alg_id; });
    for (const auto& error : app::cli::self_check(reg, table)) throw std::runtime_error(error);
    const auto schema = core::config::Schema::load_embedded();
    if (!schema) throw std::runtime_error("invalid configuration schema");
    app::cli::StdStreams io;
    const auto digest = hash::to_hex(hash::sha256(read(platform::executable_path())));
    const app::cli::Process process{reg, *schema, table, repo, std::string(build_info::kSpecVersion), digest,
                                    0, nullptr, nullptr, io};
    return app::cli::run_arguments(args, process);
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
