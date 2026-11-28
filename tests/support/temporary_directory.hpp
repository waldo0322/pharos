// SPDX-License-Identifier: MIT
#pragma once

#include <filesystem>
#include <string>
#include <system_error>

namespace test_support {

// File-lifecycle tests need exclusive access while replacing, deleting, and reopening their own run folders.
class TemporaryDirectory {
 public:
  explicit TemporaryDirectory(const std::filesystem::path& configured) {
    auto parent = std::filesystem::temp_directory_path();
    // The campaign fixtures express scenario paths relative to the deployment on the same volume.
    if (parent.root_name() != configured.root_name()) parent = configured.parent_path();
    const auto prefix = "pharos_" + configured.filename().string() + "_";
    for (unsigned index = 0;; ++index) {
      path_ = parent / (prefix + std::to_string(index));
      if (std::filesystem::create_directory(path_)) break;
    }
  }
  TemporaryDirectory(const TemporaryDirectory&) = delete;
  TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
  ~TemporaryDirectory() {
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
  }
  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

}  // namespace test_support
