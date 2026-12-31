// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/app/platform/platform.hpp (sim_platform; CH02 2.1.1 platform layer row, 2.1.3, 2.4.6, 2.10.6).
// The only interface through which sim_log, sim_app and sim_gui reach the operating system and the C run-time
// environment. Implementation: platform_win32.cpp (Windows x64, the only build of v1). The declarations are those of
// CH02 2.4.6; this header names no operating-system type.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sim::platform {

// ---- text ---------------------------------------------------------------------------------------------------

// UTF-16 (wchar_t on Windows) to UTF-8. Returns nullopt when s is not well-formed UTF-16 (an unpaired
// surrogate), because such a string has no UTF-8 form. Embedded NUL characters are kept.
[[nodiscard]] std::optional<std::string> utf16_to_utf8(std::wstring_view s);

// The argument vector of wmain, element by element (argv[0] included). Returns nullopt when any element is
// ill-formed UTF-16.
[[nodiscard]] std::optional<std::vector<std::string>> utf16_to_utf8(int argc, const wchar_t* const* argv);

// ---- files --------------------------------------------------------------------------------------------------

enum class IoStatus : std::uint8_t {
  ok,
  busy,    // sharing, lock or access violation: another process holds the file; CH12 Algorithm 12.1 retries
  failed,  // any other failure (missing source, existing target, other volume, ...)
};

struct IoResult {
  IoStatus status = IoStatus::ok;
  std::uint32_t os_error = 0;  // operating-system error code (GetLastError, errno); 0 when status is ok
  [[nodiscard]] constexpr bool ok() const noexcept { return status == IoStatus::ok; }
};

// Exclusive ownership of an empty file until the handle closes. A nonempty file is left intact.
class FileLock {
 public:
  enum class Status { held, busy, failed };

  FileLock() = default;
  explicit FileLock(const std::filesystem::path& file) noexcept;
  [[nodiscard]] Status status() const noexcept { return handle_ ? Status::held : failure_; }

 private:
  struct Close {
    void operator()(void* handle) const noexcept;
  };
  std::unique_ptr<void, Close> handle_;
  Status failure_ = Status::failed;
};

// Renames the file or directory `from` to `to` on the same volume and returns after the change is on disk
// (Win32: MoveFileExW with MOVEFILE_WRITE_THROUGH, CH12 Algorithm 12.1). Never replaces an existing `to` and
// never copies across volumes; both give IoStatus::failed (CH02 2.4.6).
[[nodiscard]] IoResult rename_write_through(const std::filesystem::path& from,
                                            const std::filesystem::path& to) noexcept;

// Like rename_write_through, but replaces an existing destination file in the same move.
[[nodiscard]] IoResult replace_write_through(const std::filesystem::path& from,
                                             const std::filesystem::path& to) noexcept;

// Exclusively creates a sibling of target and writes bytes. On success the caller owns temporary.
[[nodiscard]] IoResult write_temporary_file(const std::filesystem::path& target, std::string_view bytes,
                                           std::filesystem::path& temporary);

// Writes the cached data and metadata of the closed file `file` to the device (Win32: FlushFileBuffers on a
// handle opened for this call). Call it after the writer has closed the file. Files only, not directories.
[[nodiscard]] IoResult flush_file(const std::filesystem::path& file) noexcept;

// Absolute path of the running executable file (Win32: GetModuleFileNameW); empty on failure.
[[nodiscard]] std::filesystem::path executable_path();

// The deployment root (CH10 10.1.2, CH13 13.1.5 <install_root>): the parent of the bin/ folder that holds the
// executable `exe`. Empty when `exe` has no such parent. A source build's root is its build folder, where the build
// copies the data folders (CH02 2.10.2 build-tree layout, target sim_stage); a deployed folder has the layout of
// CH02 2.10.9. Every product executable (pharos.exe and the development programs pharos_gui.exe,
// pharos_gui_engine.exe) finds its root here and nowhere else: no executable holds a path of the build machine.
// The command line and GUI share the parent of bin/ as the deployment root (CH10 10.1.2).
[[nodiscard]] inline std::filesystem::path deploy_root_of(const std::filesystem::path& exe) {
  const std::filesystem::path bin = exe.parent_path();
  if (bin.empty() || !bin.has_relative_path()) return {};
  return bin.parent_path();
}

// deploy_root_of(executable_path()); empty on failure.
[[nodiscard]] inline std::filesystem::path deploy_root() { return deploy_root_of(executable_path()); }

// ---- console and interrupt signal ---------------------------------------------------------------------------

// UTF-8 console output (Algorithm 2.4): sets the console output code page to UTF-8 and puts the standard output
// and standard error streams of the C run-time into binary mode, so that "\n" is written as LF alone (2.5.6). The
// previous code page is not restored at exit.
void console_init() noexcept;

// GUI start (Algorithm 2.4, 2.5.7): detaches this process from its console when no other process is attached
// to that console (started from Explorer). Returns true when it detached.
bool detach_console_if_sole_user() noexcept;

// Exit code of the second interrupt signal (CH02 2.6.6, EQ-02-003).
inline constexpr int kInterruptExitCode = 5;

// Installs the console interrupt handler (Ctrl+C, Ctrl+Break; CH02 2.6.6). Each signal adds 1 to *counter,
// which sim_app owns and keeps valid until the process ends. When the value before the signal is 1 or more,
// the handler ends the process at once with std::_Exit(kInterruptExitCode). A command that must treat the
// first signal like the second (every command except --run and --campaign) stores 1 in *counter first.
// Returns false for a null counter or when the operating system refuses the handler. A second call only
// replaces the counter address.
bool install_interrupt_handler(std::atomic<int>* counter) noexcept;

// ---- environment strings for the manifest (CH12 12.7.1 env.*) -----------------------------------------------

// Processor model string, trimmed; "unknown" when the system does not report one. Never holds a machine or
// user name (CH12 12.7.1).
[[nodiscard]] std::string cpu_model();

// Operating-system name and build number, for example "Windows 10.0.26100" (CH12 12.7.1 example).
[[nodiscard]] std::string os_string();

// Peak working set of this process in bytes as the operating system reports it (CH02 2.11.6); 0 on failure.
[[nodiscard]] std::uint64_t peak_working_set_bytes() noexcept;

// UTC wall clock now as YYYY-MM-DDThh:mm:ssZ (CH02 2.4.6, CH12 12.7.1 env.wall_start_utc, env.wall_end_utc).
[[nodiscard]] std::string utc_now_text();

// ---- C run-time floating-point environment (CH02 2.10.6, CH03 3.7.2) ----------------------------------------

// MXCSR control bits of EQ-03-022: DAZ = 0, six exception masks = 1, round to nearest even, FTZ = 0.
inline constexpr std::uint32_t kMxcsrStandard = 0x1F80;
// The control-bit part of MXCSR (status flags MXCSR[0:5] excluded, EQ-03-022).
inline constexpr std::uint32_t kMxcsrControlMask = 0xFFC0;

// _set_FMA3_enable(0) of the x64 C run-time: the CRT math functions stop using their FMA3 code path. Returns the
// CRT's return value, which must be 0 (CH03 REQ-EXE-021; manifest env.fma3_enable_ret). Call it as the first
// statement of wmain (REQ-ARC-019).
[[nodiscard]] int disable_fma3() noexcept;

// MXCSR of the calling thread (_mm_getcsr), status flags included.
[[nodiscard]] std::uint32_t read_mxcsr() noexcept;

// Writes MXCSR of the calling thread (_mm_setcsr). Only for the three restore points: the end of a run (value
// kMxcsrStandard, Algorithm 2.3), SELF_CHECK after each plug-in (value read before it, Algorithm 2.4) and the reading
// of a policy's name (value read before it, plugin_naming.cpp).
void restore_mxcsr(std::uint32_t value) noexcept;

}  // namespace sim::platform
