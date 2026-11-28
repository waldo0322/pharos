// SPDX-License-Identifier: MIT
#pragma once

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>

namespace guide_test {

inline void check_folder(const std::filesystem::path& dir) {
  std::set<std::string> files, inventory;
  std::map<std::string, std::string> headers, documented;
  for (const auto& entry : std::filesystem::directory_iterator(dir)) {
    if (!entry.is_regular_file()) continue;
    const auto name = entry.path().filename().string();
    files.insert(name);
    if (entry.path().extension() == ".csv") {
      std::ifstream csv(entry.path());
      REQUIRE(std::getline(csv, headers[name]));
    }
  }
  std::ifstream guide(dir / "README.txt");
  std::string line;
  REQUIRE(std::getline(guide, line));
  while (std::getline(guide, line) && !line.empty()) {
    REQUIRE(inventory.insert(line.substr(0, line.find(' '))).second);
  }
  CHECK(inventory == files);
  std::string section;
  while (std::getline(guide, line)) {
    if (line.ends_with(".csv") && line.find(' ') == std::string::npos) {
      section = line;
      REQUIRE(documented.emplace(section, "").second);
    } else if (!section.empty() && line.starts_with("  ")) {
      const auto unit = line.find(" [", 2);
      const auto description = line.find("] ", unit);
      REQUIRE(unit != std::string::npos);
      REQUIRE(description != std::string::npos);
      CHECK(description > unit + 2);
      CHECK(description + 2 < line.size());
      auto& header = documented.at(section);
      if (!header.empty()) header += ',';
      header += line.substr(2, unit - 2);
    } else {
      section.clear();
    }
  }
  CHECK(documented == headers);
}

}  // namespace guide_test
