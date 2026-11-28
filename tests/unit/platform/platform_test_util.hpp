// SPDX-License-Identifier: MIT
// Helpers for the sim_platform tests: a scratch folder next to the test executable (the build tree), so that
// no test reads an environment variable for a temporary folder (CH02 2.5.5).
//
// The build tree may sit in a folder that a file-synchronization service watches. Such a service opens new files for
// a moment, so (1) each process gets its own scratch folder and removes older ones only when they are free, and (2) a
// rename that must succeed retries while it is busy, exactly as CH12 Algorithm 12.1 does (up to 10 retries, 100 ms
// apart).
#pragma once

#include <process.h>  // _getpid

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#include "app/platform/platform.hpp"

namespace platform_test {

// Empty folder <bin>/platform_scratch/<pid>/<name>.
inline std::filesystem::path scratch_dir(std::string_view name) {
  const std::filesystem::path root = sim::platform::executable_path().parent_path() / "platform_scratch";
  const std::string own = std::to_string(_getpid());
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(root, ec)) {
    if (e.path().filename() != own) std::filesystem::remove_all(e.path(), ec);  // best effort
  }
  const std::filesystem::path d = root / own / name;
  std::filesystem::create_directories(d);
  return d;
}

inline void write_file(const std::filesystem::path& p, std::string_view bytes) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

inline std::string read_file(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Calls op() and repeats it while it reports busy, up to 10 more times 100 ms apart (CH12 Algorithm 12.1).
template <class Op>
sim::platform::IoResult retry_while_busy(Op op) {
  sim::platform::IoResult r = op();
  for (int i = 0; i < 10 && r.status == sim::platform::IoStatus::busy; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    r = op();
  }
  return r;
}

inline sim::platform::IoResult rename_retry(const std::filesystem::path& from, const std::filesystem::path& to) {
  return retry_while_busy([&] { return sim::platform::rename_write_through(from, to); });
}

}  // namespace platform_test
