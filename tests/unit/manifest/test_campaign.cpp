// SPDX-License-Identifier: MIT
// tests/unit/manifest/test_campaign.cpp: the campaign hash of TV-LOG-009 (CH12 12.10.4: record rho(0, 0), stream
// bytes, H_camp) and the campaign manifest of TV-LOG-010 (CH12 12.10.2) from typed inputs, with the digest
// invariance, the stage2 schema case and the warning templates.
#include <array>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/hash/sha256.hpp"
#include "log/manifest.hpp"
#include "log/manifest_campaign.hpp"
#include "manifest_test_util.hpp"

namespace {

using sim::serial::Value;
namespace lg = sim::log;

constexpr std::string_view kCampaignHash = "05061721f1a0d6486409d440aa872a7d06d547cb08106e169464abee6ef59e8b";

// The six runs of TV-LOG-009: result hash = SHA-256 of "run <c> <r>", (1, 1) ABORT_NUMERIC.
std::vector<lg::CampaignRun> tv009_runs() {
  std::vector<lg::CampaignRun> runs;
  for (std::int64_t c = 1; c >= 0; --c) {   // out of order on purpose: H_camp uses plan order
    for (std::uint32_t r = 0; r < 3; ++r) {
      lg::CampaignRun run;
      run.cell = c;
      run.run = r;
      run.stage = 1;
      run.status = c == 1 && r == 1 ? lg::RunStatus::ABORT_NUMERIC : lg::RunStatus::OK;
      run.result_hash = sim::hash::sha256("run " + std::to_string(c) + " " + std::to_string(r));
      runs.push_back(run);
    }
  }
  return runs;
}

lg::CampaignManifestInputs tv010_inputs() {
  const auto base = mt::tv006_inputs();
  lg::CampaignManifestInputs in;
  in.tool = base->tool;
  in.build = base->build;
  lg::CampaignDefinition& c = in.campaign;
  c.id = "SAMPLE-CAMP-1";
  c.file_sha256 = mt::example_hash("campaign file example");
  c.def_hash = mt::example_hash("campaign definition example");
  c.base_files = {{"scenarios/scn_arc_single.toml", mt::example_hash("base scenario example")}};
  c.master_seed = 20261023;
  c.cell_kind = "LOOK";
  c.run_index_base = 0;
  c.runs_per_cell = 3;
  c.runs_total = 3;
  c.log_level = lg::LogLevel::L1;
  c.detail_runs_per_cell = 2;
  const auto arm = [](std::string name, std::initializer_list<const char*> plugins) {
    Value list = Value::array();
    for (const char* p : plugins) list.push_back(Value::string(p));
    return lg::CampaignArm{std::move(name), {lg::CampaignSetItem{"policy.plugins", std::move(list)}}};
  };
  c.arms = {arm("EDF", {"ALG-EDF-v1"}), arm("EDF-WMDD", {"ALG-EDF-v1", "ALG-WMDD-v1"})};
  for (std::int64_t cell = 0; cell < 2; ++cell) {
    lg::CampaignCellRecord r;
    r.cell = cell;
    r.arm = cell == 0 ? "EDF" : "EDF-WMDD";
    r.config_hash = mt::example_hash("cell " + std::to_string(cell) + " configuration example");
    r.n_stage1 = 3;
    in.cells.push_back(std::move(r));
  }
  in.runs = tv009_runs();
  in.warnings = {lg::warn_aborted(1, 1)};
  in.batch_files = {
      {"batch_capacity.csv", 0, "1086ee87e6fec0bc1f5d1801d1ebc40f9dcaea722113986aa84fe7f2a34e8b24"},
      {"batch_cells.csv", 2, "2bd3c8ddd6beb608c2b83d861190e4d5c9bb9a5c13ef70525f32024e23eb7dd4"},
      {"batch_pairs.csv", 0, "05a923f675a7b93a9b9814529672fd837ee7ddee2407ea16f05f447cf0ff5f0d"},
      {"batch_runs.csv", 6, "94278bd2d844ab45a306170efebfd0fb8c232fbf571669158e7730e3323e7437"},
      {"batch_timeseries.csv", 0, "3ed21569bf229aeba0a2583f0f02f746ba1511dd50cb82663449e7d7d9779e15"}};
  in.env = {1, "example CPU string", "Windows 10.0.26100", "2026-10-23T00:00:00Z", "2026-10-23T00:00:30Z", 30.5, {}};
  return in;
}

}  // namespace

TEST_CASE("TV-LOG-009: record rho(0, 0), campaign stream bytes and H_camp (EQ-12-012)", "[manifest][TV-LOG-009]") {
  const std::vector<lg::CampaignRun> runs = tv009_runs();
  const lg::CampaignRun* first = nullptr;
  for (const lg::CampaignRun& r : runs) {
    if (r.cell == 0 && r.run == 0) first = &r;
  }
  REQUIRE(first != nullptr);
  const std::array<std::uint8_t, 43> rho = lg::campaign_record(*first);
  std::string hex;
  for (std::uint8_t b : rho) {
    static constexpr char kHex[] = "0123456789abcdef";
    hex += kHex[b >> 4];
    hex += kHex[b & 15u];
  }
  CHECK(hex == "00000000000000000101002486a04f6fbea13d89850cb04f2fb4536eb1927b466ad74a097ee9dd2c5c5b48");
  // frame("campaign/1") is 4 + 10 bytes, each record frame 4 + 43: 14 + 6 * 47 = 296 bytes.
  CHECK(4 + std::string_view("campaign/1").size() + runs.size() * (4 + rho.size()) == 296);
  CHECK(sim::hash::to_hex(lg::campaign_hash(runs)) == kCampaignHash);
  // A REJECTED run contributes 32 zero bytes whatever hash it carries.
  std::vector<lg::CampaignRun> rejected = runs;
  rejected[0].status = lg::RunStatus::REJECTED;
  const std::array<std::uint8_t, 43> z = lg::campaign_record(rejected[0]);
  for (std::size_t i = 11; i < z.size(); ++i) CHECK(z[i] == 0);
  CHECK(sim::hash::to_hex(lg::campaign_hash(rejected)) != kCampaignHash);
}

TEST_CASE("TV-LOG-010: the sample campaign manifest from typed inputs (CH12 12.10.2)", "[manifest][TV-LOG-010]") {
  const lg::CampaignManifestResult r = lg::write_campaign_manifest(tv010_inputs(), mt::campaign_schema());
  CHECK(r.schema_ok);
  INFO(r.failure_path);
  const std::string expected = mt::read_data("tv_log_010_campaign_manifest.json");
  REQUIRE(expected.size() == 4119);
  CHECK(r.bytes.size() == 4119);
  CHECK(mt::sha_hex(r.bytes) == "9e4c7e93f834f3fa8a70f813ab372bf910f12ba7453c843082f20c6eab374dc4");
  CHECK(r.bytes == expected);
  const Value m = mt::parse(r.bytes);
  CHECK(m.find("manifest_digest")->as_string() == "6195c9729fc825f87ade20575f28dbd4a3e3952573937232cd405eba0ed1f5db");
  CHECK(lg::manifest_digest(m) == m.find("manifest_digest")->as_string());
  CHECK(m.find("campaign_hash")->as_string() == kCampaignHash);
}

TEST_CASE("Campaign policy folders identify the build and leave the campaign hash unchanged", "[manifest][campaign]") {
  auto in = tv010_inputs();
  in.tool.policy_folders = mt::parse(R"([{"name":"sample","alg_ids":["ALG-A-v1"],
    "sha256":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef","commit":null,"dirty":null}])");
  const auto r = lg::write_campaign_manifest(in, mt::campaign_schema());
  REQUIRE(r.schema_ok);
  const Value m = mt::parse(r.bytes);
  CHECK(m.find("campaign_hash")->as_string() == kCampaignHash);
  REQUIRE(m.find("tool")->find("policy_folders"));
  CHECK(sim::serial::json_equal(*m.find("tool")->find("policy_folders"), in.tool.policy_folders));
  in.tool.policy_folders.as_array()[0].erase("dirty");
  CHECK_FALSE(lg::write_campaign_manifest(in, mt::campaign_schema()).schema_ok);
}

TEST_CASE("TV-LOG-010: env changes keep the digest; stage2 without criterion fails", "[manifest][TV-LOG-010]") {
  lg::CampaignManifestInputs in = tv010_inputs();
  in.env.threads = 8;
  in.env.wall_s = 1.25;
  const Value a = lg::build_campaign_manifest(in);
  CHECK(a.find("manifest_digest")->as_string() == "6195c9729fc825f87ade20575f28dbd4a3e3952573937232cd405eba0ed1f5db");

  in.stage2 = std::vector<lg::Stage2Cell>{{0, "POOLED", "UNDECIDED", 0.01, 0.2, 0, 7}};
  const lg::CampaignManifestResult ok = lg::write_campaign_manifest(in, mt::campaign_schema());
  CHECK(ok.schema_ok);
  Value v = lg::build_campaign_manifest(in);
  REQUIRE(v.find("stage2")->find("cells")->as_array()[0].erase("criterion"));
  CHECK_FALSE(mt::campaign_schema().validate(v).ok);
}

TEST_CASE("Campaign manifest: a value the writer refuses fails at its own pointer", "[manifest][campaign]") {
  lg::CampaignManifestInputs in = tv010_inputs();
  in.stage2 = std::vector<lg::Stage2Cell>{{0, "POOLED", "UNDECIDED", std::numeric_limits<double>::quiet_NaN(), 0.2, 0, 7}};
  lg::CampaignManifestResult r;
  REQUIRE_NOTHROW(r = lg::write_campaign_manifest(in, mt::campaign_schema()));
  CHECK_FALSE(r.schema_ok);
  CHECK(r.failure_path == "/stage2/cells/0/lower");
  const Value m = mt::parse(r.bytes);
  CHECK(m.find("stage2")->find("cells")->as_array()[0].find("lower")->is_null());
  CHECK(m.find("manifest_digest")->as_string() == lg::manifest_digest(m));
  // An invalid UTF-8 warning text later in the document does not move the pointer.
  in.warnings.push_back(lg::CampaignWarning{"W-ABORTED", 0, std::string("bad \xff")});
  r = lg::write_campaign_manifest(in, mt::campaign_schema());
  CHECK(r.failure_path == "/stage2/cells/0/lower");
  // With a finite bound the same inputs pass.
  in.warnings.pop_back();
  in.stage2->at(0).lower = 0.01;
  r = lg::write_campaign_manifest(in, mt::campaign_schema());
  CHECK(r.schema_ok);
  CHECK(r.failure_path.empty());
}

TEST_CASE("Campaign manifest: counts, excluded, reasons and the warning templates", "[manifest][campaign]") {
  lg::CampaignManifestInputs in = tv010_inputs();
  in.runs[0].status = lg::RunStatus::ABORT_PLUGIN;
  in.runs[1].exploratory_reasons = {"ORACLE", "DEFERRED_ITEM"};
  in.runs[2].exploratory_reasons = {"DEFERRED_ITEM", "UNKNOWN_KEYS_ALLOWED"};
  in.runs[3].exploratory_reasons = {"VALIDATION_VARIANT", "LATER_REASON", "EXPERIMENTAL_VARIANT"};
  in.mixed_build = true;
  const Value m = lg::build_campaign_manifest(in);
  CHECK(m.find("counts")->find("ABORT_PLUGIN")->as_int() == 1);
  CHECK(m.find("counts")->find("OK")->as_int() == 4);
  CHECK(m.find("excluded")->as_array().size() == 2);
  CHECK(m.find("excluded")->as_array()[0].find("cell")->as_int() == 1);   // (cell, run) order
  std::vector<std::string> reasons;
  for (const Value& t : m.find("exploratory_reasons")->as_array()) reasons.push_back(t.as_string());
  // Algorithm 12.3 order, a reason outside it after the eight, then the campaign reasons (CH12 12.10.2).
  CHECK(reasons == std::vector<std::string>{"DEFERRED_ITEM", "UNKNOWN_KEYS_ALLOWED", "ORACLE", "EXPERIMENTAL_VARIANT",
                                            "VALIDATION_VARIANT", "LATER_REASON", "MIXED_BUILD", "PLUGIN_ABORT"});
  CHECK(m.find("exploratory")->as_bool());

  CHECK(lg::warn_aborted(1, 1).message ==
        "W-ABORTED campaign:c1 n_abort = 1: stopped runs are left out of the cell estimates; decision limits count "
        "them with assumed outcomes; in pairs of stage-one runs the failure fraction counts all their targets as failed "
        "and the other metrics get no estimate");
  CHECK(lg::warn_campdup(4, "92a2c109186e52377af995eca4faa2175e58381b5ab7a629b4a7d672c452507e", 2).message ==
        "W-CAMPDUP campaign:c4 config_hash = 92a2c109186e5237: same configuration hash as cell 2");
  CHECK(lg::warn_emptycell(3).message == "W-EMPTYCELL campaign:c3 n_targets = 0: no evaluated target in the cell");
  CHECK(lg::warn_bootundef(0, 10, "DESC", "CLASS:aircraft", 7, 2000).message ==
        "W-BOOTUNDEF campaign:c0 e = 10: undefined bootstrap replicates 7 of 2000 in the DESC row of group "
        "CLASS:aircraft");
  CHECK(lg::warn_bootundef(2, 1, "DECISION", "ALL", std::nullopt, 9999).message ==
        "W-BOOTUNDEF campaign:c2 e = 1: no runs for the bootstrap in the DECISION row of group ALL");
  // A pair concerns two cells: its warning names both and is written with cell null.
  const lg::CampaignWarning pair = lg::warn_bootundef_pair(1, 0, 3, 124, 9999);
  CHECK(pair.code == "W-BOOTUNDEF");
  CHECK(pair.message ==
        "W-BOOTUNDEF campaign e = 3: undefined bootstrap replicates 124 of 9999 for the pair cell_a = 1, cell_b = 0; "
        "its paired interval is dropped");
  lg::CampaignManifestInputs paired = tv010_inputs();
  paired.warnings.push_back(pair);
  const lg::CampaignManifestResult with_pair = lg::write_campaign_manifest(paired, mt::campaign_schema());
  CHECK(with_pair.schema_ok);
  CHECK(mt::parse(with_pair.bytes).find("warnings")->as_array().back().find("cell")->is_null());
  const lg::CampaignWarning global = lg::campaign_warning("W-BOOTUNDEF", std::nullopt, "e", "1", "text");
  CHECK(global.message == "W-BOOTUNDEF campaign e = 1: text");
  CHECK_FALSE(global.cell.has_value());
}
