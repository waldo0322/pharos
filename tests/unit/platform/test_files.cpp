// SPDX-License-Identifier: MIT
// sim_platform file functions: rename_write_through and flush_file as CH12 Algorithm 12.1 uses them
// (DONE.part -> DONE, <name>.tmp -> <name>, <name> -> <name>.trash, retry on a sharing or access failure),
// and executable_path as Algorithm 2.4 uses it (SHA-256 of the executable bytes, build.exe_sha256).
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "app/platform/platform.hpp"
#include "core/hash/sha256.hpp"
#include "unit/platform/child_process.hpp"
#include "unit/platform/platform_test_util.hpp"

namespace fs = std::filesystem;
using platform_test::rename_retry;
using sim::platform::FileLock;
using sim::platform::IoStatus;
using sim::platform::flush_file;
using sim::platform::rename_write_through;

namespace {

// Win32 error codes the tests expect (winerror.h), written out so that this file needs no Windows header.
constexpr std::uint32_t kErrorFileNotFound = 2;
constexpr std::uint32_t kErrorAlreadyExists = 183;

}  // namespace

TEST_CASE("FileLock excludes another writer until the last owner closes it", "[platform][files][lock]") {
  const auto file = platform_test::scratch_dir("lock") / L"\uc2e4\ud589.lock";
  SECTION("a new file") { REQUIRE_FALSE(fs::exists(file)); }
  SECTION("an empty file left after a power failure") {
    platform_test::write_file(file, "");
    REQUIRE(fs::file_size(file) == 0);
  }
  {
    FileLock first(file);
    REQUIRE(first.status() == FileLock::Status::held);
    CHECK(FileLock(file).status() == FileLock::Status::busy);
    FileLock owner(std::move(first));
    CHECK(first.status() != FileLock::Status::held);
    CHECK(owner.status() == FileLock::Status::held);
    CHECK(FileLock(file).status() == FileLock::Status::busy);
  }
  CHECK_FALSE(fs::exists(file));
  CHECK(FileLock(file).status() == FileLock::Status::held);
  CHECK_FALSE(fs::exists(file));
}

TEST_CASE("FileLock leaves a nonempty file and a directory intact", "[platform][files][lock]") {
  const auto dir = platform_test::scratch_dir("lock_foreign");
  const auto file = dir / "run.lock";
  platform_test::write_file(file, "user data");
  CHECK(FileLock(file).status() == FileLock::Status::failed);
  CHECK(platform_test::read_file(file) == "user data");
  CHECK(FileLock(dir).status() == FileLock::Status::failed);
  CHECK(fs::is_directory(dir));
}

TEST_CASE("Windows removes the lock even when the process skips destructors", "[platform][files][lock]") {
  const auto dir = platform_test::scratch_dir("lock_exit");
  const auto file = dir / "run.lock";
  SECTION("a new file") { REQUIRE_FALSE(fs::exists(file)); }
  SECTION("an empty file taken over by the child") {
    platform_test::write_file(file, "");
    REQUIRE(fs::file_size(file) == 0);
  }
  const auto child = platform_test::run_child("lock_exit", platform_test::ChildConsole::own, dir);
  REQUIRE(child.started);
  REQUIRE(child.exit_code == 0);
  CHECK_FALSE(fs::exists(file));
}

TEST_CASE("rename_write_through renames a file (DONE.part -> DONE)", "[platform][files]") {
  const fs::path d = platform_test::scratch_dir("rename_file");
  platform_test::write_file(d / "DONE.part", "status=OK\nresult_hash=\nmanifest_sha256=\n");
  const auto r = rename_retry(d / "DONE.part", d / "DONE");
  CHECK(r.ok());
  CHECK(r.os_error == 0);
  CHECK_FALSE(fs::exists(d / "DONE.part"));
  CHECK(platform_test::read_file(d / "DONE") == "status=OK\nresult_hash=\nmanifest_sha256=\n");
}

TEST_CASE("rename_write_through renames a folder with its files (<name>.tmp -> <name>)", "[platform][files]") {
  const fs::path d = platform_test::scratch_dir("rename_dir");
  // Non-ASCII folder and file names: run folders live under user paths of any script (CH02 2.10.4).
  const fs::path tmp = d / L"\uc2dc\ub098\ub9ac\uc624_r0.tmp";
  const fs::path done = d / L"\uc2dc\ub098\ub9ac\uc624_r0";
  fs::create_directories(tmp / "inputs");
  platform_test::write_file(tmp / "manifest.json", "{}");
  platform_test::write_file(tmp / "inputs" / L"\ub17c\ubb38.csv", "a,b\n");
  REQUIRE(rename_retry(tmp, done).ok());
  CHECK_FALSE(fs::exists(tmp));
  CHECK(platform_test::read_file(done / "manifest.json") == "{}");
  CHECK(platform_test::read_file(done / "inputs" / L"\ub17c\ubb38.csv") == "a,b\n");

  // <name> -> <name>.trash and back, as the --overwrite branch of Algorithm 12.1 does.
  REQUIRE(rename_retry(done, d / L"\uc2dc\ub098\ub9ac\uc624_r0.trash").ok());
  REQUIRE(rename_retry(d / L"\uc2dc\ub098\ub9ac\uc624_r0.trash", done).ok());
  CHECK(fs::is_directory(done));
}

TEST_CASE("rename_write_through never replaces an existing target", "[platform][files]") {
  const fs::path d = platform_test::scratch_dir("rename_exists");
  platform_test::write_file(d / "a", "new");
  platform_test::write_file(d / "b", "old");
  const auto r = rename_retry(d / "a", d / "b");
  CHECK(r.status == IoStatus::failed);
  CHECK(r.os_error == kErrorAlreadyExists);
  CHECK(platform_test::read_file(d / "a") == "new");
  CHECK(platform_test::read_file(d / "b") == "old");

  fs::create_directories(d / "x.tmp");
  fs::create_directories(d / "x");
  CHECK(rename_retry(d / "x.tmp", d / "x").status == IoStatus::failed);
  CHECK(fs::is_directory(d / "x.tmp"));
}

TEST_CASE("Temporary writes skip a name already held by another file", "[platform][files]") {
  const auto dir = platform_test::scratch_dir("temp_collision");
  const auto target = dir / "s.toml";
  fs::path first, second;
  REQUIRE(sim::platform::write_temporary_file(target, "first", first).ok());
  REQUIRE(first.parent_path() == dir);
  const auto stem = first.stem().string();
  const auto start = stem.rfind('.') + 1;
  const auto next = std::stoull(stem.substr(start)) + 1;
  const auto occupied = dir / (stem.substr(0, start) + std::to_string(next) + ".tmp");
  platform_test::write_file(occupied, "user data");
  std::ifstream hold(occupied);
  REQUIRE(hold.is_open());
  REQUIRE(sim::platform::write_temporary_file(target, "second", second).ok());
  CHECK(second.parent_path() == dir);
  CHECK(second != occupied);
  CHECK(platform_test::read_file(occupied) == "user data");
  CHECK(platform_test::read_file(first) == "first");
  CHECK(platform_test::read_file(second) == "second");
  CHECK_FALSE(fs::exists(target));
}

TEST_CASE("A temporary file fits beside a target at the path limit", "[platform][files]") {
  const auto dir = fs::absolute(platform_test::scratch_dir("long_path"));
  const auto used = dir.native().size() + 1;
  REQUIRE(used < 240);
  const auto target = dir / fs::path(std::wstring(255 - used, L'n'));
  REQUIRE(target.native().size() == 255);
  fs::path temporary;
  REQUIRE(sim::platform::write_temporary_file(target, "text", temporary).ok());
  const auto r = platform_test::retry_while_busy([&] { return sim::platform::replace_write_through(temporary, target); });
  REQUIRE(r.ok());
  CHECK(platform_test::read_file(target) == "text");
}

TEST_CASE("replace_write_through moves the new file over the old one", "[platform][files]") {
  const fs::path d = platform_test::scratch_dir("replace");
  platform_test::write_file(d / "a", "new");
  platform_test::write_file(d / "b", "old");
  const auto r = platform_test::retry_while_busy([&] { return sim::platform::replace_write_through(d / "a", d / "b"); });
  REQUIRE(r.ok());
  CHECK_FALSE(fs::exists(d / "a"));
  CHECK(platform_test::read_file(d / "b") == "new");
}

TEST_CASE("rename_write_through of a missing source fails without retry", "[platform][files]") {
  const fs::path d = platform_test::scratch_dir("rename_missing");
  const auto r = rename_retry(d / "absent", d / "b");
  CHECK(r.status == IoStatus::failed);
  CHECK(r.os_error == kErrorFileNotFound);
}

TEST_CASE("rename_write_through reports busy while another handle holds the file (retry case)",
          "[platform][files]") {
  const fs::path d = platform_test::scratch_dir("rename_busy");
  platform_test::write_file(d / "DONE.part", "x");
  fs::create_directories(d / "run.tmp");
  platform_test::write_file(d / "run.tmp" / "looks.csv", "x");
  {
    // The MSVC streams open files without FILE_SHARE_DELETE, like a virus scanner or an indexer that has the
    // file open: a rename of the file, or of the folder that holds it, is refused for the time being.
    std::ifstream hold_file(d / "DONE.part", std::ios::binary);
    std::ifstream hold_in_dir(d / "run.tmp" / "looks.csv", std::ios::binary);
    REQUIRE(hold_file.is_open());
    REQUIRE(hold_in_dir.is_open());
    const auto f = rename_write_through(d / "DONE.part", d / "DONE");
    INFO("file os_error " << f.os_error);
    CHECK(f.status == IoStatus::busy);
    const auto g = rename_write_through(d / "run.tmp", d / "run");
    INFO("folder os_error " << g.os_error);
    CHECK(g.status == IoStatus::busy);
  }
  // The same calls succeed once the handles are closed.
  CHECK(rename_retry(d / "DONE.part", d / "DONE").ok());
  CHECK(rename_retry(d / "run.tmp", d / "run").ok());
}

TEST_CASE("flush_file flushes a closed file and fails on a missing one", "[platform][files]") {
  const fs::path d = platform_test::scratch_dir("flush");
  platform_test::write_file(d / "manifest.json", "{\"a\":1}");
  const auto r = platform_test::retry_while_busy([&] { return flush_file(d / "manifest.json"); });
  CHECK(r.ok());
  CHECK(platform_test::read_file(d / "manifest.json") == "{\"a\":1}");  // flushing changes no byte

  const auto m = flush_file(d / "absent.json");
  CHECK(m.status == IoStatus::failed);
  CHECK(m.os_error == kErrorFileNotFound);
}

TEST_CASE("executable_path names this executable; its bytes hash as Algorithm 2.4 does", "[platform][files]") {
  const fs::path exe = sim::platform::executable_path();
  INFO(exe.string());
  REQUIRE_FALSE(exe.empty());
  CHECK(exe.is_absolute());
  CHECK(fs::is_regular_file(exe));
  CHECK(exe.filename() == fs::path(L"pu_platform_tests.exe"));
  CHECK(fs::exists(exe.parent_path() / "pu_platform_child.exe"));

  const std::string bytes = platform_test::read_file(exe);
  CHECK(bytes.size() == fs::file_size(exe));
  CHECK(bytes.substr(0, 2) == "MZ");
  const std::string h1 = sim::hash::to_hex(sim::hash::sha256(bytes));
  sim::hash::Sha256 streaming;  // the same bytes in 64 KiB pieces give the same digest
  for (std::size_t i = 0; i < bytes.size(); i += 65536) streaming.update(std::string_view(bytes).substr(i, 65536));
  CHECK(sim::hash::to_hex(streaming.finish()) == h1);
  CHECK(h1.size() == 64);
}

TEST_CASE("deploy_root is the parent of the executable's bin/ folder (CH10 10.1.2, CH13 13.1.5)", "[platform][files]") {
  using sim::platform::deploy_root_of;
  CHECK(deploy_root_of(fs::path(L"C:\\pharos-1.0\\bin\\pharos.exe")) == fs::path(L"C:\\pharos-1.0"));
  CHECK(deploy_root_of(fs::path(L"D:/a/b c/\uD55C\uAE00/bin/pharos.exe")) == fs::path(L"D:/a/b c/\uD55C\uAE00"));
  CHECK(deploy_root_of(fs::path(L"\\\\server\\share\\bin\\pharos.exe")) == fs::path(L"\\\\server\\share"));
  CHECK(deploy_root_of(fs::path(L"C:\\pharos.exe")).empty());   // no folder above the executable's folder
  CHECK(deploy_root_of(fs::path(L"pharos.exe")).empty());
  CHECK(deploy_root_of(fs::path()).empty());
  // This test executable: out/build/_units/<tag>/<preset>/bin/pu_platform_tests.exe -> the build folder, whose
  // bin/ holds the executable (the build folder is the root of a source build, CH02 2.10.2).
  const fs::path root = sim::platform::deploy_root();
  INFO(root.string());
  REQUIRE_FALSE(root.empty());
  CHECK(root.is_absolute());
  CHECK(root == sim::platform::executable_path().parent_path().parent_path());
  CHECK(fs::equivalent(root / "bin" / "pu_platform_tests.exe", sim::platform::executable_path()));
}
