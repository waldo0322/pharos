// SPDX-License-Identifier: MIT
// The public index and its built-in counts (registry_index.md section 13) exclude ALG-EXT- entries (CH02 2.7a.5).
// These tests count the same set of entries.
#pragma once

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/registry/ids.hpp"
#include "core/serial/toml_tree.hpp"
#include "regtool.hpp"

namespace regtest {

// The registry files of F of a tree (Algorithm 2.7: every *.toml under registry/ except registry/status/), as path(f)
// and bytes, in directory order.
inline std::vector<sim::regtool::InputFile> registry_files(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  std::vector<sim::regtool::InputFile> in;
  for (const auto& e : fs::recursive_directory_iterator(root / "registry")) {
    if (!e.is_regular_file() || e.path().extension() != ".toml") continue;
    const auto rel = fs::relative(e.path(), root).generic_u8string();
    const std::string path(rel.begin(), rel.end());
    if (path.rfind("registry/status/", 0) == 0) continue;
    std::ifstream f(e.path(), std::ios::binary);
    in.push_back(sim::regtool::InputFile{path, std::string(std::istreambuf_iterator<char>(f),
                                                           std::istreambuf_iterator<char>())});
  }
  return in;
}

// The [[entry]] elements of the files whose ID does not begin with ALG-EXT-.
inline std::size_t builtin_entry_count(const std::vector<sim::regtool::ParsedFile>& files) {
  std::size_t n = 0;
  for (const sim::regtool::ParsedFile& f : files) {
    const sim::serial::TomlValue* es = f.tree.find("entry");
    if (es == nullptr || !es->is_array()) continue;
    for (const sim::serial::TomlValue& e : es->as_array()) {
      const sim::serial::TomlValue* id = e.find("id");
      if (id == nullptr || !id->is_string() || !sim::core::registry::is_extension_id(id->as_string())) ++n;
    }
  }
  return n;
}

// The same for the registry files of a tree; files that do not parse are left out.
inline std::size_t builtin_entry_count(const std::filesystem::path& root) {
  std::vector<sim::regtool::ParsedFile> parsed;
  std::vector<sim::regtool::Problem> problems;
  sim::regtool::parse_files(registry_files(root), parsed, problems);
  return builtin_entry_count(parsed);
}

}  // namespace regtest
