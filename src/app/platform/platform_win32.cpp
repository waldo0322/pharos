// SPDX-License-Identifier: MIT
// src/app/platform/platform_win32.cpp (sim_platform, Win32 implementation; CH02 2.1.3, 2.4.6, 2.6.6, 2.10.6).
// One of the two translation-unit sets in which Windows SDK headers are allowed (REQ-ARC-003).
#if !defined(_WIN32) || !defined(_M_X64)
#error "platform_win32.cpp is the Windows x64 implementation (CH02 2.10.3: x64 only)"
#endif

#include "app/platform/platform.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>

#include <fcntl.h>
#include <io.h>
#include <math.h>  // _set_FMA3_enable (x64 UCRT)
#include <xmmintrin.h>

#include <charconv>
#include <climits>
#include <cstdio>
#include <cstdlib>

#include "app/platform/utc_text.hpp"

namespace sim::platform {
namespace {

IoResult io_failure(DWORD error) noexcept {
  const bool busy =
      error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED;
  return IoResult{busy ? IoStatus::busy : IoStatus::failed, static_cast<std::uint32_t>(error)};
}

// Exception (2) of CH02 2.4.6: a console control handler receives no user argument, so the address of the
// sim_app-owned interrupt counter is kept here.
std::atomic<std::atomic<int>*> g_interrupt_counter{nullptr};

// Runs on a thread the system creates for the signal (SetConsoleCtrlHandler).
BOOL WINAPI on_console_signal(DWORD type) noexcept {
  if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT) return FALSE;  // close, logoff, shutdown: default
  std::atomic<int>* const counter = g_interrupt_counter.load();
  if (counter == nullptr) return FALSE;
  if (counter->fetch_add(1) >= 1) std::_Exit(kInterruptExitCode);  // second signal (2.6.6)
  return TRUE;
}

void append_uint(std::string& out, unsigned long value) {
  char buf[24];
  const auto r = std::to_chars(buf, buf + sizeof(buf), value);
  out.append(buf, r.ptr);
}

}  // namespace

std::optional<std::string> utf16_to_utf8(std::wstring_view s) {
  if (s.empty()) return std::string();
  if (s.size() > static_cast<std::size_t>(INT_MAX)) return std::nullopt;
  const int n = static_cast<int>(s.size());
  const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), n, nullptr, 0, nullptr, nullptr);
  if (bytes <= 0) return std::nullopt;  // ERROR_NO_UNICODE_TRANSLATION: unpaired surrogate
  std::string out(static_cast<std::size_t>(bytes), '\0');
  if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), n, out.data(), bytes, nullptr, nullptr) !=
      bytes) {
    return std::nullopt;
  }
  return out;
}

std::optional<std::vector<std::string>> utf16_to_utf8(int argc, const wchar_t* const* argv) {
  std::vector<std::string> out;
  out.reserve(argc > 0 ? static_cast<std::size_t>(argc) : 0u);
  for (int i = 0; i < argc; ++i) {
    std::optional<std::string> a = utf16_to_utf8(std::wstring_view(argv[i]));
    if (!a) return std::nullopt;
    out.push_back(std::move(*a));
  }
  return out;
}

IoResult rename_write_through(const std::filesystem::path& from, const std::filesystem::path& to) noexcept {
  if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH) != 0) return IoResult{};
  return io_failure(GetLastError());
}

IoResult flush_file(const std::filesystem::path& file) noexcept {
  // FlushFileBuffers needs GENERIC_WRITE. The cache belongs to the file, not to the handle, so a new handle
  // flushes what the closed writer left in the cache.
  const HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return io_failure(GetLastError());
  const BOOL flushed = FlushFileBuffers(h);
  const DWORD error = flushed ? ERROR_SUCCESS : GetLastError();
  CloseHandle(h);
  return flushed ? IoResult{} : io_failure(error);
}

std::filesystem::path executable_path() {
  std::wstring buf(MAX_PATH, L'\0');
  for (;;) {
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (n == 0) return {};
    if (n < buf.size()) {
      buf.resize(n);
      return std::filesystem::path(std::move(buf));
    }
    if (buf.size() >= 32768) return {};  // longest Win32 path
    buf.resize(buf.size() * 2);          // truncated: ERROR_INSUFFICIENT_BUFFER
  }
}

void console_init() noexcept {
  SetConsoleOutputCP(CP_UTF8);
  // _fileno gives a negative value when the stream has no descriptor; _setmode must not see it.
  if (const int fd = _fileno(stdout); fd >= 0) _setmode(fd, _O_BINARY);
  if (const int fd = _fileno(stderr); fd >= 0) _setmode(fd, _O_BINARY);
}

bool detach_console_if_sole_user() noexcept {
  DWORD ids[2];
  // The count of attached processes; 0 without a console, larger than the buffer when more are attached.
  if (GetConsoleProcessList(ids, 2) != 1) return false;
  return FreeConsole() != 0;
}

bool install_interrupt_handler(std::atomic<int>* counter) noexcept {
  if (counter == nullptr) return false;
  if (g_interrupt_counter.exchange(counter) != nullptr) return true;  // handler already registered
  // SPEC-GAP: a process started with CREATE_NEW_PROCESS_GROUP inherits "ignore Ctrl+C"; it is left as the
  // parent chose (Ctrl+Break still arrives).
  if (SetConsoleCtrlHandler(&on_console_signal, TRUE) != 0) return true;
  g_interrupt_counter.store(nullptr);
  return false;
}

std::string cpu_model() {
  // CH02 2.4.6: the ProcessorNameString value of the hardware description, trimmed; no __cpuid (ban 17 of CH03 3.7.1).
  // Registry API calls are allowed in sim_platform only (CH14 14.2.4 rule S1, ban 11).
  wchar_t buf[256];
  DWORD size = sizeof(buf);
  const LSTATUS st = RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                                  L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, buf, &size);
  if (st != ERROR_SUCCESS) return "unknown";
  std::wstring_view v(buf, size / sizeof(wchar_t));
  while (!v.empty() && (v.back() == L'\0' || v.back() == L' ')) v.remove_suffix(1);
  while (!v.empty() && v.front() == L' ') v.remove_prefix(1);
  std::optional<std::string> text = utf16_to_utf8(v);
  if (!text || text->empty()) return "unknown";
  return std::move(*text);
}

std::string os_string() {
  // RtlGetVersion reports the real version; GetVersionExW reports 6.2 to an executable without a manifest.
  using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
  std::string s = "Windows";
  const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  if (ntdll == nullptr) return s;
  const auto get_version = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
  if (get_version == nullptr) return s;
  RTL_OSVERSIONINFOW vi{};
  vi.dwOSVersionInfoSize = sizeof(vi);
  if (get_version(&vi) != 0) return s;
  s.push_back(' ');
  append_uint(s, vi.dwMajorVersion);
  s.push_back('.');
  append_uint(s, vi.dwMinorVersion);
  s.push_back('.');
  append_uint(s, vi.dwBuildNumber);
  return s;
}

std::uint64_t peak_working_set_bytes() noexcept {
  PROCESS_MEMORY_COUNTERS c{};
  c.cb = sizeof(c);
  if (GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof(c)) == 0) return 0;
  return static_cast<std::uint64_t>(c.PeakWorkingSetSize);
}

std::string utc_now_text() {
  SYSTEMTIME st;
  GetSystemTime(&st);
  return detail::utc_text(st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

int disable_fma3() noexcept { return _set_FMA3_enable(0); }

std::uint32_t read_mxcsr() noexcept { return _mm_getcsr(); }

void restore_mxcsr(std::uint32_t value) noexcept { _mm_setcsr(value); }

}  // namespace sim::platform
