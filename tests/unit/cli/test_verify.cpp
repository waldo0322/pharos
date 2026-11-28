// SPDX-License-Identifier: MIT
// --verify (CH02 2.5.5): TV-ARC-008 on the EQ-02-010 check of the smoke bundle, the deployed
// registry hash (EQ-02-001), the smoke and vectors bundles on the tree, the verdict table, exit code 4 for a
// failing vector, and the golden runner of the golden and all bundles (CH14 14.7.1) on a golden folder written from a
// run of SCN-BLAIR-T1, with a matching and a wrong hash, verify_tmp/ and an existing verify_tmp/ (a folder, a link
// whose target is gone, a deployment root where it cannot be made), the reservation of verify_tmp, a golden of the
// golden set whose golden.toml names another run than 0, and golden paths the file system does not let the runner
// inspect or list.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <aclapi.h>
#include <winioctl.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/plugin_table.hpp"
#include "app/shared_data.hpp"
#include "app/verify.hpp"
#include "core/serial/json.hpp"
#include "generated/build_info.hpp"
#include "unit/cli/cli_test_util.hpp"

namespace {

namespace vf = sim::app::verify;
namespace fs = std::filesystem;

std::string joined(const std::vector<std::string>& v) {
  std::string s;
  for (const std::string& t : v) s += (s.empty() ? "" : " ") + t;
  return s;
}

const vf::Row* find_row(const vf::Report& r, std::string_view id) {
  for (const vf::Row& row : r.rows)
    if (row.id == id) return &row;
  return nullptr;
}

vf::Context context(const fs::path& deploy) {
  return vf::Context{clitest::embedded_registry(), deploy, sim::build_info::kBuildConfig,
                     sim::build_info::kCompileOptions};
}

// The golden runner of a --verify on the deployment root `deploy`: the build's schema, registry and plug-in table, run
// folders below `runs`.
struct Goldens {
  sim::app::SharedData shared;
  vf::GoldenRunner runner;
  Goldens(const fs::path& deploy, const fs::path& runs)
      : shared(clitest::schema(), clitest::embedded_registry(), sim::app::registration_table(), deploy,
               std::string(sim::build_info::kSpecVersion)),
        runner(shared, runs) {}
};

const sim::serial::Value* path_in(const sim::serial::Value& v, std::initializer_list<std::string_view> names) {
  const sim::serial::Value* x = &v;
  for (const std::string_view n : names) x = x != nullptr ? x->find(n) : nullptr;
  return x;
}

// The hashes.csv text of CH14 14.7.1 from a run's manifest: the five streams with their MAJOR and digest, then the
// result hash with an empty major.
std::string hashes_csv(const sim::serial::Value& manifest) {
  std::string s = "stream,major,sha256\n";
  for (const char* stream : {"truth", "timeline", "meas", "track", "eval"}) {
    const sim::serial::Value* major = path_in(manifest, {"results", "streams", stream, "major"});
    const sim::serial::Value* digest = path_in(manifest, {"results", "streams", stream, "digest"});
    REQUIRE(major != nullptr);
    REQUIRE(major->is_int());
    REQUIRE(digest != nullptr);
    REQUIRE(digest->is_string());
    s += std::string(stream) + "," + std::to_string(major->as_int()) + "," + digest->as_string() + "\n";
  }
  const sim::serial::Value* result = path_in(manifest, {"results", "result_hash"});
  REQUIRE(result != nullptr);
  REQUIRE(result->is_string());
  return s + "result,," + result->as_string() + "\n";
}

void write_text(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream os(p, std::ios::binary | std::ios::trunc);
  os << text;
}

// golden.toml of CH14 14.7.1 for run r of scenario id with master seed m (development golden: code_tag and adr empty).
std::string golden_toml(std::string_view id, const std::string& m, int r) {
  return "scn_id = \"" + std::string(id) + "\"\nrun_index = " + std::to_string(r) + "\nmaster_seed = " + m +
         "\ncode_tag = \"\"\nspec_version = \"" + std::string(sim::build_info::kSpecVersion) +
         "\"\nregistry_hash = \"" + std::string(clitest::embedded_registry().hash_hex()) +
         "\"\nadr = \"\"\ncreated = \"2026-11-19\"\n";
}

// Replaces the sha256 cell of one hashes.csv row by a value that differs in its first hex digit.
std::string wrong_hash(std::string csv, std::string_view stream) {
  const std::size_t row = csv.find("\n" + std::string(stream) + ",");
  REQUIRE(row != std::string::npos);
  const std::size_t cell = csv.find(',', csv.find(',', row + 1) + 1) + 1;
  csv[cell] = csv[cell] == '0' ? '1' : '0';
  return csv;
}

// A deployment root with the scenarios, presets, registry copy, schemas and test vectors of the tree.
fs::path copy_deployment(std::string_view name) {
  const fs::path deploy = clitest::fresh_dir(name);
  fs::create_directories(deploy / "tests");
  for (const char* d : {"scenarios", "presets", "registry", "schemas", "tests/vectors"})
    fs::copy(clitest::repo_root() / d, deploy / d, fs::copy_options::recursive);
  return deploy;
}

// The manifest of the run folder that a --run of the deployed SCN-BLAIR-T1 file, with the scenario's own seed and run
// index r, writes below out.
sim::serial::Value blair_run(const fs::path& deploy, const fs::path& out, int r) {
  const std::string scenario = clitest::u8string(deploy / "scenarios" / "scn_blair_t1.toml");
  const clitest::Result run = clitest::run_in_process(
      {"--run", scenario, "--out", clitest::u8string(out), "--run-index", std::to_string(r)},
      clitest::embedded_registry(), deploy);
  INFO(run.err);
  REQUIRE(run.code == 0);
  fs::path run_dir;
  for (const auto& e : fs::directory_iterator(out / "SCN-BLAIR-T1"))
    if (e.is_directory()) run_dir = e.path();
  REQUIRE_FALSE(run_dir.empty());
  return clitest::read_json(run_dir / "manifest.json");
}

// Denies the current user `rights` on the file system object p through an explicit, not inherited, entry in front of
// its DACL, until destruction, which writes the DACL back as it was. The owner keeps the right to do that.
class DenyAccess {
 public:
  DenyAccess(const fs::path& p, DWORD rights) : path_(p.wstring()) {
    DWORD need = 0;
    GetFileSecurityW(path_.c_str(), DACL_SECURITY_INFORMATION, nullptr, 0, &need);
    if (need == 0) return;
    original_.resize(need);
    if (!GetFileSecurityW(path_.c_str(), DACL_SECURITY_INFORMATION, original_.data(), need, &need)) return;
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    PACL dacl = nullptr;
    if (!GetSecurityDescriptorDacl(original_.data(), &present, &dacl, &defaulted)) return;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return;
    DWORD n = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &n);
    std::vector<std::byte> user(n);
    const BOOL got = GetTokenInformation(token, TokenUser, user.data(), n, &n);
    CloseHandle(token);
    if (!got) return;
    EXPLICIT_ACCESSW ea{};
    ea.grfAccessPermissions = rights;
    ea.grfAccessMode = DENY_ACCESS;
    ea.grfInheritance = NO_INHERITANCE;
    ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    ea.Trustee.TrusteeType = TRUSTEE_IS_USER;
    ea.Trustee.ptstrName = static_cast<LPWSTR>(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid);
    PACL acl = nullptr;
    if (SetEntriesInAclW(1, &ea, present ? dacl : nullptr, &acl) != ERROR_SUCCESS) return;
    SECURITY_DESCRIPTOR sd{};
    applied_ = InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) &&
               SetSecurityDescriptorDacl(&sd, TRUE, acl, FALSE) &&
               SetFileSecurityW(path_.c_str(), DACL_SECURITY_INFORMATION, &sd);
    LocalFree(acl);
  }
  DenyAccess(const DenyAccess&) = delete;
  DenyAccess& operator=(const DenyAccess&) = delete;
  ~DenyAccess() {
    if (applied_) SetFileSecurityW(path_.c_str(), DACL_SECURITY_INFORMATION, original_.data());
  }
  [[nodiscard]] bool applied() const noexcept { return applied_; }

 private:
  std::wstring path_;
  std::vector<std::byte> original_;   // the self-relative security descriptor read at construction
  bool applied_ = false;
};

// A junction (an NTFS mount point) at link that points to target, which need not exist: a name that exists while
// std::filesystem::exists, which follows it, reports nothing. FSCTL_SET_REPARSE_POINT makes it without privileges.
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

}  // namespace

TEST_CASE("TV-ARC-008: canonical option string O and valid(O, kappa) of EQ-02-010", "[cli][tv][TV-ARC-008]") {
  const std::string base = "/DWIN32 /D_WINDOWS /std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus "
                           "/O2 /Ob2 /DNDEBUG /MT";
  const std::string o1 = "/std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus /O2 /Ob2 /MT";
  // Row 1.
  vf::OptionCheck c = vf::check_compile_options(vf::split_options(base), "Release");
  CHECK(joined(c.o) == o1);
  CHECK(c.missing.empty());
  CHECK(c.forbidden.empty());
  CHECK(c.valid());
  // Row 2: every token with '-' for its first '/'.
  std::string dashed = base;
  std::replace(dashed.begin(), dashed.end(), '/', '-');
  c = vf::check_compile_options(vf::split_options(dashed), "Release");
  CHECK(joined(c.o) == o1);
  CHECK(c.valid());
  // Row 3: + /fp:fast. O keeps the token (the "-" cell of the table is a failed check, 2.10.5).
  c = vf::check_compile_options(vf::split_options(base + " /fp:fast"), "Release");
  CHECK(joined(c.o) == o1 + " /fp:fast");
  CHECK(c.missing.empty());
  CHECK(c.forbidden == std::vector<std::string>{"/fp:fast"});
  CHECK_FALSE(c.valid());
  // Row 4: + /arch:AVX2 (prefix item).
  c = vf::check_compile_options(vf::split_options(base + " /arch:AVX2"), "Release");
  CHECK(c.missing.empty());
  CHECK(c.forbidden == std::vector<std::string>{"/arch:AVX2"});
  // Row 5: /MT replaced by /MD.
  std::string md = base;
  md.replace(md.rfind("/MT"), 3, "/MD");
  c = vf::check_compile_options(vf::split_options(md), "Release");
  CHECK(c.missing == std::vector<std::string>{"/MT"});
  CHECK(c.forbidden == std::vector<std::string>{"/MD"});
  // Row 6: Debug.
  c = vf::check_compile_options(
      vf::split_options("/std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus /Od /MTd /Zi /RTC1"),
      "Debug");
  CHECK(joined(c.o) == "/std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus /Od /MTd /Zi /RTC1");
  CHECK(c.valid());
  // The executable's own option string (build.compile_options) passes.
  CHECK(vf::check_compile_options(vf::split_options(sim::build_info::kCompileOptions), sim::build_info::kBuildConfig)
            .valid());
}

TEST_CASE("EQ-02-001 of the deployed copy: the tree and the staged build folder hold the embedded registry",
          "[cli][verify]") {
  std::string error;
  const auto tree = vf::deployed_registry_hash(clitest::repo_root(), &error);
  INFO(error);
  REQUIRE(tree.has_value());
  CHECK(*tree == clitest::embedded_registry().hash_hex());
  const auto staged = vf::deployed_registry_hash(clitest::deploy_root(), &error);
  INFO(error);
  REQUIRE(staged.has_value());
  CHECK(*staged == *tree);
  CHECK_FALSE(vf::deployed_registry_hash(clitest::fresh_dir("no_registry"), &error).has_value());
  CHECK(error == "the deployment has no folder registry");
}

TEST_CASE("--verify smoke on the tree: vectors, registry copy, options, goldens", "[cli][verify]") {
  const fs::path runs = clitest::fresh_dir("smoke_runs") / "runs";
  Goldens goldens(clitest::repo_root(), runs);
  const vf::Report r = vf::run_smoke(context(clitest::repo_root()), goldens.runner);
  for (const std::string& l : vf::verdict_lines(r)) UNSCOPED_INFO(l);
  CHECK_FALSE(r.failed());
  REQUIRE(std::is_sorted(r.rows.begin(), r.rows.end(), [](const vf::Row& a, const vf::Row& b) { return a.id < b.id; }));
  for (const char* id : {"TV-ARC-001", "TV-ARC-002", "TV-EXE-006", "EQ-02-001", "EQ-02-010"}) {
    INFO(id);
    const vf::Row* row = find_row(r, id);
    REQUIRE(row != nullptr);
    CHECK(row->status == vf::Status::kPass);
  }
  // TV-ARC-008 and TV-ARC-013 have no vector file (their tests are hand-written in this unit and in base): NOT-RUN.
  for (const char* id : {"TV-ARC-008", "TV-ARC-013"}) {
    const vf::Row* row = find_row(r, id);
    REQUIRE(row != nullptr);
    CHECK(row->status == vf::Status::kNotRun);
  }
  // No golden folder exists in this tree: SKIP (CH02 2.5.5 smoke row).
  for (const char* id : {"SCN-BLAIR-T1", "SCN-ARC-SINGLE"}) {
    const vf::Row* row = find_row(r, id);
    REQUIRE(row != nullptr);
    CHECK(row->kind == "golden");
    CHECK(row->status == vf::Status::kSkip);
  }
  CHECK(r.rows.size() == 9);
  CHECK_FALSE(fs::exists(runs));   // no golden run
}

TEST_CASE("--verify vectors on the tree: one row per TV file, engine runners pass", "[cli][verify]") {
  const vf::Report r = vf::run_vectors(context(clitest::repo_root()));
  for (const std::string& l : vf::verdict_lines(r)) UNSCOPED_INFO(l);
  CHECK_FALSE(r.failed());
  std::size_t files = 0;
  for (const auto& e : fs::directory_iterator(clitest::repo_root() / "tests" / "vectors")) {
    const std::string name = clitest::u8string(e.path().filename());
    if (e.is_regular_file() && name.rfind("TV-", 0) == 0 && e.path().extension() == ".toml") ++files;
  }
  CHECK(r.rows.size() == files);
  // Every vector has a runner: it passes, or its runner is the test executable (NOT-RUN in pharos.exe).
  for (const vf::Row& row : r.rows) {
    INFO(row.id << ": " << row.detail);
    CHECK((row.status == vf::Status::kPass ||
           (row.status == vf::Status::kNotRun && row.detail == "runner is the test executable (pharos_tests)")));
  }
  const vf::Row* tests_runner = find_row(r, "TV-EXE-005");
  REQUIRE(tests_runner != nullptr);
  CHECK(tests_runner->status == vf::Status::kNotRun);
  const vf::Row* engine = find_row(r, "TV-GEO-001");
  REQUIRE(engine != nullptr);
  CHECK(engine->status == vf::Status::kPass);
}

TEST_CASE("--verify: verdict table, a failing vector gives FAIL and exit code 4", "[cli][verify]") {
  vf::Report r;
  r.rows.push_back(vf::Row{"A", "vector", vf::Status::kPass, "3 cases"});
  r.rows.push_back(vf::Row{"B", "golden", vf::Status::kSkip, "no folder, \"x\""});
  CHECK(vf::verdict_csv(r) == "id,kind,status,detail\nA,vector,PASS,3 cases\nB,golden,SKIP,\"no folder, \"\"x\"\"\"\n");
  CHECK(vf::verdict_lines(r).back() == "summary rows=2 pass=1 fail=0 not_run=0 skip=1");
  CHECK_FALSE(r.failed());

  // A deployment whose copy of TV-EXE-006 expects a wrong SHA-256 of the empty input.
  const fs::path deploy = clitest::fresh_dir("broken_deploy");
  fs::create_directories(deploy / "tests" / "vectors");
  std::string text = clitest::read_text(clitest::repo_root() / "tests" / "vectors" / "TV-EXE-006.toml");
  const std::size_t at = text.find("e3b0c442");
  REQUIRE(at != std::string::npos);
  text[at + 7] = '3';
  {
    std::ofstream os(deploy / "tests" / "vectors" / "TV-EXE-006.toml", std::ios::binary);
    os << text;
  }
  const vf::Report broken = vf::run_vectors(context(deploy));
  REQUIRE(broken.rows.size() == 1);
  CHECK(broken.rows[0].status == vf::Status::kFail);
  CHECK(broken.rows[0].detail.find("case empty") != std::string::npos);
  CHECK(broken.failed());
  // Through the command: exit code 4, verify.csv written under --out.
  const clitest::Result c = clitest::run_in_process(
      {"--verify", "vectors", "--out", clitest::u8string(deploy / "verdict")}, clitest::embedded_registry(), deploy);
  CHECK(c.code == 4);
  const std::vector<std::string> csv = clitest::lines_of(clitest::read_text(deploy / "verdict" / "verify.csv"));
  REQUIRE(csv.size() == 2);
  CHECK(csv[0] == "id,kind,status,detail");
  CHECK(csv[1].rfind("TV-EXE-006,vector,FAIL,", 0) == 0);
  CHECK(clitest::lines_of(c.out).back() == "summary rows=1 pass=0 fail=1 not_run=0 skip=0");
  // Smoke of the same deployment: the registry copy is missing (FAIL) as well.
  const clitest::Result s = clitest::run_in_process({"--verify"}, clitest::embedded_registry(), deploy);
  CHECK(s.code == 4);
  CHECK(s.out.find("FAIL EQ-02-001 registry: deployed registry copy: the deployment has no folder registry") !=
        std::string::npos);
}

TEST_CASE("--verify golden and all (CH02 2.5.5, CH14 14.7.1): a golden folder written from a run, a wrong hash, "
          "verify_tmp",
          "[cli][verify][golden]") {
  const fs::path deploy = copy_deployment("golden_deploy");
  const auto verify = [&](std::vector<std::string> args) {
    args.insert(args.begin(), "--verify");
    return clitest::run_in_process(args, clitest::embedded_registry(), deploy);
  };
  const auto has_line = [](const clitest::Result& r, const std::string& line) {
    const std::vector<std::string> lines = clitest::lines_of(r.out);
    return std::find(lines.begin(), lines.end(), line) != lines.end();
  };

  // No golden folder: every scenario of the golden set is SKIP, and no run and no verify_tmp/ are made.
  const clitest::Result none = verify({"golden"});
  INFO(none.out << none.err);
  CHECK(none.code == 0);
  for (const std::string_view id : vf::kGoldenSet)
    CHECK(has_line(none, "SKIP " + std::string(id) + " golden: no folder tests/golden/" + std::string(id)));
  CHECK(clitest::lines_of(none.out).back() == "summary rows=4 pass=0 fail=0 not_run=0 skip=4");
  CHECK_FALSE(fs::exists(deploy / "verify_tmp"));

  // The golden of SCN-BLAIR-T1 from a --run of the deployed scenario file with its own seed, run 0.
  const fs::path ref = deploy / "reference";
  const clitest::Result run = clitest::run_in_process(
      {"--run", clitest::u8string(deploy / "scenarios" / "scn_blair_t1.toml"), "--out", clitest::u8string(ref)},
      clitest::embedded_registry(), deploy);
  REQUIRE(run.code == 0);
  fs::path run_dir;
  for (const auto& e : fs::directory_iterator(ref / "SCN-BLAIR-T1"))
    if (e.is_directory()) run_dir = e.path();
  const sim::serial::Value manifest = clitest::read_json(run_dir / "manifest.json");
  const sim::serial::Value* seed = path_in(manifest, {"run", "master_seed"});
  REQUIRE(seed != nullptr);
  REQUIRE(seed->is_string());
  const std::string result_hash = path_in(manifest, {"results", "result_hash"})->as_string();
  const fs::path golden = deploy / "tests" / "golden" / "SCN-BLAIR-T1";
  const std::string csv = hashes_csv(manifest);
  write_text(golden / "golden.toml", golden_toml("SCN-BLAIR-T1", seed->as_string(), 0));
  write_text(golden / "hashes.csv", csv);
  // A folder outside the golden set whose scenario file is in neither scenarios/ nor tests/scenarios/.
  write_text(deploy / "tests" / "golden" / "SCN-NO-FILE" / "golden.toml", golden_toml("SCN-NO-FILE", "1", 0));
  write_text(deploy / "tests" / "golden" / "SCN-NO-FILE" / "hashes.csv", csv);

  // golden: the run of the golden folder reproduces the six hashes; the others are SKIP or FAIL.
  const clitest::Result pass = verify({"golden"});
  INFO(pass.out << pass.err);
  CHECK(pass.code == 4);
  CHECK(has_line(pass, "PASS SCN-BLAIR-T1 golden: six hashes equal, result " + result_hash));
  CHECK(has_line(pass, "FAIL SCN-NO-FILE golden: no scenario file scenarios/scn_no_file.toml or "
                       "tests/scenarios/scn_no_file.toml"));
  CHECK(has_line(pass, "SKIP SCN-ARC-SINGLE golden: no folder tests/golden/SCN-ARC-SINGLE"));
  CHECK(clitest::lines_of(pass.out).back() == "summary rows=5 pass=1 fail=1 not_run=0 skip=3");
  CHECK_FALSE(fs::exists(deploy / "verify_tmp"));   // made for the run and removed at the end
  fs::remove_all(deploy / "tests" / "golden" / "SCN-NO-FILE");

  // smoke compares the result row; all has every row of the three bundles once, the golden row judged on six hashes.
  const clitest::Result smoke = verify({});
  INFO(smoke.out << smoke.err);
  CHECK(smoke.code == 0);
  CHECK(has_line(smoke, "PASS SCN-BLAIR-T1 golden: result hash equal " + result_hash));
  const clitest::Result all = verify({"all", "--out", clitest::u8string(deploy / "all")});
  INFO(all.out << all.err);
  CHECK(all.code == 0);
  CHECK(has_line(all, "PASS SCN-BLAIR-T1 golden: six hashes equal, result " + result_hash));
  CHECK(has_line(all, "PASS EQ-02-001 registry: H_reg " + std::string(clitest::embedded_registry().hash_hex())));
  const std::vector<std::string> all_csv = clitest::lines_of(clitest::read_text(deploy / "all" / "verify.csv"));
  std::set<std::string> keys;
  for (std::size_t i = 1; i < all_csv.size(); ++i) {
    const std::size_t second = all_csv[i].find(',', all_csv[i].find(',') + 1);
    CHECK(keys.insert(all_csv[i].substr(0, second)).second);   // one row per id and kind
  }
  const std::size_t vector_files = static_cast<std::size_t>(std::count_if(
      fs::directory_iterator(deploy / "tests" / "vectors"), fs::directory_iterator(), [](const fs::directory_entry& e) {
        return e.path().extension() == ".toml" && clitest::u8string(e.path().filename()).rfind("TV-", 0) == 0;
      }));
  // The vectors bundle's rows, EQ-02-001, EQ-02-010 and the four rows of the golden set, at least.
  CHECK(keys.count("SCN-BLAIR-T1,golden") == 1);
  CHECK(keys.count("EQ-02-010,options") == 1);
  CHECK(keys.size() >= vector_files + 2 + 4);
  // The golden run of --verify with --out stays below the output root.
  CHECK(fs::is_directory(deploy / "all" / "SCN-BLAIR-T1"));

  // A wrong track hash fails golden (exit code 4, the stream named) and not smoke, which reads the result row only.
  write_text(golden / "hashes.csv", wrong_hash(csv, "track"));
  const clitest::Result track = verify({"golden", "--out", clitest::u8string(deploy / "wrong_track")});
  INFO(track.out << track.err);
  CHECK(track.code == 4);
  CHECK(has_line(track, "FAIL SCN-BLAIR-T1 golden: hashes differ from the golden: track"));
  const std::vector<std::string> track_csv =
      clitest::lines_of(clitest::read_text(deploy / "wrong_track" / "verify.csv"));
  CHECK(std::find(track_csv.begin(), track_csv.end(),
                  "SCN-BLAIR-T1,golden,FAIL,hashes differ from the golden: track") != track_csv.end());
  CHECK(verify({}).code == 0);
  // A wrong result hash fails both.
  write_text(golden / "hashes.csv", wrong_hash(csv, "result"));
  const clitest::Result result = verify({});
  INFO(result.out << result.err);
  CHECK(result.code == 4);
  CHECK(has_line(result, "FAIL SCN-BLAIR-T1 golden: hashes differ from the golden: result"));

  // An existing verify_tmp/ is the command-level E-CFG OUTPUT_EXISTS when a golden run is due; nothing runs.
  fs::create_directories(deploy / "verify_tmp");
  const clitest::Result exists = verify({"golden"});
  CHECK(exists.code == 2);
  CHECK(exists.err.rfind("E-CFG OUTPUT_EXISTS argv#1 - = -: ", 0) == 0);
  CHECK(exists.out.empty());
  CHECK(fs::is_empty(deploy / "verify_tmp"));
  // The vectors bundle makes no golden run and ignores it.
  CHECK(verify({"vectors"}).code == 0);
  // A verify_tmp/ that holds the work of another command stays as it is.
  write_text(deploy / "verify_tmp" / "SCN-BLAIR-T1" / "other.txt", "another command's run");
  const clitest::Result busy = verify({"golden"});
  CHECK(busy.code == 2);
  CHECK(busy.err.rfind("E-CFG OUTPUT_EXISTS argv#1 - = -: ", 0) == 0);
  CHECK(clitest::read_text(deploy / "verify_tmp" / "SCN-BLAIR-T1" / "other.txt") == "another command's run");
  fs::remove_all(deploy / "verify_tmp");

  // A verify_tmp that is a junction whose target is gone: std::filesystem::exists follows it and finds nothing, but
  // the name exists. It is OUTPUT_EXISTS as well, and the junction stays.
  REQUIRE(make_junction(deploy / "verify_tmp", deploy / "no_such_folder"));
  REQUIRE_FALSE(fs::exists(deploy / "verify_tmp"));
  const clitest::Result dangling = verify({"golden"});
  INFO(dangling.out << dangling.err);
  CHECK(dangling.code == 2);
  CHECK(dangling.err.rfind("E-CFG OUTPUT_EXISTS argv#1 - = -: ", 0) == 0);
  CHECK(dangling.out.empty());
  CHECK(fs::symlink_status(deploy / "verify_tmp").type() != fs::file_type::not_found);
  REQUIRE(fs::remove(deploy / "verify_tmp"));

  // A deployment root where verify_tmp cannot be made: the output root of the golden runs cannot be created
  // (CH02 2.4b.6, E-IO OUTPUT_ROOT, exit code 1); nothing runs and nothing is written.
  {
    const DenyAccess no_folder(deploy, FILE_ADD_SUBDIRECTORY);
    REQUIRE(no_folder.applied());
    const clitest::Result denied = verify({"golden"});
    INFO(denied.out << denied.err);
    CHECK(denied.code == 1);
    CHECK(denied.err == "E-IO OUTPUT_ROOT\n");
    CHECK(denied.out.empty());
  }
  CHECK_FALSE(fs::exists(deploy / "verify_tmp"));
}

TEST_CASE("--verify golden: verify_tmp is reserved by making it; a second reservation of the same folder finds it "
          "(CH02 2.5.5)",
          "[cli][verify][golden]") {
  const fs::path root = clitest::fresh_dir("reserve");
  const fs::path tmp = root / "verify_tmp";
  // The first command makes the folder; a second one, at any time while the first holds it, gets kExists and makes
  // nothing, so it has nothing to remove.
  CHECK(vf::reserve_work_folder(tmp) == vf::Reservation::kMade);
  CHECK(fs::is_directory(tmp));
  write_text(tmp / "run" / "DONE", "first command");
  CHECK(vf::reserve_work_folder(tmp) == vf::Reservation::kExists);
  CHECK(clitest::read_text(tmp / "run" / "DONE") == "first command");
  // A file of that name is there as well.
  write_text(root / "file_tmp", "x");
  CHECK(vf::reserve_work_folder(root / "file_tmp") == vf::Reservation::kExists);
  CHECK(clitest::read_text(root / "file_tmp") == "x");
  // No parent folder: nothing is made and nothing exists.
  CHECK(vf::reserve_work_folder(root / "no_parent" / "verify_tmp") == vf::Reservation::kFailed);
  CHECK_FALSE(fs::exists(root / "no_parent"));
}

TEST_CASE("--verify golden (CH14 14.7.1, REQ-VV-018): a golden of the golden set is run 0; a golden.toml with run "
          "index 1 and the hashes of run 1 is a FAIL, not a PASS of run 1",
          "[cli][verify][golden]") {
  const fs::path deploy = copy_deployment("golden_run1");
  // Run 1 of SCN-BLAIR-T1 with the scenario's own seed, and a golden folder that names run 1 with its six hashes.
  const sim::serial::Value manifest = blair_run(deploy, deploy / "reference", 1);
  const sim::serial::Value* seed = path_in(manifest, {"run", "master_seed"});
  const sim::serial::Value* index = path_in(manifest, {"run", "run_index"});
  REQUIRE(seed != nullptr);
  REQUIRE(seed->is_string());
  REQUIRE(index != nullptr);
  REQUIRE(index->is_int());
  CHECK(index->as_int() == 1);
  const fs::path golden = deploy / "tests" / "golden" / "SCN-BLAIR-T1";
  write_text(golden / "golden.toml", golden_toml("SCN-BLAIR-T1", seed->as_string(), 1));
  write_text(golden / "hashes.csv", hashes_csv(manifest));
  const clitest::Result r =
      clitest::run_in_process({"--verify", "golden"}, clitest::embedded_registry(), deploy);
  INFO(r.out << r.err);
  CHECK(r.code == 4);
  const std::vector<std::string> lines = clitest::lines_of(r.out);
  CHECK(std::find(lines.begin(), lines.end(),
                  "FAIL SCN-BLAIR-T1 golden: golden.toml: run_index is not 0, the run of the golden set") !=
        lines.end());
  CHECK(lines.back() == "summary rows=4 pass=0 fail=1 not_run=0 skip=3");
  CHECK_FALSE(fs::exists(deploy / "verify_tmp"));
}

TEST_CASE("--verify golden and smoke (CH02 2.5.5, CH14 14.7.1): SKIP only for a golden folder that is not there; a "
          "golden path that cannot be inspected or listed is a FAIL naming it",
          "[cli][verify][golden]") {
  const fs::path deploy = copy_deployment("golden_unreadable");
  const fs::path golden_dir = deploy / "tests" / "golden";
  fs::create_directories(golden_dir / "SCN-BLAIR-T1");
  const auto has_line = [](const clitest::Result& r, const std::string& line) {
    const std::vector<std::string> lines = clitest::lines_of(r.out);
    return std::find(lines.begin(), lines.end(), line) != lines.end();
  };
  {
    // tests/golden/ cannot be listed, and the attributes of tests/golden/SCN-BLAIR-T1 cannot be read (the right to
    // read them is denied on the folder and is not granted through a listing of its parent).
    const DenyAccess no_attributes(golden_dir / "SCN-BLAIR-T1", FILE_READ_ATTRIBUTES);
    const DenyAccess no_listing(golden_dir, FILE_LIST_DIRECTORY);
    REQUIRE(no_attributes.applied());
    REQUIRE(no_listing.applied());
    std::error_code ec;
    (void)fs::status(golden_dir / "SCN-BLAIR-T1", ec);
    REQUIRE(ec);
    const fs::directory_iterator it(golden_dir, ec);
    REQUIRE(ec);
    const clitest::Result g = clitest::run_in_process({"--verify", "golden"}, clitest::embedded_registry(), deploy);
    INFO(g.out << g.err);
    CHECK(g.code == 4);
    CHECK(has_line(g, "FAIL SCN-BLAIR-T1 golden: cannot inspect tests/golden/SCN-BLAIR-T1 (system error 5)"));
    CHECK(has_line(g, "FAIL tests/golden golden: cannot list the folder tests/golden (system error 5)"));
    for (const char* id : {"SCN-ARC-SINGLE", "SCN-VV-OVERLOAD", "SCN-VV-VARIANTS"})
      CHECK(has_line(g, "SKIP " + std::string(id) + " golden: no folder tests/golden/" + id));
    CHECK(clitest::lines_of(g.out).back() == "summary rows=5 pass=0 fail=2 not_run=0 skip=3");
    // The smoke bundle judges the same golden path of SCN-BLAIR-T1.
    const clitest::Result s = clitest::run_in_process({"--verify"}, clitest::embedded_registry(), deploy);
    INFO(s.out << s.err);
    CHECK(s.code == 4);
    CHECK(has_line(s, "FAIL SCN-BLAIR-T1 golden: cannot inspect tests/golden/SCN-BLAIR-T1 (system error 5)"));
    CHECK(has_line(s, "SKIP SCN-ARC-SINGLE golden: no folder tests/golden/SCN-ARC-SINGLE"));
    CHECK_FALSE(fs::exists(deploy / "verify_tmp"));   // no golden run is due
  }
  // With the rights back, the empty folder of SCN-BLAIR-T1 is a golden folder without golden.toml: FAIL of the folder.
  const clitest::Result g = clitest::run_in_process({"--verify", "golden"}, clitest::embedded_registry(), deploy);
  INFO(g.out << g.err);
  CHECK(g.code == 4);
  CHECK(has_line(g, "FAIL SCN-BLAIR-T1 golden: no readable golden.toml"));
  CHECK(clitest::lines_of(g.out).back() == "summary rows=4 pass=0 fail=1 not_run=0 skip=3");
  CHECK_FALSE(fs::exists(deploy / "verify_tmp"));
}
