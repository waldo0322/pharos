// SPDX-License-Identifier: MIT
// pharos.exe end to end, started as a child process in scratch folders: SELF_CHECK at start (Algorithm 2.4), --run of
// SCN-BLAIR-T1 twice with the same result hash and the in-process run_one hash, --version against the manifest of that
// run (TST-ARC-009, REQ-ARC-018), --validate of every file in scenarios/, the 24 TV-ARC-010 lines (exit code 2, no
// folder, REQ-ARC-017), an argument that is not well-formed UTF-16, no argument without a GUI, --list, --verify,
// --campaign and the campaign --validate, and the first statement of wmain (REQ-ARC-019).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "app/cli.hpp"
#include "app/plugin_table.hpp"
#include "core/serial/jcs.hpp"
#include "core/utf8_path.hpp"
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
  for (const auto& e : fs::directory_iterator(out / sim::core::path_from_utf8(scenario_id), ec))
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
  CHECK(a.err.empty());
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
  CHECK(again.err == "E-CFG OUTPUT_EXISTS SCN-BLAIR-T1/s1996-r00000: the run folder exists\n");
  // An overwrite that stopped after it had moved the run away: the run gets its folder back, and the message says so.
  const fs::path trash = fs::path(dir_a) += ".trash";
  fs::rename(dir_a, trash);
  const Result back = exe({"--run", t1, "--out", "a"}, cwd);
  CHECK(back.code == 2);
  CHECK(back.err == "E-CFG OUTPUT_EXISTS SCN-BLAIR-T1/s1996-r00000: the run folder exists (restored from "
                    "SCN-BLAIR-T1/s1996-r00000.trash after an interrupted overwrite)\n");
  CHECK(clitest::lines_of(clitest::read_text(dir_a / "DONE")) == done_a);
  CHECK_FALSE(fs::exists(trash));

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

TEST_CASE("pharos.exe --run accepts spaces, parentheses and Korean letters in the scenario name", "[cli][exe]") {
  require_started();
  const fs::path cwd = clitest::fresh_dir("exe_input_path");
  const fs::path plain = clitest::repo_root() / "scenarios" / "scn_arc_single.toml";
  const fs::path copy = cwd / u8"arc (시험)+~.toml";
  fs::copy_file(plain, copy);
  const std::string name = clitest::u8string(copy.filename());
  REQUIRE(exe({"--run", clitest::u8string(plain), "--out", "plain"}, cwd).code == 0);
  REQUIRE(exe({"--run", name, "--out", "copy"}, cwd).code == 0);
  const fs::path dir = run_folder(cwd / "copy", "SCN-ARC-SINGLE");
  const auto done = clitest::lines_of(clitest::read_text(dir / "DONE"));
  REQUIRE(done.size() == 3);
  CHECK(done[0] == "status=OK");
  CHECK(done[1] == clitest::lines_of(clitest::read_text(run_folder(cwd / "plain", "SCN-ARC-SINGLE") / "DONE")).at(1));
  CHECK_FALSE(clitest::read_text(dir / "model_card.md").empty());

  std::ofstream(copy, std::ios::app | std::ios::binary) << "\ntrack_class = \"nosuch\"\n";
  REQUIRE(exe({"--run", name, "--out", "bad"}, cwd).code == 2);
  const fs::path bad = run_folder(cwd / "bad", "SCN-ARC-SINGLE");
  CHECK(fs::exists(bad / "config.resolved.toml"));
  CHECK_FALSE(fs::exists(bad / "scenario.resolved.toml"));
  CHECK(clitest::read_text(bad / "DONE").starts_with("status=REJECTED\n"));
}

TEST_CASE("pharos.exe reports validation errors, a stop and campaign counts on standard error", "[cli][exe]") {
  require_started();
  const fs::path cwd = clitest::fresh_dir("exe_status");
  const std::string t1 = clitest::u8string(clitest::repo_root() / "scenarios" / "scn_blair_t1.toml");
  const Result bad = exe({"--run", t1, "--out", "bad", "--set", "loging.level='L1'"}, cwd);
  REQUIRE(bad.code == 2);
  CHECK(bad.out.empty());
  CHECK(clitest::lines_of(bad.err).size() == 1);
  CHECK(bad.err == "E-CFG CFG_UNKNOWN_KEY --set#1 loging.level = \"L1\": key is not in the schema\n");

  // A printed folder has the separator of the system, also when --out was given with "/".
  const auto native = [](const char* folder) { return clitest::u8string(fs::path(folder).make_preferred()); };

  // The squared gain overflows at the first dwell.
  const std::vector<std::string> stopping{"--run", t1, "--out", "runs/stop", "--set", "radar.gain_lin=1e200", "--overwrite"};
  const Result stop = exe(stopping, cwd);
  REQUIRE(stop.code == 3);
  CHECK(stop.out.empty());
  CHECK(clitest::lines_of(stop.err).size() == 1);
  CHECK(stop.err.starts_with("ABORT_NUMERIC t_us=1000 RAD_MONO_CAL: "));
  CHECK(stop.err.ends_with(" " + native("runs/stop/SCN-BLAIR-T1/s1996-r00000") + "\n"));

  // The rest of an interrupted overwrite: a displaced run and new results next to the run.
  const std::string run = "runs/stop/SCN-BLAIR-T1/s1996-r00000";
  for (const char* rest : {".trash", ".tmp"}) {
    fs::create_directory(cwd / (run + rest));
    std::ofstream(cwd / (run + rest) / "DONE") << "done";
  }
  const Result conflict = exe(stopping, cwd);
  CHECK(conflict.code == 3);
  CHECK(conflict.err.starts_with("ABORT_IO conflicting run folders " + native(run.c_str()) + ", " +
                                 native((run + ".trash").c_str()) + ", " + native((run + ".tmp").c_str()) + ". "));

  const std::string file = clitest::write_two_arm_campaign(cwd);
  const Result batch = exe({"--campaign", file, "--out", "runs/batch", "--threads", "1",
                            "--set", "target[t].track_class='nosuch'"}, cwd);
  REQUIRE(batch.code == 2);
  CHECK(batch.out.empty());
  const std::vector<std::string> counts = clitest::lines_of(batch.err);
  REQUIRE(counts.size() == 2);
  CHECK(counts[0] ==
        "campaign OK=0 REJECTED=20 ABORT_PLUGIN=0 ABORT_NUMERIC=0 ABORT_RESOURCE=0 ABORT_IO=0 ABORT_USER=0");
  // The first run in cell and run order: its arm, the first error of its validation and its folder.
  CHECK(counts[1].starts_with("REJECTED arm=EDF run_index=0 E-CFG "));
  CHECK(counts[1].find("nosuch") != std::string::npos);
  CHECK(counts[1].ends_with(" " + native("runs/batch/CLI-TWO-ARMS/c00000/r00000")));

  // The reading stops at the last run, so the counts of the runs before it are no result of the campaign.
  std::ofstream(cwd / "runs" / "batch" / "CLI-TWO-ARMS" / "c00001" / "r00009" / "manifest.json",
                std::ios::app | std::ios::binary)
      << "\n";
  const Result partial = exe({"--campaign", file, "--out", "runs/batch", "--threads", "1",
                              "--set", "target[t].track_class='nosuch'"}, cwd);
  CHECK(partial.code == 1);
  CHECK(partial.err.starts_with("E-IO AGGREGATE_HASH CLI-TWO-ARMS/c00001/r00009: "));
  CHECK(partial.err.find("campaign OK=") == std::string::npos);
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

TEST_CASE("REQ-ARC-019: the first statement of wmain is _set_FMA3_enable(0)", "[cli][exe][REQ-EXE-021]") {
  for (bool gui : {false, true}) {
    CAPTURE(gui);
    const auto src = clitest::repo_root() / "src";
    const auto lines = clitest::lines_of(clitest::read_text((gui ? src / "gui" : src) / "app" / "main.cpp"));
    auto it = std::find(lines.begin(), lines.end(), "int wmain(int argc, wchar_t** argv) {");
    REQUIRE(it != lines.end());
    const auto next = [&] {
      while (it != lines.end() && ++it != lines.end())
        if (!it->starts_with("  //")) return *it;
      return std::string{};
    };
    if (gui) {
      CHECK(next().starts_with("  if (_set_FMA3_enable(0) != 0) {"));
    } else {
      CHECK(next().starts_with("  const int fma3_enable_ret = _set_FMA3_enable(0);"));
      CHECK(next().starts_with("  if (fma3_enable_ret != 0) {"));
    }
    CHECK(next() == R"(    std::fputs("E-RES FMA3_DISABLE\n", stderr);)");
    CHECK(next() == "    return 1;");
  }
}
