// SPDX-License-Identifier: MIT
// Starts pu_platform_child.exe (next to the test executable) in one of its modes and collects its exit code and
// output. Console signals and console code-page changes stay inside the child's own console, so the console of
// the build that runs the tests is never touched.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace platform_test {

enum class ChildConsole {
  own,            // a new console without a window (CREATE_NO_WINDOW); the child is its only process
  own_new_group,  // the same, and the child leads a new process group (CREATE_NEW_PROCESS_GROUP)
  shared,         // the console of the test process, if it has one
};

struct ChildResult {
  bool started = false;
  bool timed_out = false;
  std::uint32_t exit_code = 0;
  std::string out;  // bytes the child wrote to standard output
  std::string err;  // bytes the child wrote to standard error
};

ChildResult run_child(const std::string& mode, ChildConsole console, const std::filesystem::path& scratch);

}  // namespace platform_test
