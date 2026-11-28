// SPDX-License-Identifier: MIT
// pharos.exe end to end, started as a child process in scratch folders: SELF_CHECK at start (Algorithm 2.4), --run of
// SCN-BLAIR-T1 twice with the same result hash and the in-process run_one hash, --version against the manifest of that
// run (TST-ARC-009, REQ-ARC-018), --validate of every file in scenarios/, the 24 TV-ARC-010 lines (exit code 2, no
// folder, REQ-ARC-017), an argument that is not well-formed UTF-16, no argument without a GUI, --list, --verify,
// --campaign and the campaign --validate, and the first statement of wmain (REQ-ARC-019).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "app/cli.hpp"
#include "app/plugin_table.hpp"
#include "core/serial/jcs.hpp"
#include "unit/cli/cli_test_util.hpp"

namespace {

namespace fs = std::filesystem;
using clitest::Result;

std::vector<std::wstring> wargs(const std::vector<std::string>& a) {
  std::vector<std::wstring> out;
  for (const std::string& s : a) out.push_back(clitest::wide(s));
  return out;
}

Result exe(const std::vector<std::string>& args, const fs::path& cwd) { return clitest::run_exe(wargs(args), cwd); }

void require_started() {
  if (!clitest::exe_self_check().empty()) SKIP(clitest::self_check_text());
}

fs::path run_folder(const fs::path& out, std::string_view scenario_id) {
  fs::path found;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(out / clitest::u8path(scenario_id), ec))
    if (e.is_directory()) found = e.path();
  return found;
}

std::string manifest_text(const sim::serial::Value& m, std::string_view dotted) {
  const sim::serial::Value* v = &m;
  std::size_t from = 0;
  while (v != nullptr && from <= dotted.size()) {
    const std::size_t dot = dotted.find('.', from);
    v = v->find(dotted.substr(from, dot == std::string_view::npos ? std::string_view::npos : dot - from));
    if (dot == std::string_view::npos) break;
    from = dot + 1;
  }
  if (v == nullptr) return "<absent>";
  if (v->is_null()) return std::string();
  if (v->is_bool()) return v->as_bool() ? "true" : "false";
  if (v->is_int()) return std::to_string(v->as_int());
  if (v->is_string()) return v->as_string();
  std::string jcs;
  return sim::serial::write_jcs(*v, jcs).ok() ? jcs : std::string("<unwritable>");
}

std::vector<std::string> split(std::string_view s) {
  std::vector<std::string> out;
  std::size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && s[i] == ' ') ++i;
    const std::size_t from = i;
    while (i < s.size() && s[i] != ' ') ++i;
    if (i > from) out.emplace_back(s.substr(from, i - from));
  }
  return out;
}

}  // namespace

TEST_CASE("pharos.exe: SELF_CHECK at start (CH02 Algorithm 2.4, 2.7a.2, 2.8.3)", "[cli][exe]") {
  const fs::path cwd = clitest::fresh_dir("exe_selfcheck");
  const Result r = exe({"--version"}, cwd);
  const std::vector<std::string>& problems = clitest::exe_self_check();
  if (problems.empty()) {
    CHECK(r.code == 0);
    CHECK(clitest::lines_of(r.out).size() == 14);
  } else {
    // The registry of this build and the code binding table disagree: every command ends with exit code 1 before
    // the command line is read, with one E-RES SELF_CHECK line per violation.
    WARN(clitest::self_check_text());
    CHECK(r.code == 1);
    CHECK(r.out.empty());
    std::string want;
    for (const std::string& l : problems) want += "E-RES SELF_CHECK " + l + "\n";
    CHECK(r.err == want);
  }
}

TEST_CASE("pharos.exe --run SCN-BLAIR-T1 twice, --version against its manifest (TST-ARC-009)", "[cli][exe]") {
  require_started();
  const fs::path cwd = clitest::fresh_dir("exe_run");
  const std::string t1 = clitest::u8string(clitest::repo_root() / "scenarios" / "scn_blair_t1.toml");
  const Result a = exe({"--run", t1, "--out", "a"}, cwd);   // relative output root: below the working folder
  INFO(a.err);
  REQUIRE(a.code == 0);
  CHECK(a.out.empty());
  const Result b = exe({"--run", t1, "--out", "b"}, cwd);
  REQUIRE(b.code == 0);
  const fs::path dir_a = run_folder(cwd / "a", "SCN-BLAIR-T1");
  const fs::path dir_b = run_folder(cwd / "b", "SCN-BLAIR-T1");
  REQUIRE_FALSE(dir_a.empty());
  REQUIRE_FALSE(dir_b.empty());
  CHECK(dir_a.filename() == dir_b.filename());
  const std::vector<std::string> done_a = clitest::lines_of(clitest::read_text(dir_a / "DONE"));
  const std::vector<std::string> done_b = clitest::lines_of(clitest::read_text(dir_b / "DONE"));
  REQUIRE(done_a.size() == 3);
  REQUIRE(done_b.size() == 3);
  CHECK(done_a[0] == "status=OK");   // CH12 12.1.3
  CHECK(done_b[0] == "status=OK");
  CHECK(done_a[1] == done_b[1]);   // same (C, M, r): same result hash (CH02 2.5.4)
  CHECK(done_a[1].rfind("result_hash=", 0) == 0);
  CHECK(done_a[1].size() == std::string("result_hash=").size() + 64);
  // The same run in this process through run_one: the same result hash (one code path, REQ-ARC-011).
  const Result in = clitest::run_in_process({"--run", t1, "--out", clitest::u8string(cwd / "c")});
  REQUIRE(in.code == 0);
  CHECK(clitest::lines_of(clitest::read_text(run_folder(cwd / "c", "SCN-BLAIR-T1") / "DONE"))[1] == done_a[1]);
  // The folder exists now: E-CFG OUTPUT_EXISTS, exit code 2.
  const Result again = exe({"--run", t1, "--out", "a"}, cwd);
  CHECK(again.code == 2);
  CHECK(again.err.find("E-CFG OUTPUT_EXISTS") != std::string::npos);

  // TST-ARC-009: every --version value equals the manifest field of the same path written by the same executable.
  const sim::serial::Value manifest = clitest::read_json(dir_a / "manifest.json");
  REQUIRE(manifest.is_object());
  const Result v = exe({"--version"}, cwd);
  REQUIRE(v.code == 0);
  const std::vector<std::string> lines = clitest::lines_of(v.out);
  REQUIRE(lines.size() == 14);
  for (const std::string& line : lines) {
    const std::size_t eq = line.find('=');
    REQUIRE(eq != std::string::npos);
    INFO(line);
    CHECK(manifest_text(manifest, line.substr(0, eq)) == line.substr(eq + 1));
  }
  // The manifest's build.exe_sha256 is the SHA-256 of pharos.exe (Algorithm 2.4).
  CHECK(manifest_text(manifest, "build.exe_sha256").size() == 64);
}

TEST_CASE("pharos.exe --validate on every file of scenarios/", "[cli][exe]") {
  require_started();
  const fs::path cwd = clitest::fresh_dir("exe_validate");
  std::vector<fs::path> files;
  for (const auto& e : fs::directory_iterator(clitest::repo_root() / "scenarios"))
    if (e.is_regular_file() && e.path().extension() == ".toml") files.push_back(e.path());
  std::sort(files.begin(), files.end());
  REQUIRE(files.size() >= 7);
  for (const fs::path& f : files) {
    const std::string name = clitest::u8string(f.filename());
    INFO(name);
    const Result r = exe({"--validate", clitest::u8string(f)}, cwd);
    const std::vector<std::string> lines = clitest::lines_of(r.out);
    REQUIRE(lines.size() >= 2);
    UNSCOPED_INFO(lines.back());
    CHECK(lines.front().rfind("cell=- config_hash=", 0) == 0);
    const std::vector<std::string> summary = split(lines.back());
    REQUIRE(summary.size() == 4);
    CHECK(summary[0] == "summary");
    CHECK(summary[1] == "cells=1");
    const std::size_t errors = std::stoul(summary[2].substr(summary[2].find('=') + 1));
    const std::size_t warnings = std::stoul(summary[3].substr(summary[3].find('=') + 1));
    CHECK(lines.size() == errors + warnings + 2);
    std::size_t e_lines = 0;
    for (std::size_t i = 1; i + 1 < lines.size(); ++i) {
      const bool error = lines[i].rfind("E-CFG ", 0) == 0;
      CHECK((error || lines[i].rfind("W-", 0) == 0));
      e_lines += error ? 1u : 0u;
    }
    CHECK(e_lines == errors);
    CHECK(r.code == (errors == 0 ? 0 : 2));
    CHECK(r.err.empty());
    // The single-target benchmark files and SCN-ARC-SINGLE run to OK, so they validate without an error.
    if (name.rfind("scn_blair_t", 0) == 0 || name == "scn_arc_single.toml") CHECK(r.code == 0);
  }
  CHECK(fs::is_empty(cwd));   // --validate writes no file
}

TEST_CASE("pharos.exe: TV-ARC-010 error lines end with exit code 2 and make no folder (REQ-ARC-017)", "[cli][exe]") {
  require_started();
  const fs::path cwd = clitest::fresh_dir("exe_grammar");
  for (const clitest::TvArc010Row& row : clitest::kTvArc010) {
    INFO(row.line);
    const Result r = exe(split(row.line), cwd);
    CHECK(r.code == 2);
    CHECK(r.out.empty());
    CHECK(r.err.rfind("E-CFG " + std::string(row.expected) + " argv#", 0) == 0);
    CHECK(clitest::lines_of(r.err).size() == 1);
  }
  CHECK(fs::is_empty(cwd));
}

TEST_CASE("pharos.exe: ill-formed UTF-16, no argument, --list, --verify", "[cli][exe]") {
  require_started();
  const fs::path cwd = clitest::fresh_dir("exe_misc");
  // An unpaired surrogate has no UTF-8 form: CLI_VALUE at that argument (CH02 2.5.3).
  const Result bad = clitest::run_exe({L"--validate", std::wstring(1, static_cast<wchar_t>(0xD800))}, cwd);
  CHECK(bad.code == 2);
  CHECK(bad.err == "E-CFG CLI_VALUE argv#2 - = -: the argument is not well-formed UTF-16\n");
#ifndef PILOT_PHAROS_WITH_GUI
  const Result none = exe({}, cwd);
  CHECK(none.code == 2);
  CHECK(none.err == "E-CFG CLI_NO_GUI argv#0 - = -: GUI not built\n");
#endif
  const Result list = exe({"--list", "plugins"}, cwd);
  CHECK(list.code == 0);
  // One line per plug-in of the build's registration table (ALG ID order); ALG-EDF-v1 is always among them.
  const std::vector<std::string> plugins = clitest::lines_of(list.out);
  CHECK(plugins.size() == sim::app::registration_table().size());
  CHECK(std::find(plugins.begin(), plugins.end(), "ALG-EDF-v1 api=1.0 validate_of=no") != plugins.end());
  // --verify (smoke) and --verify vectors on the deployment root of the build folder (staged by sim_stage).
  const Result smoke = exe({"--verify"}, cwd);
  INFO(smoke.out);
  CHECK(smoke.code == 0);
  CHECK(smoke.out.find("PASS EQ-02-001 registry") != std::string::npos);
  CHECK(smoke.out.find("PASS EQ-02-010 options") != std::string::npos);
  CHECK(clitest::lines_of(smoke.out).back().find(" fail=0 ") != std::string::npos);
  const Result vectors = exe({"--verify", "vectors", "--out", "verdict"}, cwd);
  INFO(vectors.out);
  CHECK(vectors.code == 0);
  const std::vector<std::string> csv = clitest::lines_of(clitest::read_text(cwd / "verdict" / "verify.csv"));
  REQUIRE(csv.size() > 40);
  CHECK(csv[0] == "id,kind,status,detail");
  for (std::size_t i = 1; i < csv.size(); ++i) CHECK(csv[i].find(",FAIL,") == std::string::npos);
}

TEST_CASE("pharos.exe --campaign with 1 and 4 workers: the same batch files (REQ-LOG-024), the campaign --validate",
          "[cli][exe]") {
  require_started();
  const fs::path cwd = clitest::fresh_dir("exe_campaign");
  const std::string file = clitest::write_two_arm_campaign(cwd);
  const Result one = exe({"--campaign", file, "--out", "one", "--threads", "1"}, cwd);
  INFO(one.err);
  REQUIRE(one.code == 0);
  CHECK(one.out.empty());
  const Result four = exe({"--campaign", file, "--out", "four", "--threads", "4"}, cwd);
  INFO(four.err);
  REQUIRE(four.code == 0);
  for (const char* f : {"batch_runs.csv", "batch_cells.csv", "batch_pairs.csv", "batch_capacity.csv",
                        "batch_timeseries.csv"}) {
    INFO(f);
    const std::string a = clitest::read_text(cwd / "one" / "CLI-TWO-ARMS" / f);
    CHECK_FALSE(a.empty());
    CHECK(a == clitest::read_text(cwd / "four" / "CLI-TWO-ARMS" / f));
  }
  const sim::serial::Value m1 = clitest::read_json(cwd / "one" / "CLI-TWO-ARMS" / "campaign_manifest.json");
  const sim::serial::Value m4 = clitest::read_json(cwd / "four" / "CLI-TWO-ARMS" / "campaign_manifest.json");
  CHECK(manifest_text(m1, "campaign_hash") == manifest_text(m4, "campaign_hash"));
  CHECK(manifest_text(m1, "manifest_digest") == manifest_text(m4, "manifest_digest"));   // env is outside the digest
  CHECK(manifest_text(m1, "env.threads") == "1");
  CHECK(manifest_text(m4, "env.threads") == "4");
  // The same command again into the same folder: every run is finished, nothing runs, the files are the same.
  const std::string cells = clitest::read_text(cwd / "one" / "CLI-TWO-ARMS" / "batch_cells.csv");
  const Result again = exe({"--campaign", file, "--out", "one", "--threads", "2"}, cwd);
  CHECK(again.code == 0);
  CHECK(clitest::read_text(cwd / "one" / "CLI-TWO-ARMS" / "batch_cells.csv") == cells);
  // --validate of the campaign file through the executable: two cell lines and no error.
  const Result v = exe({"--validate", file}, cwd);
  INFO(v.out);
  CHECK(v.code == 0);
  CHECK(v.err.empty());
  const std::vector<std::string> lines = clitest::lines_of(v.out);
  REQUIRE_FALSE(lines.empty());
  CHECK(lines.back().rfind("summary cells=2 errors=0 warnings=", 0) == 0);
  CHECK(std::count_if(lines.begin(), lines.end(), [](const std::string& l) { return l.rfind("cell=", 0) == 0; }) == 2);
}

TEST_CASE("REQ-ARC-019: the first statement of wmain is _set_FMA3_enable(0)", "[cli][exe]") {
  const std::string text = clitest::read_text(clitest::repo_root() / "src" / "app" / "main.cpp");
  const std::size_t at = text.find("int wmain(int argc, wchar_t** argv) {");
  REQUIRE(at != std::string::npos);
  std::size_t from = text.find('\n', at) + 1;
  while (text.compare(from, 2, "  ") == 0 && text.compare(from + 2, 2, "//") == 0) from = text.find('\n', from) + 1;
  const std::string first = text.substr(from, text.find(';', from) - from);
  CHECK(first == "  const int fma3_enable_ret = _set_FMA3_enable(0)");
}
