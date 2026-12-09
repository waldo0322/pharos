// SPDX-License-Identifier: MIT
// tests/unit/campaign/test_campaign_run.cpp: campaigns through run_one (CH03 Algorithm 3.9): campaigns/blair96_all.toml
// end to end with a reduced run count (two stages, t1_double, decisions), a resumed campaign that equals an
// uninterrupted one byte for byte (REQ-EXE-030, REQ-LOG-003, REQ-LOG-024), results independent of the number of
// worker threads (recorded in env.threads), RESUME_MISMATCH, and the rerun of an environment-caused stop.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <format>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "app/campaign.hpp"
#include "core/serial/json.hpp"
#include "support/output_guide_check.hpp"
#include "support/run_log_files.hpp"
#include "unit/campaign/campaign_test_util.hpp"

namespace cp = sim::app::campaign;
namespace lg = sim::log;
using ctest::fs::path;

namespace {

constexpr const char* kBatchFiles[] = {"batch_capacity.csv", "batch_cells.csv", "batch_pairs.csv", "batch_runs.csv",
                                       "batch_timeseries.csv"};

struct Run {
  cp::CampaignOutcome outcome;
  std::vector<std::string> err;
};

Run campaign(const path& file, const path& out, std::int32_t threads, std::vector<std::string> set_list = {},
             const std::atomic<int>* interrupts = nullptr,
             std::function<void(std::int64_t, std::uint32_t, lg::RunStatus)> done = {}) {
  Run r;
  cp::CampaignRequest req;
  req.campaign_file = file;
  req.out_root = out;
  req.set_list = std::move(set_list);
  req.threads = threads;
  req.interrupts = interrupts;
  req.on_run_done = std::move(done);
  r.outcome = cp::run_campaign(req, ctest::shared(), [&](std::string_view l) { r.err.emplace_back(l); });
  return r;
}

std::string dump(const std::vector<std::string>& lines) {
  std::string s;
  for (const std::string& l : lines) s += l + "\n";
  return s;
}

sim::serial::Value manifest_of(const path& campaign_dir) {
  const sim::serial::JsonParseResult r = sim::serial::parse_json(ctest::read_text(campaign_dir / "campaign_manifest.json"));
  REQUIRE(r.ok);
  return r.value;
}

sim::serial::Value manifest_of_run(const path& run_dir) {
  const sim::serial::JsonParseResult r = sim::serial::parse_json(ctest::read_text(run_dir / "manifest.json"));
  REQUIRE(r.ok);
  return r.value;
}

std::string text_of(const sim::serial::Value& v, std::initializer_list<std::string_view> names) {
  const sim::serial::Value* x = &v;
  for (const std::string_view n : names) {
    x = x->find(n);
    if (x == nullptr) return std::string();
  }
  return x->is_string() ? x->as_string() : std::string();
}

// The campaign-level bytes that must not depend on threads or resume: the five batch files, campaign_hash and
// manifest_digest (REQ-LOG-024).
std::map<std::string, std::string> campaign_bytes(const path& campaign_dir) {
  std::map<std::string, std::string> out;
  for (const char* f : kBatchFiles) out[f] = ctest::read_text(campaign_dir / f);
  const sim::serial::Value m = manifest_of(campaign_dir);
  out["campaign_hash"] = text_of(m, {"campaign_hash"});
  out["manifest_digest"] = text_of(m, {"manifest_digest"});
  return out;
}

// Two Blair targets, 30 s, decision cells with R1 = 10 and R2 = 11 (one stage-2 run per undecided cell), one detail
// run per cell.
const char* kMini = R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"
title = "two Blair targets, short runs"

[campaign]
id = "MINI-RESUME"
base = "@BASE@"
master_seed = 1996
cell_kind = "DECISION"
set = [ { key = "evaluation.stat.runs_stage1", value = 10 },
        { key = "evaluation.stat.runs_total_stage2", value = 11 },
        { key = "logging.detail_runs_per_cell", value = 1 } ]

[[axis]]
name = "target"
keys = ["target[t].preset", "run.end_us"]
values = [ ["T1", 30_000_000], ["T5", 30_000_000] ]
)";

}  // namespace

TEST_CASE("Campaign detail runs write the L3 file set at both run-index bases", "[campaign][run][TST-LOG-004]") {
  for (int base : {0, 100}) {
    CAPTURE(base);
    const path dir = ctest::fresh("detail_files_" + std::to_string(base));
    const path file = ctest::write_campaign(dir, "detail.toml", R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"
[campaign]
id = "LOG-LEVELS"
base = "@BASE@"
master_seed = 1996
cell_kind = "LOOK"
run_index_base = )" + std::to_string(base) + R"(
set = [ { key = "evaluation.stat.runs_look_metric", value = 10 },
        { key = "logging.level", value = "L1" },
        { key = "logging.detail_runs_per_cell", value = 2 } ]
[[axis]]
key = "run.end_us"
values = [2_000_000, 3_000_000]
)");
    const Run r = campaign(file, dir, 1);
    INFO(dump(r.err));
    REQUIRE(r.outcome.exit_code == 0);
    REQUIRE(r.outcome.aggregated);
    REQUIRE(r.outcome.planned.size() == 20);
    for (const char* cell : {"c00000", "c00001"}) {
      for (int j = 0; j < 10; ++j) {
        CAPTURE(cell, j);
        const path folder = dir / "LOG-LEVELS" / cell / std::format("r{:05}", base + j);
        REQUIRE(text_of(manifest_of_run(folder), {"run", "status"}) == "OK");
        log_test::check_run_files(folder, j < 2 ? 3 : 1);
      }
    }
  }
}

TEST_CASE("campaigns/blair96_all.toml end to end with 10 + 2 runs per cell (SCN-BLAIR-ALL)", "[campaign][run]") {
  const path out = ctest::fresh("blair_all");
  const Run r = campaign(ctest::repo_root() / "campaigns" / "blair96_all.toml", out, 4,
                         {"evaluation.stat.runs_stage1=10", "evaluation.stat.runs_total_stage2=12"});
  INFO(dump(r.err));
  REQUIRE(r.outcome.aggregated);
  CHECK(r.outcome.exit_code == 0);
  const path dir = out / "SCN-BLAIR-ALL";
  guide_test::check_folder(dir);
  guide_test::check_folder(dir / "c00000" / "r00000");
  const sim::serial::Value m = manifest_of(dir);
  CHECK(text_of(m, {"campaign", "t1_double"}) == "ON");
  CHECK(text_of(m, {"campaign", "cell_kind"}) == "DECISION");
  const sim::serial::Value* cells = m.find("cells");
  REQUIRE(cells != nullptr);
  REQUIRE(cells->as_array().size() == 6);
  const sim::serial::Value* stage2 = m.find("stage2");
  REQUIRE(stage2 != nullptr);
  REQUIRE(stage2->is_object());
  CHECK(text_of(*stage2, {"rule"}) == "EXTEND-UNDECIDED");
  // EQ-10-022: every UNDECIDED stage-1 cell got N2 - N1 = 2 runs, numbers 10 and 11; the others none.
  std::int64_t planned = 0;
  for (std::size_t c = 0; c < 6; ++c) {
    const sim::serial::Value& s2 = stage2->find("cells")->as_array()[c];
    const sim::serial::Value& cell = cells->as_array()[c];
    const bool undecided = s2.find("decision1")->as_string() == "UNDECIDED";
    CHECK(s2.find("criterion")->as_string() == "POOLED");
    CHECK(s2.find("add_runs")->as_int() == (undecided ? 2 : 0));
    CHECK(cell.find("n_stage1")->as_int() == 10);
    CHECK(cell.find("n_stage2")->as_int() == (undecided ? 2 : 0));
    CHECK(cell.find("decision")->is_string());
    planned += 10 + (undecided ? 2 : 0);
    std::error_code ec;
    CHECK(std::filesystem::exists(dir / ("c0000" + std::to_string(c)) / "r00011", ec) == undecided);
  }
  CHECK(static_cast<std::int64_t>(r.outcome.planned.size()) == planned);
  // batch_runs.csv: the 125 summary rows of every planned run; batch_cells.csv: DECISION rows of metrics 1 and 3.
  const std::vector<std::string> runs = ctest::lines_of(ctest::read_text(dir / "batch_runs.csv"));
  CHECK(static_cast<std::int64_t>(runs.size()) == 1 + 125 * planned);
  const std::string cells_text = ctest::read_text(dir / "batch_cells.csv");
  for (std::size_t c = 0; c < 6; ++c) {
    CHECK(cells_text.find("\n" + std::to_string(c) + ",,DECISION,1,FAIL_FRAC,ALL,RATIO,") != std::string::npos);
    CHECK(cells_text.find("\n" + std::to_string(c) + ",,DECISION,3,FAIL_F1_FRAC,PER_CLASS_MAX,RATIO,") != std::string::npos);
  }
  // One target per run: the single-target time series of the L3 detail runs (grid_err.csv) is written.
  CHECK(ctest::lines_of(ctest::read_text(dir / "batch_timeseries.csv")).size() > 1);
  CHECK(manifest_of(dir).find("counts")->find("OK")->as_int() == planned);
}

TEST_CASE("A resumed campaign equals an uninterrupted one, for any number of worker threads (REQ-EXE-030)",
          "[campaign][run]") {
  const path root = ctest::fresh("resume");
  const path file = ctest::write_campaign(root, "mini.toml", kMini);

  // A: one thread, no interruption.
  const Run a = campaign(file, root / "a", 1);
  INFO(dump(a.err));
  REQUIRE(a.outcome.aggregated);
  REQUIRE(a.outcome.exit_code == 0);
  const auto bytes_a = campaign_bytes(root / "a" / "MINI-RESUME");

  // C: four threads, no interruption.
  const Run c = campaign(file, root / "c", 4);
  INFO(dump(c.err));
  REQUIRE(c.outcome.aggregated);
  CHECK(campaign_bytes(root / "c" / "MINI-RESUME") == bytes_a);
  // Each run manifest records the campaign's worker count (CH12 12.7.1 env.threads), like the campaign manifest.
  for (const auto& [dir, threads] : {std::pair<const char*, std::int64_t>{"a", 1}, {"c", 4}}) {
    const sim::serial::Value run = manifest_of_run(root / dir / "MINI-RESUME" / "c00001" / "r00003");
    CHECK(run.find("env")->find("threads")->as_int() == threads);
    CHECK(manifest_of(root / dir / "MINI-RESUME").find("env")->find("threads")->as_int() == threads);
  }

  // B: three threads, interrupted after five finished runs (first interrupt signal of CH02 2.6.6): exit code 5,
  // no campaign-level file.
  std::atomic<int> interrupts{0};
  std::atomic<int> finished{0};
  const Run b1 = campaign(file, root / "b", 3, {}, &interrupts, [&](std::int64_t, std::uint32_t, lg::RunStatus) {
    if (finished.fetch_add(1) + 1 >= 5) interrupts.store(1);
  });
  INFO(dump(b1.err));
  CHECK(b1.outcome.exit_code == 5);
  CHECK_FALSE(b1.outcome.aggregated);
  const path bdir = root / "b" / "MINI-RESUME";
  std::error_code ec;
  CHECK_FALSE(std::filesystem::exists(bdir / "campaign_manifest.json", ec));
  // What a hard stop leaves: a .tmp folder of a planned run, and a finished folder whose DONE is torn.
  std::filesystem::create_directories(bdir / "c00001" / "r00009.tmp", ec);
  ctest::write_text(bdir / "c00001" / "r00009.tmp" / "events.csv", "partial");
  const path torn = bdir / "c00000" / "r00000";
  REQUIRE(std::filesystem::exists(torn / "DONE", ec));
  ctest::write_text(torn / "DONE", "status=OK\n");
  const path kept = bdir / "c00000" / "r00001";
  const bool kept_existed = std::filesystem::exists(kept / "DONE", ec);
  const std::string kept_manifest = ctest::read_text(kept / "manifest.json");

  // Resume with two threads.
  const Run b2 = campaign(file, root / "b", 2);
  INFO(dump(b2.err));
  REQUIRE(b2.outcome.aggregated);
  CHECK(b2.outcome.exit_code == 0);
  CHECK(campaign_bytes(bdir) == bytes_a);
  CHECK_FALSE(std::filesystem::exists(bdir / "c00001" / "r00009.tmp", ec));
  if (kept_existed) CHECK(ctest::read_text(kept / "manifest.json") == kept_manifest);   // not run again
  // Every run folder of the resumed campaign has the result hash of the uninterrupted one.
  for (const char* cell : {"c00000", "c00001"}) {
    for (int r = 0; r < 10; ++r) {
      const std::string run = "r0000" + std::to_string(r);
      const std::string da = ctest::read_text(root / "a" / "MINI-RESUME" / cell / run / "DONE");
      const std::string db = ctest::read_text(bdir / cell / run / "DONE");
      CHECK(ctest::lines_of(da).at(1) == ctest::lines_of(db).at(1));
    }
  }
}

TEST_CASE("Resume: RESUME_MISMATCH deletes nothing; an environment-caused stop runs again (CH12 Algorithm 12.2)",
          "[campaign][run]") {
  const path root = ctest::fresh("resume_rules");
  const path file = ctest::write_campaign(root, "mini.toml", kMini);
  const Run a = campaign(file, root / "a", 4);
  INFO(dump(a.err));
  REQUIRE(a.outcome.aggregated);
  const path dir = root / "a" / "MINI-RESUME";
  const auto bytes_a = campaign_bytes(dir);

  // A key that changes H_cfg: the finished runs belong to another plan.
  const Run m = campaign(file, root / "a", 2, {"track_class.aircraft.weight=2.0"});
  INFO(dump(m.err));
  CHECK(m.outcome.exit_code == 2);
  CHECK(std::any_of(m.err.begin(), m.err.end(), [](const std::string& l) {
    return l.find("E-CFG RESUME_MISMATCH campaign:c0 config.hash_cell") != std::string::npos;
  }));
  CHECK(campaign_bytes(dir) == bytes_a);
  std::error_code ec;
  CHECK(std::filesystem::exists(dir / "c00000" / "r00000" / "DONE", ec));

  // A DONE that says ABORT_IO (environment cause): the resume deletes the folder and runs it again without
  // --rerun-aborted; the aggregation is the same as before.
  const path run3 = dir / "c00001" / "r00003";
  std::string done = ctest::read_text(run3 / "DONE");
  REQUIRE(done.rfind("status=OK\n", 0) == 0);
  done.replace(0, 9, "status=ABORT_IO");
  ctest::write_text(run3 / "DONE", done);
  const Run again = campaign(file, root / "a", 2);
  INFO(dump(again.err));
  CHECK(again.outcome.exit_code == 0);
  CHECK(ctest::read_text(run3 / "DONE").rfind("status=OK\n", 0) == 0);
  CHECK(campaign_bytes(dir) == bytes_a);
}

namespace {

// One cell of SCN-BLAIR-T1 cut to 2 s, ten LOOK runs.
const char* kLook = R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "LOOK-RESUME"
base = "@BASE@"
master_seed = 5
cell_kind = "LOOK"
set = [ { key = "evaluation.stat.runs_look_metric", value = 10 }, { key = "run.end_us", value = 2000000 } ]
)";

Run campaign_verified(const path& file, const path& out, std::int32_t threads) {
  Run r;
  cp::CampaignRequest req;
  req.campaign_file = file;
  req.out_root = out;
  req.threads = threads;
  req.verify_done = true;
  r.outcome = cp::run_campaign(req, ctest::shared(), [&](std::string_view l) { r.err.emplace_back(l); });
  return r;
}

bool has_line(const std::vector<std::string>& lines, std::string_view a, std::string_view b = {}) {
  return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) {
    return l.find(a) != std::string::npos && (b.empty() || l.find(b) != std::string::npos);
  });
}

}  // namespace

TEST_CASE("--verify-done: a missing run-local resolved file and a DONE that differs from its manifest run again",
          "[campaign][run]") {
  // Verified resume (CH12 Algorithm 12.2): every config.files entry stored in the run folder
  // must exist with its SHA-256, and DONE must agree with run.status and results.result_hash of the manifest.
  const path root = ctest::fresh("verify_done");
  const path file = ctest::write_campaign(root, "look.toml", kLook);
  const Run a = campaign(file, root / "a", 2);
  INFO(dump(a.err));
  REQUIRE(a.outcome.aggregated);
  const path dir = root / "a" / "LOOK-RESUME" / "c00000";
  const auto bytes_a = campaign_bytes(root / "a" / "LOOK-RESUME");
  // Only the listed config.resolved.toml of run 3 is deleted.
  const path run3 = dir / "r00003";
  std::error_code ec;
  REQUIRE(std::filesystem::remove(run3 / "config.resolved.toml", ec));
  // One lower-case hex digit of DONE.result_hash of run 4 changed; manifest.json and its SHA-256 stay.
  const path run4 = dir / "r00004";
  const std::string done4 = ctest::read_text(run4 / "DONE");
  std::string altered = done4;
  const std::size_t at = altered.find("result_hash=") + 12;
  altered[at] = altered[at] == '0' ? '1' : '0';
  ctest::write_text(run4 / "DONE", altered);
  const std::string manifest5 = ctest::read_text(dir / "r00005" / "manifest.json");
  const Run v = campaign_verified(file, root / "a", 2);
  INFO(dump(v.err));
  CHECK(v.outcome.exit_code == 0);
  CHECK(std::filesystem::exists(run3 / "config.resolved.toml", ec));   // run 3 was run again
  // Run 4 was run again: its DONE has the result hash of the first execution again (its manifest_sha256 line covers
  // the new manifest's wall-clock fields).
  const std::string done4_new = ctest::read_text(run4 / "DONE");
  CHECK(done4_new != altered);
  CHECK(ctest::lines_of(done4_new).at(1) == ctest::lines_of(done4).at(1));
  CHECK(ctest::read_text(dir / "r00005" / "manifest.json") == manifest5);   // a sound folder is kept
  CHECK(campaign_bytes(root / "a" / "LOOK-RESUME") == bytes_a);
}

namespace {

// Rewrites manifest.json of a run folder through `edit` and the manifest_sha256 line of its DONE to the new bytes, so
// that the folder keeps its identity (pass 1 of Algorithm 12.2) and only the edited content can fail verification.
void edit_run_manifest(const path& run, const std::function<void(sim::serial::Value&)>& edit) {
  sim::serial::Value m = manifest_of_run(run);
  edit(m);
  std::string text;
  REQUIRE(sim::serial::write_json(m, text).ok());
  ctest::write_text(run / "manifest.json", text);
  const std::vector<std::string> done = ctest::lines_of(ctest::read_text(run / "DONE"));
  REQUIRE(done.size() == 3);
  ctest::write_text(run / "DONE", done[0] + "\n" + done[1] + "\nmanifest_sha256=" + ctest::sha256_hex(text) + "\n");
}

// The config.files entry of the manifest with this path; nullptr when there is none.
sim::serial::Value* config_entry(sim::serial::Value& m, std::string_view file) {
  for (sim::serial::Value& e : m.find("config")->find("files")->as_array()) {
    if (e.find("path")->as_string() == file) return &e;
  }
  return nullptr;
}

}  // namespace

TEST_CASE("--verify-done: a malformed config.files list or entry fails verification before external files are left out",
          "[campaign][run]") {
  // CH12 Algorithm 12.2 and 12.7.6: config.files is a required array of {path, sha256} entries. Each folder below
  // keeps a DONE whose manifest_sha256 matches its edited manifest.
  const path root = ctest::fresh("verify_entries");
  const path file = ctest::write_campaign(root, "look.toml", kLook);
  const Run a = campaign(file, root / "a", 2);
  INFO(dump(a.err));
  REQUIRE(a.outcome.aggregated);
  const path dir = root / "a" / "LOOK-RESUME" / "c00000";
  const auto bytes_a = campaign_bytes(root / "a" / "LOOK-RESUME");
  std::error_code ec;
  // Run 6: the entry of config.resolved.toml has no sha256, and the file is gone.
  const path run6 = dir / "r00006";
  edit_run_manifest(run6, [](sim::serial::Value& m) {
    sim::serial::Value* e = config_entry(m, "config.resolved.toml");
    REQUIRE(e != nullptr);
    REQUIRE(e->erase("sha256"));
  });
  REQUIRE(std::filesystem::remove(run6 / "config.resolved.toml", ec));
  // Run 7: config.files is no array, and config.resolved.toml is gone.
  const path run7 = dir / "r00007";
  edit_run_manifest(run7, [](sim::serial::Value& m) { m.find("config")->set("files", sim::serial::Value::object()); });
  REQUIRE(std::filesystem::remove(run7 / "config.resolved.toml", ec));
  // Run 8: the entry of a file outside the run folder (the campaign's scenario file) has no sha256; every file is there.
  const path run8 = dir / "r00008";
  std::string external;
  edit_run_manifest(run8, [&external](sim::serial::Value& m) {
    for (sim::serial::Value& e : m.find("config")->find("files")->as_array()) {
      const std::string& p = e.find("path")->as_string();
      if (p == "config.resolved.toml" || p == "scenario.resolved.toml") continue;
      external = p;
      REQUIRE(e.erase("sha256"));
      return;
    }
  });
  REQUIRE_FALSE(external.empty());
  const Run v = campaign_verified(file, root / "a", 2);
  INFO(dump(v.err));
  CHECK(v.outcome.exit_code == 0);
  // All three were run again: their files and complete entries are back.
  for (const path& run : {run6, run7, run8}) {
    INFO(run.filename().string());
    CHECK(std::filesystem::exists(run / "config.resolved.toml", ec));
    sim::serial::Value m = manifest_of_run(run);
    const sim::serial::Value* files = m.find("config")->find("files");
    REQUIRE(files != nullptr);
    REQUIRE(files->is_array());
    for (const sim::serial::Value& e : files->as_array()) CHECK(e.find("sha256") != nullptr);
  }
  CHECK(campaign_bytes(root / "a" / "LOOK-RESUME") == bytes_a);
}

namespace {

// True for the sha256 text of CH12 12.7.6: 64 lower-case hexadecimal digits.
bool sha256_syntax(const std::string& s) {
  return s.size() == 64 && s.find_first_not_of("0123456789abcdef") == std::string::npos;
}

}  // namespace

TEST_CASE("--verify-done: an OK run lists both resolved files in config.files, and every sha256 has the 12.7.6 syntax "
          "before external files are left out",
          "[campaign][run]") {
  // An OK run writes config.resolved.toml and scenario.resolved.toml at every log level (CH12 12.1.2) and lists them
  // in config.files (12.7.1); every config.files sha256 matches ^[0-9a-f]{64}$ (12.7.6). Each folder below keeps a
  // DONE whose manifest_sha256 matches its edited manifest, and every check that was there before passes.
  const path root = ctest::fresh("verify_resolved");
  const path file = ctest::write_campaign(root, "look.toml", kLook);
  const Run a = campaign(file, root / "a", 2);
  INFO(dump(a.err));
  REQUIRE(a.outcome.aggregated);
  const path dir = root / "a" / "LOOK-RESUME" / "c00000";
  const auto bytes_a = campaign_bytes(root / "a" / "LOOK-RESUME");
  std::error_code ec;
  // Run 1: config.files is empty, and config.resolved.toml is gone.
  const path run1 = dir / "r00001";
  edit_run_manifest(run1, [](sim::serial::Value& m) { m.find("config")->set("files", sim::serial::Value::array()); });
  REQUIRE(std::filesystem::remove(run1 / "config.resolved.toml", ec));
  // Run 2: the entry of scenario.resolved.toml is gone from config.files, and so is the file.
  const path run2 = dir / "r00002";
  edit_run_manifest(run2, [](sim::serial::Value& m) {
    sim::serial::Array& files = m.find("config")->find("files")->as_array();
    const auto at = std::find_if(files.begin(), files.end(), [](const sim::serial::Value& e) {
      return e.find("path")->as_string() == "scenario.resolved.toml";
    });
    REQUIRE(at != files.end());
    files.erase(at);
  });
  REQUIRE(std::filesystem::remove(run2 / "scenario.resolved.toml", ec));
  // Run 9: the sha256 of a file outside the run folder (the campaign's scenario file) is "oops"; every file is there.
  const path run9 = dir / "r00009";
  std::string external;
  edit_run_manifest(run9, [&external](sim::serial::Value& m) {
    for (sim::serial::Value& e : m.find("config")->find("files")->as_array()) {
      const std::string& p = e.find("path")->as_string();
      if (p == "config.resolved.toml" || p == "scenario.resolved.toml") continue;
      external = p;
      e.set("sha256", sim::serial::Value::string("oops"));
      return;
    }
  });
  REQUIRE_FALSE(external.empty());
  const Run v = campaign_verified(file, root / "a", 2);
  INFO(dump(v.err));
  CHECK(v.outcome.exit_code == 0);
  // All three were run again: both resolved files and their entries are back, and every sha256 has its syntax.
  for (const path& run : {run1, run2, run9}) {
    INFO(run.filename().string());
    CHECK(std::filesystem::exists(run / "config.resolved.toml", ec));
    CHECK(std::filesystem::exists(run / "scenario.resolved.toml", ec));
    sim::serial::Value m = manifest_of_run(run);
    const sim::serial::Value* files = m.find("config")->find("files");
    REQUIRE(files != nullptr);
    REQUIRE(files->is_array());
    std::vector<std::string> paths;
    for (const sim::serial::Value& e : files->as_array()) {
      paths.push_back(e.find("path")->as_string());
      CHECK(sha256_syntax(e.find("sha256")->as_string()));
    }
    CHECK(std::count(paths.begin(), paths.end(), "config.resolved.toml") == 1);
    CHECK(std::count(paths.begin(), paths.end(), "scenario.resolved.toml") == 1);
    CHECK(std::count(paths.begin(), paths.end(), external) == 1);
  }
  CHECK(campaign_bytes(root / "a" / "LOOK-RESUME") == bytes_a);
}

TEST_CASE("Resume: a folder that has to be deleted and cannot be is an error, no run starts (CH12 Algorithm 12.2)",
          "[campaign][run]") {
  // The DONE of run 5 says ABORT_IO (an environment cause, rerun without --rerun-aborted) and a file of
  // its folder is held open without delete sharing, so the folder cannot be deleted. The old folder must not reach the
  // aggregation and the run cannot be made again: E-IO, exit code 1, no campaign-level file is rewritten.
  const path root = ctest::fresh("resume_delete");
  const path file = ctest::write_campaign(root, "look.toml", kLook);
  const Run a = campaign(file, root / "a", 2);
  INFO(dump(a.err));
  REQUIRE(a.outcome.aggregated);
  const path campaign_dir = root / "a" / "LOOK-RESUME";
  const path run5 = campaign_dir / "c00000" / "r00005";
  std::string done = ctest::read_text(run5 / "DONE");
  REQUIRE(done.rfind("status=OK\n", 0) == 0);
  done.replace(0, 9, "status=ABORT_IO");
  ctest::write_text(run5 / "DONE", done);
  const std::string batch_runs = ctest::read_text(campaign_dir / "batch_runs.csv");
  {
    std::ifstream held(run5 / "manifest.json", std::ios::binary);   // no FILE_SHARE_DELETE
    REQUIRE(held.good());
    const Run b = campaign(file, root / "a", 2);
    INFO(dump(b.err));
    CHECK(b.outcome.exit_code == 1);
    CHECK_FALSE(b.outcome.aggregated);
    CHECK(has_line(b.err, "E-IO RESUME_DELETE LOOK-RESUME/c00000/r00005"));
  }
  CHECK(ctest::read_text(campaign_dir / "batch_runs.csv") == batch_runs);
  // With the file released the resume deletes the folder and runs it again.
  const Run c = campaign(file, root / "a", 2);
  INFO(dump(c.err));
  CHECK(c.outcome.exit_code == 0);
  CHECK(ctest::read_text(run5 / "DONE").rfind("status=OK\n", 0) == 0);
}

TEST_CASE("A run that produced no folder of its own ends the campaign before the aggregation (AGGREGATE_DONE)",
          "[campaign][run]") {
  // With one worker, run 0 finishes, and a copy of its folder takes the place of run 1 before run 1
  // starts. run_one of run 1 then finds its folder taken (OUTPUT_EXISTS) and writes nothing; the copy must not be
  // aggregated as run 1.
  const path root = ctest::fresh("no_folder");
  const path file = ctest::write_campaign(root, "look.toml", kLook);
  const path cell = root / "out" / "LOOK-RESUME" / "c00000";
  const Run r = campaign(file, root / "out", 1, {}, nullptr, [&](std::int64_t c, std::uint32_t run, lg::RunStatus) {
    if (c == 0 && run == 0) {
      std::error_code ec;
      std::filesystem::copy(cell / "r00000", cell / "r00001", std::filesystem::copy_options::recursive, ec);
    }
  });
  INFO(dump(r.err));
  CHECK(r.outcome.exit_code == 1);
  CHECK_FALSE(r.outcome.aggregated);
  CHECK(has_line(r.err, "E-IO AGGREGATE_DONE LOOK-RESUME/c00000/r00001", "produced no run folder"));
  std::error_code ec;
  CHECK_FALSE(std::filesystem::exists(root / "out" / "LOOK-RESUME" / "batch_runs.csv", ec));
}

TEST_CASE("The worker pool: a thread that cannot be created stops the pool, the started threads are joined",
          "[campaign]") {
  // The third thread cannot be created. The two started workers see stop set and end; run_pool joins them
  // and reports two, so that the campaign ends with an error instead of destroying joinable threads.
  std::atomic<bool> stop{false};
  std::atomic<int> ended{0};
  int spawned = 0;
  const std::size_t started = cp::run_pool(4, stop, [&] {
    if (spawned == 2) throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    ++spawned;
    return std::thread([&] {
      while (!stop.load()) std::this_thread::yield();
      ended.fetch_add(1);
    });
  });
  CHECK(started == 2);
  CHECK(stop.load());
  CHECK(ended.load() == 2);
  // Without a failure every worker starts and the flag stays clear.
  std::atomic<bool> calm{false};
  std::atomic<int> ran{0};
  CHECK(cp::run_pool(3, calm, [&] { return std::thread([&] { ran.fetch_add(1); }); }) == 3);
  CHECK_FALSE(calm.load());
  CHECK(ran.load() == 3);
}
