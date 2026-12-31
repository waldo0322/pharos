// SPDX-License-Identifier: MIT
// tests/unit/cli/cli_test_util.cpp: see cli_test_util.hpp.
#include "unit/cli/cli_test_util.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "core/hash/sha256.hpp"
#include "support/temporary_directory.hpp"
#include "core/registry/embedded.hpp"
#include "core/serial/jcs.hpp"
#include "core/utf8_path.hpp"
#include "generated/build_info.hpp"

namespace clitest {

namespace {

void retitle(sim::serial::Value& root, std::string_view id, std::string title) {
  bool found = false;
  for (sim::serial::Member& file : root.as_object()) {
    sim::serial::Value* entries = file.value.find("entry");
    if (entries == nullptr || !entries->is_array()) continue;
    for (sim::serial::Value& e : entries->as_array()) {
      const sim::serial::Value* eid = e.find("id");
      if (eid == nullptr || !eid->is_string() || eid->as_string() != id) continue;
      e.set("title", sim::serial::Value::string(title));
      found = true;
    }
  }
  INFO(id);
  REQUIRE(found);
}

// Windows command-line quoting of one argument (the rules the C run-time uses to split it again).
std::wstring quote_arg(const std::wstring& a) {
  if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
  std::wstring out = L"\"";
  for (auto it = a.begin();; ++it) {
    std::size_t backslashes = 0;
    while (it != a.end() && *it == L'\\') {
      ++it;
      ++backslashes;
    }
    if (it == a.end()) {
      out.append(backslashes * 2, L'\\');
      break;
    }
    if (*it == L'"') {
      out.append(backslashes * 2 + 1, L'\\');
    } else {
      out.append(backslashes, L'\\');
    }
    out.push_back(*it);
  }
  out.push_back(L'"');
  return out;
}

HANDLE inheritable_file(const fs::path& p, bool write) {
  SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  return CreateFileW(p.c_str(), write ? GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                     write ? CREATE_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

const std::string& test_exe_sha256() {
  static const std::string kHash = sim::hash::to_hex(sim::hash::sha256(read_text(sim::platform::executable_path())));
  return kHash;
}

}  // namespace

fs::path repo_root() { return fs::path(PILOT_REPO_ROOT_U8); }
fs::path deploy_root() { return fs::path(PILOT_DEPLOY_ROOT_U8); }
fs::path out_root() {
  static const test_support::TemporaryDirectory output{fs::path(PILOT_CLI_OUT_DIR_U8)};
  return output.path();
}
fs::path pharos_exe() { return fs::path(PILOT_PHAROS_EXE_U8); }

const sim::core::config::Schema& schema() {
  static const sim::core::config::Schema s = [] {
    std::string err;
    auto x = sim::core::config::Schema::load_embedded(&err);
    INFO(err);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return s;
}

const sim::core::registry::Registry& embedded_registry() {
  static const sim::core::registry::Registry r = [] {
    sim::core::registry::LoadError err;
    auto x = sim::core::registry::load_embedded_registry(&err);
    INFO(err.path << ": " << err.message);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return r;
}

const sim::core::registry::Registry& other_registry() {
  static const sim::core::registry::Registry r = [] {
    const auto bytes = sim::core::registry::embedded::registry_jcs();
    auto parsed = sim::serial::parse_json(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    REQUIRE(parsed.ok);
    retitle(parsed.value, "MDL-RAD-LOOKCOMB-v1", "Look combination (test copy)");
    std::string out;
    REQUIRE(sim::serial::write_jcs(parsed.value, out).ok());
    sim::core::registry::LoadError err;
    auto x = sim::core::registry::Registry::from_jcs(out, sim::hash::to_hex(sim::hash::sha256(out)), &err);
    INFO(err.path << ": " << err.message);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return r;
}

bool make_junction(const fs::path& link, const fs::path& target) {
  if (!CreateDirectoryW(link.wstring().c_str(), nullptr)) return false;
  const HANDLE h = CreateFileW(link.wstring().c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  const std::wstring print = fs::absolute(target).make_preferred().wstring();
  const std::wstring sub = L"\\??\\" + print;
  const auto sub_bytes = static_cast<WORD>(sub.size() * sizeof(wchar_t));
  const auto print_bytes = static_cast<WORD>(print.size() * sizeof(wchar_t));
  // The mount-point REPARSE_DATA_BUFFER: tag (4 bytes), data length, reserved, then the substitute name's offset and
  // length and the print name's offset and length (2 bytes each), then both names, each followed by a NUL.
  const auto path_bytes = static_cast<WORD>(sub_bytes + sizeof(wchar_t) + print_bytes + sizeof(wchar_t));
  std::vector<std::byte> buf(16 + static_cast<std::size_t>(path_bytes));
  const DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
  const WORD fields[6] = {static_cast<WORD>(8 + path_bytes), 0, 0, sub_bytes,
                          static_cast<WORD>(sub_bytes + sizeof(wchar_t)), print_bytes};
  std::memcpy(buf.data(), &tag, sizeof(tag));
  std::memcpy(buf.data() + 4, fields, sizeof(fields));
  std::memcpy(buf.data() + 16, sub.data(), sub_bytes);
  std::memcpy(buf.data() + 16 + sub_bytes + sizeof(wchar_t), print.data(), print_bytes);
  DWORD returned = 0;
  const BOOL ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, buf.data(), static_cast<DWORD>(buf.size()), nullptr, 0,
                                  &returned, nullptr);
  CloseHandle(h);
  return ok != FALSE;
}

fs::path fresh_dir(std::string_view name) {
  const fs::path p = out_root() / sim::core::path_from_utf8(name);
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  REQUIRE(fs::is_directory(p));
  return p;
}

std::string read_text(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in.good()) return std::string();
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::vector<std::string> lines_of(std::string_view text) {
  std::vector<std::string> out;
  std::size_t from = 0;
  while (from < text.size()) {
    const std::size_t nl = text.find('\n', from);
    if (nl == std::string_view::npos) {
      out.emplace_back(text.substr(from));
      break;
    }
    out.emplace_back(text.substr(from, nl - from));
    from = nl + 1;
  }
  return out;
}

std::string u8string(const fs::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

sim::serial::Value read_json(const fs::path& p) {
  const std::string text = read_text(p);
  if (text.empty()) return sim::serial::Value();
  sim::serial::JsonParseResult parsed = sim::serial::parse_json(text);
  return parsed.ok ? std::move(parsed.value) : sim::serial::Value();
}

namespace {

Result run_with(const std::vector<std::string>& args, const sim::core::registry::Registry& reg,
                sim::core::config::RegistrationTable table, const fs::path& deploy) {
  StringOutput io;
  const sim::app::cli::Process p{reg,
                                 schema(),
                                 table,
                                 deploy,
                                 std::string(sim::build_info::kSpecVersion),
                                 test_exe_sha256(),
                                 0,
                                 nullptr,
                                 nullptr,
                                 io};
  Result r;
  r.code = sim::app::cli::run_arguments(args, p);
  r.out = io.out_text();
  r.err = io.err_text();
  return r;
}

}  // namespace

Result run_in_process(const std::vector<std::string>& args, const sim::core::registry::Registry& reg,
                      const fs::path& deploy) {
  return run_with(args, reg, sim::app::registration_table(), deploy);
}

Result run_in_process(const std::vector<std::string>& args) { return run_in_process(args, embedded_registry()); }

Result run_in_process(const std::vector<std::string>& args, const sim::core::registry::Registry& reg,
                      sim::core::config::RegistrationTable table) {
  return run_with(args, reg, table, repo_root());
}

std::wstring wide(std::string_view utf8) {
  if (utf8.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring w(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), w.data(), n);
  return w;
}

Result run_exe(const std::vector<std::wstring>& args, const fs::path& cwd) {
  static std::atomic<int> counter{0};
  const fs::path io_dir = out_root() / "exe_io";
  std::error_code ec;
  fs::create_directories(io_dir, ec);
  const std::string stem = std::to_string(GetCurrentProcessId()) + "_" + std::to_string(counter++);
  const fs::path out_file = io_dir / (stem + ".out");
  const fs::path err_file = io_dir / (stem + ".err");
  HANDLE h_out = inheritable_file(out_file, true);
  HANDLE h_err = inheritable_file(err_file, true);
  HANDLE h_in = inheritable_file(L"NUL", false);
  REQUIRE(h_out != INVALID_HANDLE_VALUE);
  REQUIRE(h_err != INVALID_HANDLE_VALUE);
  REQUIRE(h_in != INVALID_HANDLE_VALUE);

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = h_in;
  si.hStdOutput = h_out;
  si.hStdError = h_err;
  const std::wstring exe = pharos_exe().wstring();
  std::wstring cmd = quote_arg(exe);
  for (const std::wstring& a : args) cmd += L" " + quote_arg(a);
  PROCESS_INFORMATION pi{};
  const BOOL started = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                      cwd.c_str(), &si, &pi);
  CloseHandle(h_out);
  CloseHandle(h_err);
  CloseHandle(h_in);
  REQUIRE(started);
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  Result r;
  r.code = static_cast<int>(code);
  r.out = read_text(out_file);
  r.err = read_text(err_file);
  fs::remove(out_file, ec);
  fs::remove(err_file, ec);
  return r;
}

const std::vector<std::string>& exe_self_check() {
  static const std::vector<std::string> lines =
      sim::app::cli::self_check(embedded_registry(), sim::app::registration_table());
  return lines;
}

std::string self_check_text() {
  std::string text = "pharos.exe stops at SELF_CHECK (CH02 Algorithm 2.4) with the registry of this build:";
  for (const std::string& l : exe_self_check()) text += "\n  " + l;
  return text;
}

std::string write_two_arm_campaign(const fs::path& dir) {
  const std::u8string base = fs::relative(repo_root() / "scenarios" / "scn_blair_t1.toml", dir).generic_u8string();
  const std::string text = std::string(R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"
title = "two policies on SCN-BLAIR-T1"

[campaign]
id = "CLI-TWO-ARMS"
base = ")") + std::string(base.begin(), base.end()) + R"("
arm_role = "POLICY"
master_seed = 4242
cell_kind = "LOOK"
set = [ { key = "evaluation.stat.runs_look_metric", value = 10 },
        { key = "run.end_us", value = 20_000_000 } ]

[[arm]]
name = "EDF"
set = [ { key = "policy.plugins", value = ["ALG-EDF-v1"] } ]
[[arm]]
name = "EDF-WMDD"
set = [ { key = "policy.plugins", value = ["ALG-EDF-v1", "ALG-WMDD-v1"] } ]

[[pair]]
hypothesis = "H-CLI-1"
base = "EDF"
metrics = [1, 27, 32, 89]
)";
  const fs::path file = dir / "two_arms.toml";
  std::ofstream(file, std::ios::binary) << text;
  return u8string(file);
}

}  // namespace clitest
