// SPDX-License-Identifier: MIT
#pragma once

#include <filesystem>
#include <set>
#include <string>

#include <catch2/catch_test_macros.hpp>

namespace log_test {

// CH12 12.1a.1, with GOSPA disabled.
inline void check_run_files(const std::filesystem::path& dir, int level) {
  std::set<std::string> expected = {"DONE", "README.txt", "manifest.json", "model_card.md", "config.resolved.toml",
                                    "scenario.resolved.toml", "summary.csv", "quant.csv", "targets.csv"};
  if (level >= 1) expected.insert({"tracks.csv", "events.csv", "eval_events.csv"});
  if (level >= 2) expected.insert({"looks.csv", "truth.csv", "grid_err.csv"});
  if (level >= 3) expected.insert({"dwells.csv", "detections.csv", "updates.csv"});
  REQUIRE(std::filesystem::is_directory(dir));
  std::set<std::string> actual;
  for (const auto& entry : std::filesystem::directory_iterator(dir)) {
    CHECK(entry.is_regular_file());
    actual.insert(entry.path().filename().string());
  }
  CHECK(actual == expected);
}

}  // namespace log_test
