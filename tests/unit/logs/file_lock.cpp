// SPDX-License-Identifier: MIT
// tests/unit/logs/file_lock.cpp. See file_lock.hpp.
#include "file_lock.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace logs_test {

FileLock::FileLock(const std::filesystem::path& file) {
  HANDLE h = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  OVERLAPPED ov{};
  if (!LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, MAXDWORD, MAXDWORD, &ov)) {
    CloseHandle(h);
    return;
  }
  handle_ = h;
}

FileLock::~FileLock() { release(); }

void FileLock::release() noexcept {
  if (handle_ == nullptr) return;
  CloseHandle(static_cast<HANDLE>(handle_));   // closing the handle releases its locks
  handle_ = nullptr;
}

}  // namespace logs_test
