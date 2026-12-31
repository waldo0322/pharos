// SPDX-License-Identifier: MIT
// The commands of CH02 2.5.1 in-process (run_arguments with captured output): --version (2.5.6), --help, --list,
// --run (exit codes, OUTPUT_EXISTS, --overwrite, a rejected configuration, an output root that cannot be made, the
// plug-in of an extension entry), --validate (the cell, message and summary lines of 2.5.3 against the manifest of the
// same scenario or of the campaign cells' first runs; one read of each input file), both on targets that stage S3
// refuses, --campaign (the campaign folder of CH12 12.10.1), --model-card and its output lock, GUI mode with and without
// a GUI entry, and the commands that are not built yet.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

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
#include "core/utf8_path.hpp"
#include "generated/build_info.hpp"
#include "log/manifest.hpp"
#include "log/run_folder.hpp"
#include "unit/cli/cli_test_util.hpp"
#include "world/scenario/resolver.hpp"

namespace {

namespace fs = std::filesystem;
using clitest::Result;

std::string scenario(std::string_view name) {
  return clitest::u8string(clitest::repo_root() / "scenarios" / sim::core::path_from_utf8(std::string(name) + ".toml"));
}

// The only run folder below <out>/<scenario id>/ (CH12 12.1.1).
fs::path run_folder(const fs::path& out, std::string_view scenario_id) {
  fs::path found;
  for (const auto& e : fs::directory_iterator(out / sim::core::path_from_utf8(scenario_id)))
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

TEST_CASE("--run protects results left by an interrupted overwrite", "[cli][run]") {
  const fs::path out = clitest::fresh_dir("cmd_restore");
  const fs::path dir = out / "SCN-BLAIR-T1" / "s1996-r00000";
  const fs::path trash = fs::path(dir) += ".trash";
  const fs::path tmp = fs::path(dir) += ".tmp";
  fs::create_directories(trash);
  std::ofstream(trash / "old.txt") << "old";
  std::ofstream(trash / "DONE") << "old";
  const auto run = [&](bool overwrite) {
    std::vector<std::string> args{"--run", scenario("scn_blair_t1"), "--out", clitest::u8string(out)};
    if (overwrite) args.push_back("--overwrite");
    return clitest::run_in_process(args);
  };

  SECTION("a lone .trash is restored before the overwrite check") {
    CHECK(run(false).code == 2);
    CHECK(clitest::read_text(dir / "old.txt") == "old");
    CHECK_FALSE(fs::exists(trash));
    CHECK(run(false).code == 2);
    fs::rename(dir, trash);
    CHECK(run(true).code == 0);
    CHECK(fs::exists(dir / "DONE"));
    CHECK_FALSE(fs::exists(dir / "old.txt"));
    CHECK_FALSE(fs::exists(trash));
  }
  SECTION("a blocked restoration leaves the working folder intact") {
    fs::create_directory(tmp);
    std::ofstream(tmp / "DONE") << "new";
    std::ifstream held(trash / "old.txt");
    REQUIRE(held.is_open());
    for (bool overwrite : {false, true}) {
      const Result r = run(overwrite);
      CHECK(r.code == 3);
      CHECK(r.err.find("s1996-r00000.trash") != std::string::npos);
      CHECK(r.err.find("s1996-r00000.tmp") != std::string::npos);
      CHECK_FALSE(fs::exists(dir));
      CHECK(clitest::read_text(trash / "old.txt") == "old");
      CHECK(clitest::read_text(tmp / "DONE") == "new");
    }
    fs::remove_all(tmp);
    CHECK(run(false).err.find(".tmp") == std::string::npos);
  }
  SECTION("a .trash without DONE is the rest of a deletion") {
    fs::remove(trash / "DONE");
    fs::create_directory(tmp);
    std::ofstream(tmp / "DONE") << "new";
    const bool finished = GENERATE(false, true);
    if (finished) fs::create_directory(dir);
    CHECK(run(finished).code == 0);
    CHECK(fs::exists(dir / "manifest.json"));
    CHECK_FALSE(fs::exists(dir / "old.txt"));
    CHECK_FALSE(fs::exists(trash));
    CHECK_FALSE(fs::exists(tmp));
  }
  SECTION("the destination reappeared before publication") {
    fs::create_directory(tmp);
    std::ofstream(tmp / "DONE") << "new";
    fs::create_directory(dir);
    std::ofstream(dir / "other.txt") << "other";
    const Result r = run(true);
    CHECK(r.code == 3);
    CHECK(r.err.find("s1996-r00000,") != std::string::npos);
    CHECK(r.err.find("Move or delete the folders you do not need") != std::string::npos);
    CHECK(r.err.find("s1996-r00000.trash") != std::string::npos);
    CHECK(r.err.find("s1996-r00000.tmp") != std::string::npos);
    CHECK(clitest::read_text(dir / "other.txt") == "other");
    CHECK(clitest::read_text(trash / "old.txt") == "old");
    CHECK(clitest::read_text(tmp / "DONE") == "new");
  }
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
  CHECK(cell.ends_with(" exploratory=-"));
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

TEST_CASE("--validate retains findings and continues after a scenario stage throws", "[cli][validate]") {
  namespace cfg = sim::core::config;
  struct Stage final : sim::world::IScenarioResolver {
    mutable int calls = 0;

    sim::world::ResolvedScenario resolve(const cfg::ResolvedConfig& c, std::int64_t seed, std::uint32_t index,
                                         cfg::ValidationLog& log, const std::atomic<bool>* cancel) const override {
      ++calls;
      log.warning(cfg::Stage::kS3, "SCN_HIGHLOAD", cfg::Source::registry(), "-", "-",
                  "Finding from cell " + std::to_string(calls));
      if (calls == 1) sim::core::abort_run(sim::core::ErrorClass::NUM, -1, "NONFINITE", "invalid target");
      sim::world::scenario::ScenarioResolverOptions options;
      options.schema = &clitest::schema();
      return sim::world::scenario::ScenarioResolver(options).resolve(c, seed, index, log, cancel);
    }
  } stage;
  clitest::StringOutput io;
  const sim::app::cli::Process p{clitest::embedded_registry(), clitest::schema(), sim::app::registration_table(),
                                clitest::deploy_root(), std::string(sim::build_info::kSpecVersion),
                                std::string(64, 'b'), 0, nullptr, nullptr, io, &stage};
  std::string file;
  int cells = 0;
  SECTION("single scenario") {
    file = scenario("scn_blair_t1");
    cells = 1;
  }
  SECTION("two campaign cells") {
    file = clitest::write_two_arm_campaign(clitest::fresh_dir("throw_s3"));
    cells = 2;
  }
  CHECK(sim::app::cli::run_arguments(std::vector<std::string>{"--validate", file}, p) == 2);
  INFO(io.out_text());
  CHECK(io.err_text().empty());
  CHECK(stage.calls == cells);
  const auto lines = clitest::lines_of(io.out_text());
  REQUIRE_FALSE(lines.empty());
  CHECK(lines.front().starts_with(cells == 1 ? "cell=- " : "cell=0 "));
  CHECK(field(lines.front(), "load_estimate") == "-");
  CHECK(io.out_text().find("E-CFG NONFINITE ") != std::string::npos);
  CHECK(io.out_text().find(".toml:1:1 - = -: The scenario check stopped: E-NUM NONFINITE: invalid target") !=
        std::string::npos);
  CHECK(io.out_text().find("Finding from cell 1") != std::string::npos);
  if (cells == 2) {
    const auto next = std::find_if(lines.begin(), lines.end(), [](const auto& line) { return line.starts_with("cell=1 "); });
    REQUIRE(next != lines.end());
    CHECK(field(*next, "load_estimate") != "-");
    CHECK(io.out_text().find("Finding from cell 2") != std::string::npos);
  }
  CHECK(lines.back().starts_with("summary cells=" + std::to_string(cells) + " errors=1 warnings="));
}

TEST_CASE("--validate and --run of a target that stage S3 refuses: one E-CFG line, exit code 2, REJECTED",
          "[cli][validate][run]") {
  const fs::path out = clitest::fresh_dir("cmd_s3_target");
  std::string base = clitest::read_text(sim::core::path_from_utf8(scenario("scn_arc_single")));
  REQUIRE(base.find("[[target]]") != std::string::npos);
  base.resize(base.find("[[target]]"));
  base += "[[target]]\nname = \"t1\"\nkind = \"AIRCRAFT-SEGMENTS\"\nrcs_mean_m2 = 1.0\ncue_range_rule = \"DECLARED\"\n"
          "cue_range_m = 200_000.0\nsegments.x0_m = 0.0\nsegments.y0_m = 60_000.0\nsegments.alt_m = 3000.0\n"
          "segments.speed_mps = 250.0\nsegments.course_deg = 90.0\n";
  struct Row {
    const char* name;
    const char* line;   // added to the target
    const char* error;  // the start of the only error line
  };
  const Row rows[] = {
      {"order", "segments.a_h = [[0, 0.0], [10_000_000, 10.0], [5_000_000, 0.0]]",
       "E-CFG SCN_MACRO target[t1]#0@0 target[t1] = -: segments.a_h: breakpoint times must be nonnegative and strictly "
       "increasing "},
      {"negative_time",
       "segments.macros = [ { type = \"TURN\", t_on_us = -5, t_off_us = 9_000_000, dir = \"LEFT\", n_g = 3.0 } ]",
       "E-CFG SCN_MACRO target[t1]#0@0 target[t1] = -: segments.macros: TURN t_on_us = -5 is negative "},
      {"magnitude",
       "segments.macros = [ { type = \"TURN\", t_on_us = 0, t_off_us = 9_000_000, dir = \"LEFT\", a_pl_mps2 = -30.0 "
       "} ]",
       "E-CFG SCN_MACRO target[t1]#0@0 target[t1] = -: segments.macros[0]: a_pl_mps2 = -30 is not positive"},
      {"overflow", "segments.a_h = [[0, 1e308]]", "E-CFG SCN_AIRCRAFT_DOMAIN target[t1]#0@"},
  };
  for (const Row& row : rows) {
    INFO(row.name);
    const std::string file = clitest::u8string(out / (std::string(row.name) + ".toml"));
    { std::ofstream(sim::core::path_from_utf8(file), std::ios::binary) << base << row.line << "\n"; }
    const Result v = clitest::run_in_process({"--validate", file});
    INFO(v.out);
    CHECK(v.code == 2);
    CHECK(v.err.empty());
    const auto lines = clitest::lines_of(v.out);
    REQUIRE_FALSE(lines.empty());
    CHECK(lines.front().ends_with(" exploratory=-"));
    std::vector<std::string> errors;
    for (const std::string& l : lines)
      if (l.rfind("E-", 0) == 0) errors.push_back(l);
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].rfind(row.error, 0) == 0);
    CHECK(field(lines.back(), "errors") == "1");

    const Result r = clitest::run_in_process({"--run", file, "--out", clitest::u8string(out / row.name)});
    INFO(r.err);
    CHECK(r.code == 2);
    const fs::path dir = run_folder(out / row.name, "SCN-ARC-SINGLE");
    REQUIRE_FALSE(dir.empty());
    CHECK(clitest::lines_of(clitest::read_text(dir / "DONE")).at(0) == "status=REJECTED");
    const sim::serial::Value manifest = clitest::read_json(dir / "manifest.json");
    CHECK(text_of(member(manifest, "results", "result_hash")) == "-");
  }
}

TEST_CASE("--validate reports the exploratory reasons of the run manifest", "[cli][validate]") {
  const auto dir = clitest::fresh_dir("cmd_exploratory");
  std::vector<std::string> args{scenario("scn_arc_single")};
  std::string expected;
  SECTION("reference setting") {
    args.insert(args.end(), {"--set", "radar_control.pfa_lin=1e-5"});
    expected = "REFERENCE_CHANGED";
  }
  SECTION("unknown keys allowed") {
    args.push_back("--allow-unknown-keys");
    expected = "UNKNOWN_KEYS_ALLOWED";
  }
  SECTION("several reasons without a base load estimate") {
    std::string base = clitest::read_text(sim::core::path_from_utf8(args.front()));
    const auto start = base.find("[alg.edf.aircraft]");
    REQUIRE(start != std::string::npos);
    base.erase(start, base.find("[[target]]") - start);
    std::ofstream(dir / "no_table.toml", std::ios::binary) << base;
    args = {clitest::u8string(dir / "no_table.toml"), "--allow-unknown-keys", "--set", "radar_control.pfa_lin=1e-5",
            "--set", "alg.edf.aircraft.band_edges_m=[0.0]", "--set", "alg.edf.aircraft.period_us=[1000000]",
            "--set", "alg.edf.aircraft.k=[2]"};
    expected = "UNKNOWN_KEYS_ALLOWED,REFERENCE_CHANGED";
  }
  args.insert(args.begin(), "--validate");
  const Result validation = clitest::run_in_process(args);
  INFO(validation.out);
  REQUIRE(validation.code == 0);
  const auto lines = clitest::lines_of(validation.out);
  REQUIRE_FALSE(lines.empty());
  if (args[1] == clitest::u8string(dir / "no_table.toml")) CHECK(field(lines.front(), "load_estimate") == "-");
  CHECK(lines.front().ends_with(" exploratory=" + expected));
  args.front() = "--run";
  args.insert(args.end(), {"--out", clitest::u8string(dir)});
  const Result run = clitest::run_in_process(args);
  INFO(run.err);
  REQUIRE(run.code == 0);
  const auto manifest = clitest::read_json(run_folder(dir, "SCN-ARC-SINGLE") / "manifest.json");
  const auto* reasons = member(manifest, "flags", "exploratory_reasons");
  REQUIRE(reasons != nullptr);
  REQUIRE(reasons->is_array());
  std::string joined;
  for (const auto& reason : reasons->as_array()) joined += (joined.empty() ? "" : ",") + reason.as_string();
  CHECK(field(lines.front(), "exploratory") == joined);
}

TEST_CASE("--validate: S0 - S2 stop, campaign files, --seed", "[cli][validate]") {
  // A file that does not exist: the S0 message, every value of the cell line is "-".
  const Result v = clitest::run_in_process({"--validate", clitest::u8string(clitest::fresh_dir("val") / "none.toml")});
  CHECK(v.code == 2);
  const std::vector<std::string> lines = clitest::lines_of(v.out);
  REQUIRE(lines.size() >= 3);
  CHECK(lines.front() ==
        "cell=- config_hash=- load_estimate=- load_max=- load_q10=- load_q50=- load_q90=- n_cov=- exploratory=-");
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
  CHECK(bl.front() ==
        "cell=0 config_hash=- load_estimate=- load_max=- load_q10=- load_q50=- load_q90=- n_cov=- exploratory=-");
  CHECK(bl.back().rfind("summary cells=2 errors=", 0) == 0);
  CHECK(field(bl.back(), "errors") != "0");
}

TEST_CASE("--campaign on a FULL base keeps the source hash only without assignments", "[cli][campaign]") {
  const fs::path dir = clitest::fresh_dir("cmd_full");
  const auto first = clitest::run_in_process({"--run", scenario("scn_arc_single"), "--out", clitest::u8string(dir),
                                              "--set", "evaluation.stat.runs_look_metric=10"});
  INFO(first.err);
  REQUIRE(first.code == 0);
  const fs::path source = run_folder(dir, "SCN-ARC-SINGLE");
  REQUIRE_FALSE(source.empty());
  const auto base = clitest::read_json(source / "manifest.json");
  const auto original = text_of(member(base, "config", "hash_cell"));
  const auto file = source / "arms.toml";
  std::ofstream(file, std::ios::binary) << R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "CLI-FULL"
base = "scenario.resolved.toml"
master_seed = 1234
cell_kind = "LOOK"

[[arm]]
name = "base"
[[arm]]
name = "changed"
set = [{key = "radar_control.pfa_lin", value = 1e-5}]
)";
  const auto check = clitest::run_in_process({"--validate", clitest::u8string(file)});
  INFO(check.out);
  REQUIRE(check.code == 0);
  std::vector<std::string> lines;
  for (const auto& line : clitest::lines_of(check.out))
    if (line.starts_with("cell=")) lines.push_back(line);
  REQUIRE(lines.size() == 2);
  CHECK(lines[0].ends_with(" exploratory=-"));
  CHECK(lines[1].ends_with(" exploratory=REFERENCE_CHANGED"));
  const auto run = clitest::run_in_process({"--campaign", clitest::u8string(file), "--out", clitest::u8string(dir)});
  INFO(run.err);
  REQUIRE(run.code == 0);
  for (std::size_t cell = 0; cell < lines.size(); ++cell) {
    const auto folder = dir / "CLI-FULL" / ("c0000" + std::to_string(cell)) / "r00000";
    const auto manifest = clitest::read_json(folder / "manifest.json");
    const auto hash = text_of(member(manifest, "config", "hash_cell"));
    CHECK(hash == field(lines[cell], "config_hash"));
    CHECK(hash != original);
    const auto text = clitest::read_text(folder / "scenario.resolved.toml");
    CHECK(text.find("\nresolved_from = \"" + (cell == 0 ? original : hash) + "\"\n") != std::string::npos);
  }
  std::ofstream(file, std::ios::app | std::ios::binary)
      << "\n[[exclude]]\nmatch = [{key = \"arm\", value = \"changed\"}]\n";
  const auto skip = clitest::run_in_process({"--validate", clitest::u8string(file), "--allow-unknown-keys"});
  INFO(skip.out);
  REQUIRE(skip.code == 0);
  CHECK(skip.out.find("cell=1 config_hash=" + field(lines[1], "config_hash") +
                      " load_estimate=- load_max=- load_q10=- load_q50=- load_q90=- n_cov=- exploratory=-\n") !=
        std::string::npos);
}

namespace {

using sim::platform::FileLock;

fs::path lock_of(fs::path folder) { return folder += ".lock"; }

// Tries to take the lock when the command prints, that is while it works.
struct LockProbe final : sim::app::cli::Output {
  fs::path lock;
  FileLock::Status seen = FileLock::Status::held;
  void out(std::string_view) override {}
  void err(std::string_view) override { seen = FileLock(lock).status(); }
};

FileLock::Status lock_during_card(const fs::path& folder, const fs::path& lock) {
  LockProbe io;
  io.lock = lock;
  const std::string sha(64, 'b');
  // With another registry the command prints W-REGISTRY after it has read the manifest and before it writes the files.
  const sim::app::cli::Process p{clitest::other_registry(), clitest::schema(), sim::app::registration_table(),
                                 clitest::repo_root(), std::string(sim::build_info::kSpecVersion), sha, 0, nullptr,
                                 nullptr, io};
  const std::vector<std::string> args{"--model-card", clitest::u8string(folder)};
  CHECK(sim::app::cli::run_arguments(args, p) == 0);
  return io.seen;
}

}  // namespace

TEST_CASE("--model-card holds the output lock of the run or of its campaign (CH12 12.1.1)", "[cli][model_card][lock]") {
  const fs::path dir = clitest::fresh_dir("cmd_card_lock");
  const std::string out = clitest::u8string(dir / "out");
  const auto make_card = [](const fs::path& folder) {
    return clitest::run_in_process({"--model-card", clitest::u8string(folder)});
  };
  const std::string wait = " Wait for it to finish or choose another output folder.\n";

  SECTION("a single run") {
    const std::vector<std::string> command{"--run", scenario("scn_blair_t1"), "--out", out, "--overwrite"};
    REQUIRE(clitest::run_in_process(command).code == 0);
    const fs::path run = dir / "out" / "SCN-BLAIR-T1" / "s1996-r00000";
    const fs::path tex = run / "model_card.tex";   // --run writes only model_card.md
    REQUIRE(fs::exists(run / "manifest.json"));
    REQUIRE_FALSE(fs::exists(tex));
    {
      // The writer locks the real folder. A link to the run or to a folder above it leads to the same lock.
      const fs::path to_run = dir / "link_to_run", to_out = dir / "link_to_out";
      REQUIRE(clitest::make_junction(to_run, run));
      REQUIRE(clitest::make_junction(to_out, dir / "out"));
      const FileLock other(lock_of(run));
      REQUIRE(other.status() == FileLock::Status::held);
      const std::string line = "E-IO OUTPUT_CREATE SCN-BLAIR-T1/s1996-r00000: Another PHAROS program is writing this run." + wait;
      for (const fs::path& folder : {run, run / ".", run / "", to_run, to_out / "SCN-BLAIR-T1" / "s1996-r00000"}) {
        INFO(clitest::u8string(folder));
        const Result r = make_card(folder);
        CHECK(r.code == 1);
        CHECK(r.err == line);
      }
      CHECK(fs::remove(to_run));
      CHECK(fs::remove(to_out));
      CHECK(fs::exists(run / "manifest.json"));   // the links have gone, not the run
      if (clitest::exe_self_check().empty()) {   // --run gives the same line on the standard error of its process
        std::vector<std::wstring> args;
        for (const std::string& a : command) args.push_back(clitest::wide(a));
        CHECK(clitest::run_exe(args, dir).err == line);
      }
      CHECK_FALSE(fs::exists(tex));
    }
    // A file with content is no lock file and stays as it is. Without a lock the command writes nothing.
    std::ofstream(lock_of(run)) << "notes";
    const Result blocked = make_card(run);
    CHECK(blocked.code == 1);
    CHECK(blocked.err == "E-IO MODELCARD_WRITE\n");
    CHECK(clitest::read_text(lock_of(run)) == "notes");
    CHECK_FALSE(fs::exists(tex));
    fs::remove(lock_of(run));

    CHECK(lock_during_card(run, lock_of(run)) == FileLock::Status::busy);
    CHECK(fs::exists(tex));
    CHECK_FALSE(fs::exists(lock_of(run)));
    { std::ofstream(run / "manifest.json") << "{}"; }
    CHECK(make_card(run).code == 2);
    CHECK_FALSE(fs::exists(lock_of(run)));
  }
  SECTION("a run of a campaign") {
    const std::vector<std::string> command{"--campaign", clitest::write_two_arm_campaign(dir), "--out", out,
                                           "--threads", "3"};
    REQUIRE(clitest::run_in_process(command).code == 0);
    const fs::path campaign = dir / "out" / "CLI-TWO-ARMS";
    const fs::path run = campaign / "c00001" / "r00002";
    // A run copied without its cell folder takes its own lock.
    const fs::path copy = dir / "kept" / "r00002";
    fs::create_directories(copy.parent_path());
    fs::copy(run, copy);
    {
      const FileLock other(lock_of(campaign));
      REQUIRE(other.status() == FileLock::Status::held);
      const Result r = make_card(run);
      CHECK(r.code == 1);
      CHECK(r.err == "E-IO OUTPUT_CREATE CLI-TWO-ARMS: Another PHAROS program is writing this campaign." + wait);
      CHECK(clitest::run_in_process(command).err == r.err);
      CHECK_FALSE(fs::exists(run / "model_card.tex"));
      CHECK(make_card(copy).code == 0);
    }
    CHECK(lock_during_card(run, lock_of(campaign)) == FileLock::Status::busy);
    CHECK(fs::exists(run / "model_card.tex"));
    CHECK_FALSE(fs::exists(lock_of(campaign)));
    CHECK_FALSE(fs::exists(lock_of(run)));
    CHECK_FALSE(fs::exists(lock_of(copy)));
    const FileLock other(lock_of(copy));
    REQUIRE(other.status() == FileLock::Status::held);
    CHECK(make_card(copy).err ==
          "E-IO OUTPUT_CREATE CLI-TWO-ARMS/c00001/r00002: Another PHAROS program is writing this run." + wait);
    CHECK(make_card(run).code == 0);
  }
}

TEST_CASE("--model-card writes both cards in the locked folder if a junction changes", "[cli][model_card][lock]") {
  const fs::path dir = clitest::fresh_dir("cmd_card_switch");
  REQUIRE(clitest::run_in_process({"--run", scenario("scn_blair_t1"), "--out", clitest::u8string(dir)}).code == 0);
  const fs::path run = dir / "SCN-BLAIR-T1" / "s1996-r00000";
  const fs::path other = dir / "other", link = dir / "current";
  fs::copy(run, other);
  const std::string original = clitest::read_text(other / "model_card.md");
  REQUIRE(fs::remove(run / "model_card.md"));
  REQUIRE(clitest::make_junction(link, run));
  REQUIRE(clitest::make_junction(dir / "next", other));
  {
    const auto lock = sim::log::lock_finished_run(link, clitest::read_text(link / "manifest.json"));
    REQUIRE(lock.file.status() == FileLock::Status::held);
    CHECK(lock.dir == fs::canonical(run));
    CHECK(sim::log::lock_output(link).status() == FileLock::Status::busy);
  }
  // The warning comes after generation and before the first write.
  struct Switch final : sim::app::cli::Output {
    fs::path dir;
    void out(std::string_view) override {}
    void err(std::string_view line) override {
      if (!line.starts_with("W-REGISTRY")) return;
      fs::rename(dir / "current", dir / "previous");
      fs::rename(dir / "next", dir / "current");
    }
  } io;
  io.dir = dir;
  const FileLock writer(lock_of(other));
  REQUIRE(writer.status() == FileLock::Status::held);
  const std::string sha(64, 'b');
  const sim::app::cli::Process p{clitest::other_registry(), clitest::schema(), sim::app::registration_table(),
                                 clitest::repo_root(), std::string(sim::build_info::kSpecVersion), sha, 0, nullptr,
                                 nullptr, io};
  const std::vector<std::string> args{"--model-card", clitest::u8string(link)};
  REQUIRE(sim::app::cli::run_arguments(args, p) == 0);
  CHECK(fs::equivalent(link, other));
  CHECK(clitest::read_text(run / "model_card.md").find("W-REGISTRY") != std::string::npos);
  CHECK(fs::exists(run / "model_card.tex"));
  CHECK((clitest::read_text(other / "model_card.md") == original));
  CHECK_FALSE(fs::exists(other / "model_card.tex"));
  CHECK(fs::remove(link));
  CHECK(fs::remove(dir / "previous"));
}

TEST_CASE("--model-card shares the campaign lock through a junction at the campaign folder", "[cli][model_card][lock]") {
  const fs::path dir = clitest::fresh_dir("cmd_card_mounted");
  const fs::path link = dir / "out" / "CLI-TWO-ARMS", real = dir / "store" / "campaign_data";
  fs::create_directories(real);
  fs::create_directories(link.parent_path());
  REQUIRE(clitest::make_junction(link, real));
  const std::vector<std::string> command{"--campaign", clitest::write_two_arm_campaign(dir), "--out",
                                         clitest::u8string(dir / "out"), "--threads", "1"};
  REQUIRE(clitest::run_in_process(command).code == 0);
  const fs::path member = fs::path("c00000") / "r00003";
  const auto make_card = [&](const fs::path& campaign) {
    return clitest::run_in_process({"--model-card", clitest::u8string(campaign / member)});
  };
  REQUIRE(fs::remove(real / member / "model_card.md"));
  {
    const auto writer = sim::log::lock_output(link);
    REQUIRE(writer.status() == FileLock::Status::held);
    CHECK(fs::exists(lock_of(real)));
    CHECK_FALSE(fs::exists(lock_of(link)));
    const std::string line = "E-IO OUTPUT_CREATE CLI-TWO-ARMS: Another PHAROS program is writing this campaign."
                             " Wait for it to finish or choose another output folder.\n";
    CHECK(clitest::run_in_process(command).err == line);
    for (const auto& campaign : {link, real}) {
      const Result r = make_card(campaign);
      CHECK(r.code == 1);
      CHECK(r.err == line);
      CHECK_FALSE(fs::exists(real / member / "model_card.md"));
      CHECK_FALSE(fs::exists(real / member / "model_card.tex"));
      const auto pending = clitest::run_in_process({"--model-card", clitest::u8string(campaign / "c00000" / "r99999")});
      CHECK(pending.code == 1);
      CHECK(pending.err.starts_with("E-IO OUTPUT_CREATE campaign_data: Another PHAROS program is writing this campaign."));
    }
  }
  for (const auto& campaign : {link, real}) CHECK(make_card(campaign).code == 0);
  CHECK(fs::exists(real / member / "model_card.md"));
  CHECK(fs::exists(real / member / "model_card.tex"));
  CHECK(fs::remove(link));
}

TEST_CASE("--model-card ignores unrelated locks without a manifest", "[cli][model_card][lock]") {
  const fs::path dir = clitest::fresh_dir("cmd_card_unrelated");
  fs::create_directory(dir / "free");
  fs::create_directory(dir / "stale");
  const FileLock writer(dir / "free.lock");
  REQUIRE(writer.status() == FileLock::Status::held);
  const FileLock unrelated(dir / "free" / "s-r1.lock");
  REQUIRE(unrelated.status() == FileLock::Status::held);
  std::ofstream(dir / "stale.lock").close();
  for (const auto* name : {"free/a/b", "stale/wrong/folder", "free/s-r1", "free/c/r1", "free/c1/r", "free/c1/r1x",
                           "free/c1/s1-r1"}) {
    INFO(name);
    const auto r = clitest::run_in_process({"--model-card", clitest::u8string(dir / name)});
    CHECK(r.code == 2);
    CHECK(r.err.find("MODELCARD_INPUT") != std::string::npos);
  }
  CHECK(fs::is_regular_file(dir / "stale.lock"));
  CHECK_FALSE(fs::exists(dir / "free" / "c1"));
}

TEST_CASE("--model-card names the same pending run through each alias", "[cli][model_card][lock]") {
  const fs::path dir = clitest::fresh_dir("cmd_card_pending");
  const fs::path run = dir / "SCN-USER-TEST" / "s-1101-r00000";
  const fs::path link = dir / "to_run", parent = dir / "to_parent";
  fs::create_directories(run);
  REQUIRE(clitest::make_junction(link, run));
  REQUIRE(clitest::make_junction(parent, run.parent_path()));
  const FileLock writer(lock_of(run));
  REQUIRE(writer.status() == FileLock::Status::held);
  std::vector<fs::path> paths{run, link, parent / run.filename()};
  wchar_t short_name[MAX_PATH];
  const DWORD n = GetShortPathNameW(run.c_str(), short_name, MAX_PATH);
  if (n > 0 && n < MAX_PATH) paths.emplace_back(short_name);
  for (const auto& path : paths) {
    INFO(clitest::u8string(path));
    const Result r = clitest::run_in_process({"--model-card", clitest::u8string(path)});
    CHECK(r.code == 1);
    CHECK(r.err == "E-IO OUTPUT_CREATE SCN-USER-TEST/s-1101-r00000: Another PHAROS program is writing this run."
                   " Wait for it to finish or choose another output folder.\n");
  }
  CHECK(fs::remove(link));
  CHECK(fs::remove(parent));
}

TEST_CASE("--model-card names the writer of a run that has no manifest yet (CH12 12.1.1)", "[cli][model_card][lock]") {
  const fs::path dir = clitest::fresh_dir("cmd_card_writer");
  const auto make_card = [](const fs::path& folder) {
    return clitest::run_in_process({"--model-card", clitest::u8string(folder)});
  };
  const std::string wait = " Wait for it to finish or choose another output folder.\n";
  // A run is written into a work folder, so its own folder appears last. Until then only the lock tells of it.
  const fs::path run = dir / "SCN-BLAIR-T1" / "s1996-r00000";
  fs::create_directories(run.parent_path());
  {
    const FileLock writer(lock_of(run));
    REQUIRE(writer.status() == FileLock::Status::held);
    const Result r = make_card(run);
    CHECK(r.code == 1);
    CHECK(r.err == "E-IO OUTPUT_CREATE SCN-BLAIR-T1/s1996-r00000: Another PHAROS program is writing this run." + wait);
  }
  // A run of a campaign: the lock is the campaign's.
  const fs::path campaign = dir / "CLI-TWO-ARMS";
  fs::create_directories(campaign / "c00001");
  {
    const FileLock writer(lock_of(campaign));
    REQUIRE(writer.status() == FileLock::Status::held);
    const Result r = make_card(campaign / "c00001" / "r00002");
    CHECK(r.code == 1);
    CHECK(r.err == "E-IO OUTPUT_CREATE CLI-TWO-ARMS: Another PHAROS program is writing this campaign." + wait);
  }
  // Without a writer the folder is a wrong input, and the command creates nothing.
  for (const fs::path& folder : {run, campaign / "c00001" / "r00002", dir / "no_such" / "a" / "b"}) {
    INFO(clitest::u8string(folder));
    const Result r = make_card(folder);
    CHECK(r.code == 2);
    CHECK(r.err.find("MODELCARD_INPUT") != std::string::npos);
    CHECK_FALSE(fs::exists(folder));
    CHECK_FALSE(fs::exists(lock_of(folder)));
  }
  CHECK_FALSE(fs::exists(lock_of(campaign)));
  CHECK_FALSE(fs::exists(lock_of(dir)));
  CHECK_FALSE(fs::exists(dir / "no_such"));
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
  explicit SameKeyPolicy(bool draws) : draws_(draws) {}   // draws: key() draws a random number and ignores it
  static constexpr sim::plugin::ApiVersion kApiRequired{1, 0};
  static sim::plugin::MayChangeMask requires_may_change_of(const sim::plugin::ParamSet&) { return 0; }
  const sim::plugin::PluginMeta& meta() const override { return meta_; }
  void init(sim::plugin::InitContext& ctx, const sim::plugin::ParamSet&) override {
    variant_ = std::string(ctx.alg_variant());
    meta_.variant = variant_;
  }
  sim::plugin::IDispatchPolicy* l2() override { return this; }
  sim::plugin::DispatchKey key(const sim::plugin::ReadContext& ctx, const sim::plugin::JobView&,
                               sim::Time) const override {
    if (draws_) (void)ctx.rng(0).uniform(0.0, 1.0);
    return sim::plugin::DispatchKey{0.0, 0.0};
  }

 private:
  bool draws_;
  std::string variant_;
  // A cost of the code alone: the policy declares no wcet_source parameter and never reports the decision.
  static constexpr sim::plugin::DecisionKindDecl kDecisions[] = {{"PICK", 40}};
  sim::plugin::PluginMeta meta_{
      .alg_id = "ALG-EXT-OFFSET-v1",
      .variant = "STANDARD",
      .short_name = "OFFSET",
      .layers = static_cast<sim::plugin::LayerMask>(sim::plugin::Layer::L2),
      .api_required = kApiRequired,
      .l2_mode = sim::plugin::L2Mode::KEY,
      .requires_may_change = 0,
      .decision_kinds = kDecisions,
      .counters = {},
      .params = {},
      .citations = {},
      .uses_rng = false,
      .reads_class_meta = false,
      .admission_release_rule = "",
  };
};

template <bool Draws>
std::unique_ptr<sim::plugin::IPlugin> make_same_key() { return std::make_unique<SameKeyPolicy>(Draws); }

const sim::plugin::detail::Registration kSameKey{"ALG-EXT-OFFSET-v1",
                                                 SameKeyPolicy::kApiRequired,
                                                 &make_same_key<false>,
                                                 &SameKeyPolicy::requires_may_change_of,
                                                 &sim::plugin::detail::validate_none};
// The same policy with random draws that it does not declare (uses_rng = false).
const sim::plugin::detail::Registration kSameKeyDraws{"ALG-EXT-OFFSET-v1",
                                                      SameKeyPolicy::kApiRequired,
                                                      &make_same_key<true>,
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
  // By convention, a cost without a source counts as DESIGN (CH08 8.13.2).
  const sim::serial::Value* plugins = manifest.find("plugins");
  REQUIRE(plugins != nullptr);
  REQUIRE(plugins->as_array().size() == 2);
  const sim::serial::Value* kinds = plugins->as_array()[1].find("decision_kinds");
  REQUIRE(kinds != nullptr);
  REQUIRE(kinds->as_array().size() == 1);
  CHECK(text_of(kinds->as_array()[0].find("name")) == "PICK");
  CHECK(text_of(kinds->as_array()[0].find("wcet_us")) == "40");
  CHECK(text_of(kinds->as_array()[0].find("source")) == "DESIGN");
  CHECK(text_of(kinds->as_array()[0].find("basis")).empty());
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

TEST_CASE("CH12 12.7.5: uses_rng is true for a policy that calls rng() without declaring it", "[cli][run][ext]") {
  const fs::path out = clitest::fresh_dir("cmd_uses_rng");
  const sim::core::config::RegistrationTable build = sim::app::registration_table();
  std::vector<std::string> hashes;
  for (const bool draws : {false, true}) {
    INFO("the policy calls rng(): " << draws);
    std::vector<const sim::plugin::detail::Registration*> table(build.begin(), build.end());
    table.push_back(draws ? &kSameKeyDraws : &kSameKey);
    std::sort(table.begin(), table.end(), [](const auto* a, const auto* b) { return a->alg_id < b->alg_id; });
    const fs::path root = out / (draws ? "draws" : "no_draws");
    const Result r = clitest::run_in_process(
        {"--run", scenario("scn_arc_single"), "--out", clitest::u8string(root), "--set",
         "policy.plugins=[\"ALG-EDF-v1\", \"ALG-EXT-OFFSET-v1\"]"},
        registry_with_extension(), table);
    INFO(r.err);
    REQUIRE(r.code == 0);
    const fs::path dir = run_folder(root, "SCN-ARC-SINGLE");
    const sim::serial::Value manifest = clitest::read_json(dir / "manifest.json");
    const sim::serial::Value* plugins = manifest.find("plugins");
    REQUIRE(plugins != nullptr);
    REQUIRE(plugins->is_array());
    REQUIRE(plugins->as_array().size() == 2);   // plug-in index order: L1 ALG-EDF-v1, L2 ALG-EXT-OFFSET-v1
    const auto uses_rng = [&](std::size_t i) {
      const sim::serial::Value* v = plugins->as_array()[i].find("uses_rng");
      REQUIRE(v != nullptr);
      REQUIRE(v->is_bool());
      return v->as_bool();
    };
    CHECK_FALSE(uses_rng(0));
    CHECK(uses_rng(1) == draws);
    // The last cell of the plug-in's row in the model card (CH12 12.9.1).
    std::string row;
    for (const std::string& line : clitest::lines_of(clitest::read_text(dir / "model_card.md")))
      if (line.rfind("| 1 | ALG-EXT-OFFSET-v1 |", 0) == 0) row = line;
    REQUIRE_FALSE(row.empty());
    CHECK(row.substr(row.size() - (draws ? 8 : 7)) == (draws ? " | yes |" : " | no |"));
    // The ledger of the same manifest lists the policy's draws.
    const sim::serial::Value* ledger = member(manifest, "rng", "draws");
    REQUIRE(ledger != nullptr);
    bool listed = false;
    for (const sim::serial::Value& d : ledger->as_array()) listed = listed || text_of(d.find("name")) == "PLUGIN";
    CHECK(listed == draws);
    hashes.push_back(text_of(member(manifest, "results", "result_hash")));
  }
  CHECK(hashes[0].size() == 64);
  CHECK(hashes[0] == hashes[1]);   // the draws belong to no result stream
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
  { std::ofstream(dir / sim::core::path_from_utf8(name), std::ios::binary) << bytes; }
  const Result plain = clitest::run_in_process({"--validate", clitest::u8string(dir / sim::core::path_from_utf8(name))});
  CHECK(plain.code == 0);
  CHECK(piped.out == plain.out);
  const std::vector<std::string> lines = clitest::lines_of(piped.out);
  REQUIRE_FALSE(lines.empty());
  CHECK(field(lines.front(), "config_hash").size() == 64);
  CHECK(field(lines.front(), "load_estimate") != "-");   // the base tables were read
}
