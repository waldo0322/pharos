// SPDX-License-Identifier: MIT
// tests/unit/campaign/campaign_test_util.hpp: fixtures of the campaign tests. The embedded schema and registry, a
// SharedData as the entry point builds it, the tree and output folders, file helpers, and campaign files written at
// test time next to the output (their campaign.base is the relative path from there to a scenario of the tree).
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "app/shared_data.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"

namespace ctest {

namespace fs = std::filesystem;

const sim::core::config::Schema& schema();
const sim::core::registry::Registry& registry();
// SharedData of the process (embedded schema and registry, the build's plug-ins, the tree as deployment root,
// spec version 1.0.0, the SHA-256 of the test executable as build.exe_sha256).
const sim::app::SharedData& shared();

fs::path repo_root();
fs::path out_root();
// A fresh empty folder <out>/<tag>.
fs::path fresh(std::string_view tag);

std::string read_text(const fs::path& p);
void write_text(const fs::path& p, std::string_view bytes);
std::string sha256_hex(std::string_view bytes);
std::vector<std::string> lines_of(std::string_view text);

// The generic UTF-8 path of target relative to dir.
std::string relative_path(const fs::path& target, const fs::path& dir);
// Writes <dir>/<name> with every "@BASE@" in text replaced by the relative path from dir to scenarios/<scenario>.toml.
fs::path write_campaign(const fs::path& dir, std::string_view name, std::string text,
                        std::string_view scenario = "scn_blair_t1");

}  // namespace ctest
