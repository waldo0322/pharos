// SPDX-License-Identifier: MIT
// tests/unit/logs/file_lock.hpp. Write and close failures injected into the CSV writers: an exclusive byte-range lock
// on a whole file, held through a second handle (Win32 LockFileEx), makes every write of the writer's own handle fail
// while the lock is held. The Windows headers stay in file_lock.cpp (their ERROR macro collides with the event names).
#pragma once

#include <filesystem>

namespace logs_test {

class FileLock {
 public:
  explicit FileLock(const std::filesystem::path& file);
  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;
  ~FileLock();

  bool held() const noexcept { return handle_ != nullptr; }
  void release() noexcept;

 private:
  void* handle_ = nullptr;
};

}  // namespace logs_test
