// SPDX-License-Identifier: MIT
// The commands of CH02 2.5.1 in-process (run_arguments with captured output): --version (2.5.6), --help, --list,
// --run (exit codes, OUTPUT_EXISTS, --overwrite, a rejected configuration, an output root that cannot be made, the
// plug-in of an extension entry), --validate (the cell, message and summary lines of 2.5.3 against the manifest of the
// same scenario or of the campaign cells' first runs; one read of each input file), --campaign (the campaign folder
// of CH12 12.10.1), --model-card, GUI mode with and without a GUI entry, and the commands that are not built yet.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "app/cli.hpp"
#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "core/serial/number.hpp"
#include "core/serial/schema.hpp"
#include "generated/build_info.hpp"
#include "log/manifest.hpp"
#include "unit/cli/cli_test_util.hpp"

namespace {

namespace fs = std::filesystem;
using clitest::Result;

std::string scenario(std::string_view name) {
  return clitest::u8string(clitest::repo_root() / "scenarios" / clitest::u8path(std::string(name) + ".toml"));
}

// The only run folder below <out>/<scenario id>/ (CH12 12.1.1).
fs::path run_folder(const fs::path& out, std::string_view scenario_id) {
  fs::path found;
  for (const auto& e : fs::directory_iterator(out / clitest::u8path(scenario_id)))
    if (e.is_directory()) found = e.path();
  return found;
}

const sim::serial::Value* member(const sim::serial::Value& v, std::string_view a, std::string_view b = {}) {
  const sim::serial::Value* x = v.find(a);
  if (x != nullptr && !b.empty()) x = x->find(b);
  return x;
}

std::string text_of(const sim::serial::Value* v) {
  if (v == nullptr || v->is_null()) return "-";
  if (v->is_int()) return std::to_string(v->as_int());
  if (v->is_number()) return std::string(sim::serial::format_txt(v->as_double()).view());
  return v->is_string() ? v->as_string() : std::string("?");
}

// "key=value" fields of a space-separated line.
std::string field(const std::string& line, std::string_view key) {
  const std::string k = " " + std::string(key) + "=";
  std::size_t at = line.find(k);
  if (at == std::string::npos) at = line.rfind(std::string(key) + "=", 0) == 0 ? 0 : std::string::npos;
  if (at == std::string::npos) return "?";
  const std::size_t from = line.find('=', at) + 1;
  const std::size_t to = line.find(' ', from);
  return line.substr(from, to == std::string::npos ? std::string::npos : to - from);
}

}  // namespace

TEST_CASE("--version: the 14 lines of CH02 2.5.6 in order", "[cli][version]") {
  const Result r = clitest::run_in_process({"--version"});
  CHECK(r.code == 0);
  CHECK(r.err.empty());
  const std::vector<std::string> lines = clitest::lines_of(r.out);
  REQUIRE(lines.size() == 14);
  CHECK(r.out.back() == '\n');
  CHECK(r.out.find('\r') == std::string::npos);
  const char* const keys[] = {"tool.name", "tool.spec_version", "tool.code.tag", "tool.code.commit", "tool.code.dirty",
                              "build.config", "build.msc_full_ver", "build.windows_sdk", "build.crt_link",
                              "build.compile_options", "plugin_api", "registry.hash", "registry.n_entries",
                              "env.fma3_enable_ret"};
  for (std::size_t i = 0; i < 14; ++i) {
    INFO(lines[i]);
    CHECK(lines[i].rfind(std::string(keys[i]) + "=", 0) == 0);
  }
  CHECK(lines[0] == "tool.name=PHAROS");
  CHECK(lines[1] == "tool.spec_version=" + std::string(sim::build_info::kSpecVersion));
  CHECK(lines[3].size() == std::string("tool.code.commit=").size() + 40);
  CHECK(lines[9] == "build.compile_options=" + std::string(sim::build_info::kCompileOptions));
  CHECK(lines[10] == "plugin_api=" + std::to_string(SIM_PLUGIN_API_MAJOR) + "." + std::to_string(SIM_PLUGIN_API_MINOR));
  CHECK(lines[11] == "registry.hash=" + std::string(clitest::embedded_registry().hash_hex()));
  CHECK(lines[12] == "registry.n_entries=" + std::to_string(sim::core::registry::embedded::registry_entry_count()));
  CHECK(lines[13] == "env.fma3_enable_ret=0");
}

TEST_CASE("--help and --list", "[cli][list]") {
  const Result h = clitest::run_in_process({"--help"});
  CHECK(h.code == 0);
  CHECK(h.out.find("Golden cases are skipped when their fixtures are absent.") != std::string::npos);
  CHECK(h.out.find("This release ships none.") != std::string::npos);
  for (const char* c : {"--run", "--campaign", "--validate", "--model-card <run_dir>", "--verify",
                        "--list", "--version", "--help", "--set", "--seed", "--run-index", "--out", "--threads",
                        "--rerun-aborted", "--verify-done", "--overwrite"}) {
    INFO(c);
    CHECK(h.out.find(c) != std::string::npos);
  }
  // Forms unavailable in this release, including commands outside the v1 grammar (CH02 2.5.3).
  for (const char* c : {"--replay", "--gui-script", "<run_or_campaign_dir>",
                        "--hypotheses", "--margins", "--edf-calibrate", "--report", "--repro-judge", "--campaigns",
                        "--lineage", "--self-test", "--conformance", "exporters", "plugin <alg_id>"}) {
    INFO(c);
    CHECK(h.out.find(c) == std::string::npos);
  }
  const Result p = clitest::run_in_process({"--list", "plugins"});
  CHECK(p.code == 0);
  const std::vector<std::string> plugins = clitest::lines_of(p.out);
  const sim::core::config::RegistrationTable table = sim::app::registration_table();
  REQUIRE(plugins.size() == table.size());
  // One line per registration, in table order (ALG ID byte order, CH02 2.7a.1), each starting with its ALG ID.
  for (std::size_t i = 0; i < table.size(); ++i) {
    CAPTURE(i);
    CHECK(plugins[i].rfind(std::string(table[i]->alg_id) + " api=", 0) == 0);
    if (i > 0) CHECK(table[i - 1]->alg_id < table[i]->alg_id);
  }
  // api is the plug-in's required API of its registration (ALG-EDF-v1: 1.0), validate_of = no (validate_none). The
  // build may host other plug-ins, so ALG-EDF-v1 is found by its ID.
  const auto edf = std::find_if(table.begin(), table.end(),
                                [](const sim::plugin::detail::Registration* r) { return r->alg_id == "ALG-EDF-v1"; });
  REQUIRE(edf != table.end());
  const std::string edf_line = plugins[static_cast<std::size_t>(edf - table.begin())];
  CHECK(edf_line == "ALG-EDF-v1 api=" + std::to_string((*edf)->api.major) + "." + std::to_string((*edf)->api.minor) +
                        " validate_of=no");
  CHECK(edf_line == "ALG-EDF-v1 api=1.0 validate_of=no");
  const Result m = clitest::run_in_process({"--list", "models"});
  CHECK(m.code == 0);
  const std::vector<std::string> models = clitest::lines_of(m.out);
  CHECK(models.size() == clitest::embedded_registry().entries().size());
  CHECK(std::find(models.begin(), models.end(), "MDL-RAD-LOOKCOMB-v1 ACTIVE NCI") != models.end());
  for (std::size_t i = 1; i < models.size(); ++i) CHECK(models[i - 1] < models[i]);
  // 2.5.1: <kind> is models or plugins.
  const Result x = clitest::run_in_process({"--list", "exporters"});
  CHECK(x.code == 2);
  CHECK(x.out.empty());
  CHECK(x.err.rfind("E-CFG CLI_VALUE argv#1 ", 0) == 0);
}

TEST_CASE("--run SCN-BLAIR-T1 in-process: exit codes, OUTPUT_EXISTS, --overwrite, --validate lines, --model-card",
          "[cli][run]") {
  const fs::path out = clitest::fresh_dir("cmd_run");
  const std::string t1 = scenario("scn_blair_t1");
  const std::string out_text = clitest::u8string(out / "runs");   // made by the command (2.5.2 --out)
  const Result r = clitest::run_in_process({"--run", t1, "--out", out_text});
  INFO(r.err);
  REQUIRE(r.code == 0);
  CHECK(r.out.empty());
  const fs::path dir = run_folder(out / "runs", "SCN-BLAIR-T1");
  REQUIRE_FALSE(dir.empty());
  const std::vector<std::string> done = clitest::lines_of(clitest::read_text(dir / "DONE"));
  REQUIRE(done.size() == 3);
  CHECK(done[0] == "status=OK");
  const sim::serial::Value manifest = clitest::read_json(dir / "manifest.json");
  CHECK("result_hash=" + text_of(member(manifest, "results", "result_hash")) == done[1]);
  CHECK(text_of(member(manifest, "run", "mode")) == "RUN");
  CHECK(text_of(member(manifest, "run", "run_index")) == "0");

  // Same folder again: E-CFG OUTPUT_EXISTS, no folder touched, exit code 2; with --overwrite it is replaced.
  const Result again = clitest::run_in_process({"--run", t1, "--out", out_text});
  CHECK(again.code == 2);
  const Result over = clitest::run_in_process({"--run", t1, "--out", out_text, "--overwrite"});
  CHECK(over.code == 0);
  CHECK(clitest::lines_of(clitest::read_text(dir / "DONE"))[1] == done[1]);

  // --validate of the same file: the cell line equals the manifest of the run (2.5.3: bit for bit; r = 0 both).
  // config_hash is H_cfg (CH10 EQ-10-003), the manifest's config.hash_cell (CH12 12.7.1).
  const Result v = clitest::run_in_process({"--validate", t1});
  INFO(v.out);
  CHECK(v.code == 0);
  const std::vector<std::string> lines = clitest::lines_of(v.out);
  REQUIRE(lines.size() >= 2);
  const std::string& cell = lines.front();
  CHECK(cell.rfind("cell=- config_hash=", 0) == 0);
  CHECK(field(cell, "config_hash") == text_of(member(manifest, "config", "hash_cell")));
  const sim::serial::Value* load = member(manifest, "scenario", "load");
  REQUIRE(load != nullptr);
  if (load->is_null()) {
    CHECK(cell.find("load_estimate=- load_max=- load_q10=- load_q50=- load_q90=- n_cov=-") != std::string::npos);
  } else {
    CHECK(field(cell, "load_estimate") == text_of(load->find("mean")));
    CHECK(field(cell, "load_max") == text_of(load->find("max")));
    CHECK(field(cell, "load_q10") == text_of(load->find("q10")));
    CHECK(field(cell, "load_q50") == text_of(load->find("q50")));
    CHECK(field(cell, "load_q90") == text_of(load->find("q90")));
    const sim::serial::Value* n = load->find("n_cov");
    REQUIRE(n != nullptr);
    REQUIRE(n->is_array());
    std::string ncov;
    for (const sim::serial::Value& e : n->as_array()) ncov += (ncov.empty() ? "" : ",") + text_of(&e);
    CHECK(field(cell, "n_cov") == ncov);
  }
  CHECK(lines.back().rfind("summary cells=1 errors=0 warnings=", 0) == 0);
  CHECK(lines.size() == 2 + std::stoul(field(lines.back(), "warnings")));
  for (std::size_t i = 1; i + 1 < lines.size(); ++i) CHECK(lines[i].rfind("W-", 0) == 0);

  // --model-card of the run folder: the card of the run end again (same registry: no W-REGISTRY), plus the .tex.
  const std::string card_before = clitest::read_text(dir / "model_card.md");
  const Result mc = clitest::run_in_process({"--model-card", clitest::u8string(dir)});
  INFO(mc.err);
  CHECK(mc.code == 0);
  CHECK(mc.err.empty());
  CHECK(clitest::read_text(dir / "model_card.md") == card_before);
  CHECK_FALSE(clitest::read_text(dir / "model_card.tex").empty());
  // With another registry the card gets the W-REGISTRY line (CH12 12.9.1).
  const Result mc2 = clitest::run_in_process({"--model-card", clitest::u8string(dir)}, clitest::other_registry());
  CHECK(mc2.code == 0);
  CHECK(mc2.err == "W-REGISTRY registry of this executable differs from the manifest\n");
  CHECK(clitest::read_text(dir / "model_card.md").find("W-REGISTRY") != std::string::npos);
}

TEST_CASE("--run: rejected configuration, missing file, output root that cannot be made", "[cli][run]") {
  const fs::path out = clitest::fresh_dir("cmd_reject");
  // An unknown key (CFG_UNKNOWN_KEY): REJECTED with a folder (DONE, manifest), exit code 2.
  const Result r = clitest::run_in_process(
      {"--run", scenario("scn_blair_t1"), "--out", clitest::u8string(out), "--set", "nosuch.key=1"});
  CHECK(r.code == 2);
  const fs::path dir = run_folder(out, "SCN-BLAIR-T1");
  REQUIRE_FALSE(dir.empty());
  CHECK(clitest::lines_of(clitest::read_text(dir / "DONE"))[0] == "status=REJECTED");
  // A scenario file that does not exist: REJECTED without a folder (PATH), exit code 2.
  const Result missing = clitest::run_in_process({"--run", clitest::u8string(out / "none.toml"), "--out",
                                                  clitest::u8string(out / "second")});
  CHECK(missing.code == 2);
  CHECK(fs::is_empty(out / "second"));
  // --out below a plain file: process-level E-IO, exit code 1.
  { std::ofstream(out / "plain_file") << "x"; }
  const Result root = clitest::run_in_process(
      {"--run", scenario("scn_blair_t1"), "--out", clitest::u8string(out / "plain_file" / "sub")});
  CHECK(root.code == 1);
  CHECK(root.err == "E-IO OUTPUT_ROOT\n");
}

TEST_CASE("--validate: S0 - S2 stop, campaign files, --seed", "[cli][validate]") {
  // A file that does not exist: the S0 message, every value of the cell line is "-".
  const Result v = clitest::run_in_process({"--validate", clitest::u8string(clitest::fresh_dir("val") / "none.toml")});
  CHECK(v.code == 2);
  const std::vector<std::string> lines = clitest::lines_of(v.out);
  REQUIRE(lines.size() >= 3);
  CHECK(lines.front() ==
        "cell=- config_hash=- load_estimate=- load_max=- load_q10=- load_q50=- load_q90=- n_cov=-");
  CHECK(lines[1].rfind("E-CFG ", 0) == 0);
  CHECK(lines.back().rfind("summary cells=1 errors=", 0) == 0);
  CHECK(field(lines.back(), "errors") != "0");
  // --seed changes M: another seed, the same H_cfg (run.master_seed is outside the hash).
  const Result s3 = clitest::run_in_process({"--validate", scenario("scn_blair_t1"), "--seed", "3"});
  const Result s4 = clitest::run_in_process({"--validate", scenario("scn_blair_t1"), "--seed", "4"});
  CHECK(s3.code == 0);
  CHECK(field(clitest::lines_of(s3.out).front(), "config_hash") == field(clitest::lines_of(s4.out).front(), "config_hash"));
  // A campaign file: --seed is CLI_NOT_APPLICABLE once the kind is read.
  const std::string campaign = clitest::u8string(clitest::repo_root() / "campaigns" / "blair96_all.toml");
  const Result c = clitest::run_in_process({"--validate", campaign, "--seed", "3"});
  CHECK(c.code == 2);
  CHECK(c.err.rfind("E-CFG CLI_NOT_APPLICABLE argv#3 ", 0) == 0);
  // Without --seed: the campaign rules, S0 - S2 of the six cells and S3 per cell; one cell line before each cell's
  // messages, in cell order, then the summary line (2.5.3).
  const Result c2 = clitest::run_in_process({"--validate", campaign});
  INFO(c2.out);
  CHECK(c2.code == 0);
  CHECK(c2.err.empty());
  const std::vector<std::string> cl = clitest::lines_of(c2.out);
  REQUIRE_FALSE(cl.empty());
  CHECK(cl.back().rfind("summary cells=6 errors=0 warnings=", 0) == 0);
  std::size_t next_cell = 0, messages = 0;
  for (std::size_t i = 0; i + 1 < cl.size(); ++i) {
    if (cl[i].rfind("cell=", 0) == 0) {
      CHECK(cl[i].rfind("cell=" + std::to_string(next_cell) + " config_hash=", 0) == 0);
      CHECK(field(cl[i], "config_hash").size() == 64);
      CHECK(field(cl[i], "load_estimate") != "-");   // the EDF table of the base: a load is estimated
      ++next_cell;
    } else {
      CHECK(next_cell > 0);   // every message follows the line of its cell
      CHECK(cl[i].rfind("W-", 0) == 0);
      ++messages;
    }
  }
  CHECK(next_cell == 6);
  CHECK(field(cl.back(), "warnings") == std::to_string(messages));
}

TEST_CASE("--campaign: the campaign folder of CH12 12.10.1; --validate of the file matches the cells' first runs",
          "[cli][campaign]") {
  const fs::path dir = clitest::fresh_dir("cmd_campaign");
  const std::string file = clitest::write_two_arm_campaign(dir);
  const std::string out = clitest::u8string(dir / "out");   // made by the command (2.5.2 --out)
  const Result r = clitest::run_in_process({"--campaign", file, "--out", out, "--threads", "3"});
  INFO(r.err);
  REQUIRE(r.code == 0);
  CHECK(r.out.empty());
  const fs::path camp = dir / "out" / "CLI-TWO-ARMS";
  for (const char* f : {"campaign_manifest.json", "batch_runs.csv", "batch_cells.csv", "batch_pairs.csv",
                        "batch_capacity.csv", "batch_timeseries.csv"}) {
    INFO(f);
    CHECK(fs::is_regular_file(camp / f));
  }
  // batch_cells.csv: 22 columns ending search_share_low; batch_pairs.csv: 18 columns ending comparable, one row per
  // metric of the declaration for the one cell pair (EDF-WMDD against EDF).
  const std::vector<std::string> cells = clitest::lines_of(clitest::read_text(camp / "batch_cells.csv"));
  REQUIRE(cells.size() > 2);
  CHECK(cells[0].substr(cells[0].rfind(',') + 1) == "search_share_low");
  CHECK(std::count(cells[0].begin(), cells[0].end(), ',') == 21);
  const std::vector<std::string> pairs = clitest::lines_of(clitest::read_text(camp / "batch_pairs.csv"));
  REQUIRE(pairs.size() == 1 + 4);
  CHECK(pairs[0].substr(pairs[0].rfind(',') + 1) == "comparable");
  CHECK(std::count(pairs[0].begin(), pairs[0].end(), ',') == 17);
  for (std::size_t i = 1; i < pairs.size(); ++i) CHECK(pairs[i].rfind("H-CLI-1,1,0,", 0) == 0);
  const sim::serial::Value manifest = clitest::read_json(camp / "campaign_manifest.json");
  CHECK(text_of(member(manifest, "env", "threads")) == "3");
  CHECK(text_of(member(manifest, "counts", "OK")) == "20");
  // Every run manifest records the campaign's worker count (CH12 12.7.1 env.threads).
  for (const char* c : {"c00000", "c00001"}) {
    for (int k = 0; k < 10; ++k) {
      const fs::path run = camp / c / ("r0000" + std::to_string(k));
      INFO(clitest::u8string(run));
      CHECK(text_of(member(clitest::read_json(run / "manifest.json"), "env", "threads")) == "3");
    }
  }

  // --validate of the same file: one line per cell, whose config_hash and load fields equal config.hash_cell and
  // scenario.load of the cell's run r0 = 0 (2.5.3).
  const Result v = clitest::run_in_process({"--validate", file});
  INFO(v.out);
  CHECK(v.code == 0);
  const std::vector<std::string> lines = clitest::lines_of(v.out);
  REQUIRE_FALSE(lines.empty());
  CHECK(lines.back().rfind("summary cells=2 errors=0 warnings=", 0) == 0);
  std::vector<std::string> cell_lines;
  for (const std::string& l : lines)
    if (l.rfind("cell=", 0) == 0) cell_lines.push_back(l);
  REQUIRE(cell_lines.size() == 2);
  for (std::size_t c = 0; c < 2; ++c) {
    const std::string& line = cell_lines[c];
    INFO(line);
    CHECK(line.rfind("cell=" + std::to_string(c) + " ", 0) == 0);
    const sim::serial::Value m = clitest::read_json(camp / ("c0000" + std::to_string(c)) / "r00000" / "manifest.json");
    CHECK(field(line, "config_hash") == text_of(member(m, "config", "hash_cell")));
    const sim::serial::Value* load = member(m, "scenario", "load");
    REQUIRE(load != nullptr);
    REQUIRE(load->is_object());
    CHECK(field(line, "load_estimate") == text_of(load->find("mean")));
    CHECK(field(line, "load_max") == text_of(load->find("max")));
    CHECK(field(line, "load_q10") == text_of(load->find("q10")));
    CHECK(field(line, "load_q50") == text_of(load->find("q50")));
    CHECK(field(line, "load_q90") == text_of(load->find("q90")));
    std::string ncov;
    for (const sim::serial::Value& e : load->find("n_cov")->as_array()) ncov += (ncov.empty() ? "" : ",") + text_of(&e);
    CHECK(field(line, "n_cov") == ncov);
  }
  // Cells that fail S0 - S2 (an unknown key in every cell): the campaign starts no run (exit code 2), --validate prints
  // their lines with "-".
  const Result bad = clitest::run_in_process({"--campaign", file, "--out", clitest::u8string(dir / "bad"), "--set",
                                              "nosuch.key=1"});
  CHECK(bad.code == 2);
  CHECK_FALSE(fs::exists(dir / "bad" / "CLI-TWO-ARMS"));
  const Result vbad = clitest::run_in_process({"--validate", file, "--set", "nosuch.key=1"});
  CHECK(vbad.code == 2);
  const std::vector<std::string> bl = clitest::lines_of(vbad.out);
  REQUIRE(bl.size() >= 3);
  CHECK(bl.front() == "cell=0 config_hash=- load_estimate=- load_max=- load_q10=- load_q50=- load_q90=- n_cov=-");
  CHECK(bl.back().rfind("summary cells=2 errors=", 0) == 0);
  CHECK(field(bl.back(), "errors") != "0");
}

namespace {

// A GUI_MAIN stand-in that records what the main procedure hands over (CH02 Algorithm 2.4 "if cmd is none").
const sim::app::cli::Process* g_gui_process = nullptr;
int g_gui_calls = 0;
int recording_gui(const sim::app::cli::Process& p) {
  g_gui_process = &p;
  ++g_gui_calls;
  return 0;
}

}  // namespace

TEST_CASE("GUI mode: no argument hands the whole process context to GUI_MAIN (CH02 Algorithm 2.4)", "[cli][gui]") {
  // The window on the engine (src/app/main.cpp, app::gui_engine_setup) needs the schema, the plug-in table, the
  // deployment root and the executable constants besides the registry; GUI_MAIN gets the Process itself.
  clitest::StringOutput io;
  const fs::path root = clitest::deploy_root();
  const std::string sha(64, 'b');
  const sim::app::cli::Process p{clitest::embedded_registry(),
                                 clitest::schema(),
                                 sim::app::registration_table(),
                                 root,
                                 std::string(sim::build_info::kSpecVersion),
                                 sha,
                                 0,
                                 nullptr,
                                 &recording_gui,
                                 io};
  g_gui_process = nullptr;
  g_gui_calls = 0;
  CHECK(sim::app::cli::run_arguments(std::vector<std::string>{}, p) == 0);
  CHECK(g_gui_calls == 1);
  CHECK(g_gui_process == &p);
  CHECK(io.out_text().empty());
  CHECK(io.err_text().empty());
  // A command is still a command when the GUI is built.
  CHECK(sim::app::cli::run_arguments(std::vector<std::string>{"--version"}, p) == 0);
  CHECK(g_gui_calls == 1);
  // The main procedure's root is the parent of the executable's bin/ folder (CH10 10.1.2): for this build's
  // pharos.exe that is the build folder, staged by sim_stage (CH02 2.10.2), not the tree.
  CHECK(fs::equivalent(sim::platform::deploy_root_of(clitest::pharos_exe()), root));
}

TEST_CASE("--model-card input errors, GUI mode without a GUI, commands not built", "[cli][notbuilt]") {
  const fs::path empty = clitest::fresh_dir("card_empty");
  const Result mc = clitest::run_in_process({"--model-card", clitest::u8string(empty)});
  CHECK(mc.code == 2);
  CHECK(mc.err.rfind("E-CFG MODELCARD_INPUT argv#1 ", 0) == 0);
  { std::ofstream(empty / "campaign_manifest.json") << "{}"; }
  const Result camp = clitest::run_in_process({"--model-card", clitest::u8string(empty)});
  CHECK(camp.code == 2);
  CHECK(camp.err.rfind("E-CFG CLI_NOT_BUILT ", 0) == 0);

  const Result gui = clitest::run_in_process({});
  CHECK(gui.code == 2);
  CHECK(gui.err == "E-CFG CLI_NO_GUI argv#0 - = -: GUI not built\n");

  const fs::path out = clitest::fresh_dir("not_built");
  const std::string o = clitest::u8string(out / "o");
  for (const std::vector<std::string>& args : std::vector<std::vector<std::string>>{
           {"--replay", "r"},
           {"--gui-script", "g.toml"}}) {
    INFO(args.front());
    const Result r = clitest::run_in_process(args);
    CHECK(r.code == 2);
    CHECK(r.err.rfind("E-CFG CLI_NOT_BUILT argv#1 - = -: ", 0) == 0);
    CHECK(r.out.empty());
  }
  CHECK_FALSE(fs::exists(out / "o"));
}

namespace {

// This user-supplied L2 extension uses its README anchor EXT:offset in the adr and variant source fields of
// ALG-EXT-OFFSET-v1 (CH02 2.8.1). Equal dispatch keys preserve the host's NP-EDF order.
class SameKeyPolicy final : public sim::plugin::IPlugin, public sim::plugin::IDispatchPolicy {
 public:
  static constexpr sim::plugin::ApiVersion kApiRequired{1, 0};
  static sim::plugin::MayChangeMask requires_may_change_of(const sim::plugin::ParamSet&) { return 0; }
  const sim::plugin::PluginMeta& meta() const override { return meta_; }
  void init(sim::plugin::InitContext& ctx, const sim::plugin::ParamSet&) override {
    variant_ = std::string(ctx.alg_variant());
    meta_.variant = variant_;
  }
  sim::plugin::IDispatchPolicy* l2() override { return this; }
  sim::plugin::DispatchKey key(const sim::plugin::ReadContext&, const sim::plugin::JobView&, sim::Time) const override {
    return sim::plugin::DispatchKey{0.0, 0.0};
  }

 private:
  std::string variant_;
  sim::plugin::PluginMeta meta_{
      .alg_id = "ALG-EXT-OFFSET-v1",
      .variant = "STANDARD",
      .short_name = "OFFSET",
      .layers = static_cast<sim::plugin::LayerMask>(sim::plugin::Layer::L2),
      .api_required = kApiRequired,
      .l2_mode = sim::plugin::L2Mode::KEY,
      .requires_may_change = 0,
      .decision_kinds = {},
      .counters = {},
      .params = {},
      .citations = {},
      .uses_rng = false,
      .reads_class_meta = false,
      .admission_release_rule = "",
  };
};

std::unique_ptr<sim::plugin::IPlugin> make_same_key() { return std::make_unique<SameKeyPolicy>(); }

const sim::plugin::detail::Registration kSameKey{"ALG-EXT-OFFSET-v1",
                                                 SameKeyPolicy::kApiRequired,
                                                 &make_same_key,
                                                 &SameKeyPolicy::requires_may_change_of,
                                                 &sim::plugin::detail::validate_none};

// This fixture holds an extension entry for registry/alg.toml (CH02 2.7a.5) in J form (CH10 EQ-10-002).
constexpr std::string_view kSameKeyEntry = R"json({
  "id": "ALG-EXT-OFFSET-v1", "version": "1", "title": "One key for every job (test policy)", "area": "ALG",
  "role": "CONTROL", "result_impact": "RESULT", "status": "ACTIVE", "basis": "DESIGN", "deviation": [],
  "adr": ["EXT:offset"], "default_variant": "STANDARD", "used_if": "plugin ALG-EXT-OFFSET-v1", "layers": ["L2"],
  "chapter": "EXT", "domain": "every key is finite", "numeric": ["NONE"], "rng": [],
  "validation": {"tv": [], "tst": []}, "approx": "none", "code": ["src/plugins/ext_offset/ext_offset.cpp"],
  "equations": [], "citations": [],
  "variant": [{"name": "STANDARD", "source": "EXT:offset", "tag": "A", "implemented": true, "class": "STANDARD"}]
})json";

// The embedded registry with kSameKeyEntry appended to registry/alg.toml: the registry of a user's copy.
const sim::core::registry::Registry& registry_with_extension() {
  static const sim::core::registry::Registry r = [] {
    const auto bytes = sim::core::registry::embedded::registry_jcs();
    auto parsed = sim::serial::parse_json(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    REQUIRE(parsed.ok);
    auto entry = sim::serial::parse_json(kSameKeyEntry);
    REQUIRE(entry.ok);
    sim::serial::Value* alg = parsed.value.find("registry/alg.toml");
    REQUIRE(alg != nullptr);
    REQUIRE(alg->find("entry") != nullptr);
    alg->find("entry")->push_back(std::move(entry.value));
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

// A named pipe that hands the same bytes to every client that opens it and counts the opens: how often a command
// reads one input file, seen from outside the command.
class CountingPipe {
 public:
  CountingPipe(std::wstring name, std::string bytes) : name_(std::move(name)), bytes_(std::move(bytes)) {
    listening_ = make_instance();
    REQUIRE(listening_ != INVALID_HANDLE_VALUE);
    server_ = std::thread([this] { serve(); });
  }
  ~CountingPipe() {
    stop_ = true;
    for (int attempt = 0; attempt < 100; ++attempt) {   // wake the server, which waits for a client
      const HANDLE h = CreateFileW(name_.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
      if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        break;
      }
      WaitNamedPipeW(name_.c_str(), 100);
    }
    server_.join();
  }
  CountingPipe(const CountingPipe&) = delete;
  CountingPipe& operator=(const CountingPipe&) = delete;

  int opens() const noexcept { return opens_.load(); }

 private:
  HANDLE make_instance() const {
    return CreateNamedPipeW(name_.c_str(), PIPE_ACCESS_OUTBOUND, PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                            PIPE_UNLIMITED_INSTANCES, 65536, 65536, 0, nullptr);
  }
  void serve() {
    for (;;) {
      const HANDLE h = listening_;
      const bool connected = ConnectNamedPipe(h, nullptr) != 0 || GetLastError() == ERROR_PIPE_CONNECTED;
      if (stop_ || !connected) {
        CloseHandle(h);
        return;
      }
      listening_ = make_instance();   // the next client finds an instance while this one is served
      ++opens_;
      DWORD written = 0;
      WriteFile(h, bytes_.data(), static_cast<DWORD>(bytes_.size()), &written, nullptr);
      FlushFileBuffers(h);   // returns when the client has read every byte; closing then gives it end of file
      CloseHandle(h);
      if (listening_ == INVALID_HANDLE_VALUE) return;
    }
  }

  std::wstring name_;
  std::string bytes_;
  HANDLE listening_ = INVALID_HANDLE_VALUE;
  std::atomic<bool> stop_{false};
  std::atomic<int> opens_{0};
  std::thread server_;
};

}  // namespace

TEST_CASE("CH02 2.8.1, CH12 12.7.6: a run with an extension entry whose adr is EXT:<label> ends OK", "[cli][run][ext]") {
  const fs::path out = clitest::fresh_dir("cmd_ext_entry");
  // The build's plug-ins and the test policy, in ALG ID byte order (CH02 2.7a.1).
  const sim::core::config::RegistrationTable build = sim::app::registration_table();
  std::vector<const sim::plugin::detail::Registration*> table(build.begin(), build.end());
  table.push_back(&kSameKey);
  std::sort(table.begin(), table.end(), [](const auto* a, const auto* b) { return a->alg_id < b->alg_id; });
  const sim::core::registry::Registry& reg = registry_with_extension();
  const std::string scn = scenario("scn_arc_single");
  const Result ext = clitest::run_in_process({"--run", scn, "--out", clitest::u8string(out / "ext"), "--set",
                                              "policy.plugins=[\"ALG-EDF-v1\", \"ALG-EXT-OFFSET-v1\"]"},
                                             reg, table);
  INFO(ext.err);
  CHECK(ext.code == 0);
  const fs::path dir = run_folder(out / "ext", "SCN-ARC-SINGLE");
  REQUIRE_FALSE(dir.empty());
  const std::vector<std::string> done = clitest::lines_of(clitest::read_text(dir / "DONE"));
  REQUIRE(done.size() == 3);
  CHECK(done[0] == "status=OK");
  const sim::serial::Value manifest = clitest::read_json(dir / "manifest.json");
  CHECK(text_of(member(manifest, "run", "status")) == "OK");
  CHECK(text_of(member(manifest, "run", "stop")) == "-");
  CHECK(text_of(member(manifest, "run", "policy_name")) == "EDF+OFFSET");
  // models[] holds the extension entry with its adr; the manifest passes the schema of 12.7.6.
  const sim::serial::Value* models = manifest.find("models");
  REQUIRE(models != nullptr);
  REQUIRE(models->is_array());
  const sim::serial::Value* entry = nullptr;
  for (const sim::serial::Value& m : models->as_array())
    if (text_of(m.find("id")) == "ALG-EXT-OFFSET-v1") entry = &m;
  REQUIRE(entry != nullptr);
  const sim::serial::Value* adr = entry->find("adr");
  REQUIRE(adr != nullptr);
  REQUIRE(adr->is_array());
  REQUIRE(adr->as_array().size() == 1);
  CHECK(text_of(&adr->as_array()[0]) == "EXT:offset");
  std::string schema_error;
  const std::optional<sim::serial::JsonSchema> schema =
      sim::log::load_embedded_schema(sim::log::kManifestSchemaPath, &schema_error);
  INFO(schema_error);
  REQUIRE(schema.has_value());
  const sim::serial::SchemaResult valid = schema->validate(manifest);
  INFO(valid.failure.instance_path);
  CHECK(valid.ok);
  // Equal dispatch keys give the same result hash as ALG-EDF-v1 alone.
  const Result edf = clitest::run_in_process({"--run", scn, "--out", clitest::u8string(out / "edf")}, reg, table);
  INFO(edf.err);
  REQUIRE(edf.code == 0);
  const sim::serial::Value alone = clitest::read_json(run_folder(out / "edf", "SCN-ARC-SINGLE") / "manifest.json");
  CHECK(text_of(member(alone, "run", "policy_name")) == "EDF");
  CHECK(text_of(member(manifest, "results", "result_hash")) == text_of(member(alone, "results", "result_hash")));
}

TEST_CASE("--validate of a scenario file reads each input file once (CH12 12.7.1, CH10 10.5.4)", "[cli][validate]") {
  // The scenario bytes behind a pipe that counts the opens: the file kind is read first (2.5.3), then one snapshot
  // serves stages S0 - S2 and the base tables of the S3 load estimate, as in a single run.
  const std::string bytes = clitest::read_text(clitest::repo_root() / "scenarios" / "scn_arc_single.toml");
  REQUIRE_FALSE(bytes.empty());
  const std::string name = "pharos_validate_" + std::to_string(GetCurrentProcessId()) + ".toml";
  Result piped;
  int opens = 0;
  {
    CountingPipe pipe(L"\\\\.\\pipe\\" + clitest::wide(name), bytes);
    piped = clitest::run_in_process({"--validate", "\\\\.\\pipe\\" + name});
    opens = pipe.opens();
  }
  INFO(piped.out << piped.err);
  CHECK(piped.code == 0);
  CHECK(opens == 2);
  // The same lines as for a plain file of the same name and bytes.
  const fs::path dir = clitest::fresh_dir("validate_once");
  { std::ofstream(dir / clitest::u8path(name), std::ios::binary) << bytes; }
  const Result plain = clitest::run_in_process({"--validate", clitest::u8string(dir / clitest::u8path(name))});
  CHECK(plain.code == 0);
  CHECK(piped.out == plain.out);
  const std::vector<std::string> lines = clitest::lines_of(piped.out);
  REQUIRE_FALSE(lines.empty());
  CHECK(field(lines.front(), "config_hash").size() == 64);
  CHECK(field(lines.front(), "load_estimate") != "-");   // the base tables were read
}
