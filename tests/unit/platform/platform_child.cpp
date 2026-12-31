// SPDX-License-Identifier: MIT
// pu_platform_child.exe: the console and interrupt functions of sim_platform exercised in a process of their own
// (started by test_console.cpp through child_process.cpp). Exit code 0 or 5 (kInterruptExitCode) is the
// expected end of a mode; any other code names the step that failed.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "app/platform/platform.hpp"

namespace {

namespace sp = sim::platform;

bool wait_for(const std::atomic<int>& counter, int value) {
  for (int i = 0; i < 5000; ++i) {
    if (counter.load() == value) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return false;
}

// UTF-8 console output and LF line ends (Algorithm 2.4, 2.5.6).
int mode_console() {
  sp::console_init();
  if (GetConsoleOutputCP() != CP_UTF8) return 11;
  std::fputs("key=value\n\xEB\x85\xBC\xEB\xAC\xB8\n", stdout);
  std::fputs("E-RES FMA3_DISABLE\n", stderr);
  std::fflush(stdout);
  std::fflush(stderr);
  return 0;
}

// Started with a console of its own: this process is the only user, so it detaches (2.5.7).
int mode_detach_own() {
  if (GetConsoleOutputCP() == 0) return 12;  // no console to begin with
  if (!sp::detach_console_if_sole_user()) return 13;
  DWORD ids[2];
  if (GetConsoleProcessList(ids, 2) != 0) return 14;  // still attached
  return 0;
}

// Started on the console of the test process: other processes use it, so it stays attached.
int mode_detach_shared() {
  DWORD ids[2];
  const DWORD before = GetConsoleProcessList(ids, 2);
  if (sp::detach_console_if_sole_user()) return 15;
  if (GetConsoleProcessList(ids, 2) != before) return 16;
  return 0;
}

// First signal counted while the process goes on; second signal ends the process with exit code 5 (2.6.6).
// preset = 1 is the case of a command that treats the first signal as the second.
int mode_signal(DWORD event, DWORD group, int preset) {
  SetConsoleCtrlHandler(nullptr, FALSE);  // undo an inherited "ignore Ctrl+C" of the test environment
  static std::atomic<int> counter{0};  // sim_app owns the flag for the whole process (2.4.6 exception (2))
  counter.store(preset);
  if (!sp::install_interrupt_handler(&counter)) return 20;
  if (preset == 0) {
    if (!GenerateConsoleCtrlEvent(event, group)) return 21;
    if (!wait_for(counter, 1)) return 22;
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    if (counter.load() != 1) return 23;  // the first signal did not end the process and was counted once
  }
  if (!GenerateConsoleCtrlEvent(event, group)) return 24;
  std::this_thread::sleep_for(std::chrono::seconds(10));
  return 25;  // the process should have ended in the handler
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc != 2) return 2;
  const wchar_t* m = argv[1];
  if (std::wcscmp(m, L"lock_exit") == 0) {
    const sp::FileLock lock(L"run.lock");
    if (lock.status() != sp::FileLock::Status::held) return 26;
    std::_Exit(0);  // no stack unwinding
  }
  if (std::wcscmp(m, L"console") == 0) return mode_console();
  if (std::wcscmp(m, L"detach_own") == 0) return mode_detach_own();
  if (std::wcscmp(m, L"detach_shared") == 0) return mode_detach_shared();
  if (std::wcscmp(m, L"ctrl_c") == 0) return mode_signal(CTRL_C_EVENT, 0, 0);
  if (std::wcscmp(m, L"ctrl_break") == 0) return mode_signal(CTRL_BREAK_EVENT, GetCurrentProcessId(), 0);
  if (std::wcscmp(m, L"ctrl_c_preset") == 0) return mode_signal(CTRL_C_EVENT, 0, 1);
  return 3;
}
