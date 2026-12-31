// SPDX-License-Identifier: MIT
// Test-only Win32 code (outside the CH02 2.1.3 target table): CreateProcessW with console flags.
#include "unit/platform/child_process.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "app/platform/platform.hpp"
#include "unit/platform/platform_test_util.hpp"

namespace platform_test {
namespace {

constexpr DWORD kTimeoutMs = 30000;

HANDLE inheritable_file(const std::filesystem::path& p) {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  return CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

}  // namespace

ChildResult run_child(const std::string& mode, ChildConsole console, const std::filesystem::path& scratch) {
  ChildResult res;
  const std::filesystem::path exe = sim::platform::executable_path().parent_path() / "pu_platform_child.exe";
  const std::filesystem::path out_path = scratch / (mode + ".out");
  const std::filesystem::path err_path = scratch / (mode + ".err");
  const HANDLE out = inheritable_file(out_path);
  const HANDLE err = inheritable_file(err_path);
  if (out == INVALID_HANDLE_VALUE || err == INVALID_HANDLE_VALUE) return res;

  std::wstring cmd = L"\"" + exe.wstring() + L"\" " + std::wstring(mode.begin(), mode.end());
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = nullptr;
  si.hStdOutput = out;
  si.hStdError = err;
  DWORD flags = 0;
  if (console == ChildConsole::own) flags = CREATE_NO_WINDOW;
  if (console == ChildConsole::own_new_group) flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
  PROCESS_INFORMATION pi{};
  const BOOL started =
      CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, flags, nullptr, scratch.c_str(), &si, &pi);
  CloseHandle(out);
  CloseHandle(err);
  if (!started) return res;
  res.started = true;
  if (WaitForSingleObject(pi.hProcess, kTimeoutMs) != WAIT_OBJECT_0) {
    res.timed_out = true;
    TerminateProcess(pi.hProcess, 99);
    WaitForSingleObject(pi.hProcess, INFINITE);
  }
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  res.exit_code = code;
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  res.out = read_file(out_path);
  res.err = read_file(err_path);
  return res;
}

}  // namespace platform_test
