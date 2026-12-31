// SPDX-License-Identifier: MIT
// tests/unit/campaign/test_aggregate_tv.cpp: the CH12 12.10 vectors of the campaign aggregation (Algorithm 12.5):
// TV-LOG-009 (H_camp records, batch_runs.csv and batch_cells.csv blocks), TV-LOG-010 (the campaign manifest made from
// this aggregation's records, warnings and batch files, against tests/vectors/TV-LOG-010.toml) and TV-LOG-011
// (target-class DESC rows); the aggregation rules of 12.10.3 and 12.10.4 on synthetic cells and run folders.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "app/aggregate.hpp"
#include "core/records/codes.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"
#include "log/manifest.hpp"
#include "log/manifest_campaign.hpp"
#include "log/summary_rows.hpp"
#include "unit/campaign/campaign_test_util.hpp"

namespace cp = sim::app::campaign;
namespace lg = sim::log;
namespace st = sim::eval::stats;

namespace {

std::array<std::uint8_t, 32> hash_bytes(std::string_view text) { return sim::hash::sha256(text); }

// The cells of one CSV line (CH12 12.2.1: comma separator, no quotes).
std::vector<std::string> csv_cells(std::string_view line) {
  std::vector<std::string> out;
  std::size_t from = 0;
  for (;;) {
    const std::size_t comma = line.find(',', from);
    out.emplace_back(line.substr(from, comma == std::string_view::npos ? std::string_view::npos : comma - from));
    if (comma == std::string_view::npos) return out;
    from = comma + 1;
  }
}

cp::SummaryRow ratio_row(std::int64_t e, std::string metric, std::optional<double> a, std::optional<double> b,
                         std::int64_t n) {
  cp::SummaryRow r;
  r.e = e;
  r.metric = std::move(metric);
  r.group = "ALL";
  r.form = "RATIO";
  r.a = a;
  r.b = b;
  if (a && b) r.value = *a / *b;
  r.n = n;
  return r;
}

// The W-ABORTED text of cell 1 with one stopped run (CH12 12.10.2).
constexpr std::string_view kStoppedRuns =
    "W-ABORTED campaign:c1 n_abort = 1: stopped runs are left out of the cell estimates; decision limits count them "
    "with assumed outcomes; in pairs of stage-one runs the failure fraction counts all their targets as failed and "
    "the other metrics get no estimate";

cp::RunData run_of(std::int64_t cell, std::uint32_t run, lg::RunStatus status) {
  cp::RunData d;
  d.cell = cell;
  d.run = run;
  d.stage = 1;
  d.status = status;
  const std::string text = "run " + std::to_string(cell) + " " + std::to_string(run);
  d.result_hash = hash_bytes(text);
  d.result_hash_hex = ctest::sha256_hex(text);
  return d;
}

// The campaign of TV-LOG-009: LOOK cells 0 (arm EDF) and 1 (arm EDF-WMDD), runs 0 - 2, (1, 1) ABORT_NUMERIC,
// metric 1 only with 50 evaluated targets per OK run, intervals NONE.
cp::AggregateInput tv009_input() {
  cp::AggregateInput in;
  in.arms = {"EDF", "EDF-WMDD"};
  in.decision = false;
  in.params.master_seed = 20261023;
  in.intervals = false;
  in.stage1_runs = 3;
  for (std::int64_t c = 0; c < 2; ++c) {
    cp::CellSetup s;
    s.cell = c;
    s.arm = in.arms[static_cast<std::size_t>(c)];
    s.fixed_rows = {ratio_row(1, "FAIL_FRAC", std::nullopt, std::nullopt, 0)};
    in.cells.push_back(s);
  }
  const int failures[2][3] = {{2, 1, 3}, {5, -1, 4}};
  std::vector<cp::RunData> runs;
  for (std::int64_t c = 0; c < 2; ++c) {
    for (std::uint32_t r = 0; r < 3; ++r) {
      const int x = failures[c][r];
      cp::RunData d = run_of(c, r, x < 0 ? lg::RunStatus::ABORT_NUMERIC : lg::RunStatus::OK);
      d.summary = {x < 0 ? ratio_row(1, "FAIL_FRAC", std::nullopt, std::nullopt, 0)
                         : ratio_row(1, "FAIL_FRAC", static_cast<double>(x), 50.0, 50)};
      runs.push_back(std::move(d));
    }
  }
  // Workers finish in any order; the aggregation reads each cell in run order.
  std::swap(runs[1], runs[4]);
  std::swap(runs[0], runs[5]);
  in.load = cp::in_memory(std::move(runs));
  return in;
}

}  // namespace

TEST_CASE("TV-LOG-009: H_camp records and the batch_runs.csv / batch_cells.csv blocks (Algorithm 12.5)", "[campaign][tv]") {
  cp::AggregateInput in = tv009_input();
  const cp::AggregateResult r = cp::aggregate(in);

  REQUIRE(r.hash_runs.size() == 6);
  const auto rho = lg::campaign_record(r.hash_runs.front());
  std::string hex;
  for (const std::uint8_t b : rho) {
    constexpr char kHex[] = "0123456789abcdef";
    hex += kHex[b >> 4];
    hex += kHex[b & 15];
  }
  CHECK(hex == "00000000000000000101002486a04f6fbea13d89850cb04f2fb4536eb1927b466ad74a097ee9dd2c5c5b48");
  const auto h = lg::campaign_hash(r.hash_runs);
  CHECK(sim::hash::to_hex(h) == "05061721f1a0d6486409d440aa872a7d06d547cb08106e169464abee6ef59e8b");

  const cp::BatchText& runs = r.runs_csv;
  CHECK(runs.rows == 6);
  CHECK(runs.text ==
        "cell,run,stage,status,exploratory,result_hash16,e,metric,group,form,a,b,y,value,n\n"
        "0,0,1,OK,0,2486a04f6fbea13d,1,FAIL_FRAC,ALL,RATIO,2,50,,0.04,50\n"
        "0,1,1,OK,0,a68d78fd9962d153,1,FAIL_FRAC,ALL,RATIO,1,50,,0.02,50\n"
        "0,2,1,OK,0,575485de3ce1689f,1,FAIL_FRAC,ALL,RATIO,3,50,,0.06,50\n"
        "1,0,1,OK,0,652aaa27e2fa1a8d,1,FAIL_FRAC,ALL,RATIO,5,50,,0.1,50\n"
        "1,1,1,ABORT_NUMERIC,0,f6913ab78ad9fa62,1,FAIL_FRAC,ALL,RATIO,,,,,0\n"
        "1,2,1,OK,0,d76ed90b0970ff79,1,FAIL_FRAC,ALL,RATIO,4,50,,0.08,50\n");
  const cp::BatchText cells = cp::batch_cells_csv(r.cells);
  CHECK(cells.rows == 2);
  CHECK(cells.text ==
        "cell,arm,row_kind,e,metric,group,form,estimate,ci_lo,ci_hi,ci_method,ci_level,n_runs,n_targets,n_samples,"
        "n_ok,n_abort,n_rejected,stage_max,decision,exploratory,search_share_low\n"
        "0,EDF,DESC,1,FAIL_FRAC,ALL,RATIO,0.04,,,NONE,,3,150,150,3,0,0,1,,0,0\n"
        "1,EDF-WMDD,DESC,1,FAIL_FRAC,ALL,RATIO,0.09,,,NONE,,2,100,100,2,1,0,1,,0,0\n");
  // The stopped run is counted, not aggregated, and raises W-ABORTED once for its cell.
  REQUIRE(r.warnings.size() == 1);
  CHECK(r.warnings[0].message == kStoppedRuns);
}

namespace {

// The campaign manifest inputs of TV-LOG-010 (docs CH12 12.10.2) for the TV-LOG-009 aggregation r, without
// batch_files.
lg::CampaignManifestInputs tv010_inputs(const cp::AggregateInput& in, const cp::AggregateResult& r) {
  lg::CampaignManifestInputs m;
  m.tool = lg::ToolInfo{"PHAROS", "1.0.0", std::string("v1.0.0"), "0123456789abcdef0123456789abcdef01234567", false};
  m.build.config = "Release";
  m.build.msc_full_ver = "194435228";
  m.build.windows_sdk = "10.0.26100.0";
  m.build.crt_link = "STATIC";
  m.build.compile_options = "/std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus /O2 /Ob2 /MT";
  m.build.cmake_version = "3.31.6-msvc6";
  m.build.generator = "Ninja";
  m.build.exe_sha256 = "85ae151651f2a57f6e1584d3d5ea587a5dcde42245194623527729794bfeda80";
  lg::CampaignDefinition& d = m.campaign;
  d.id = "SAMPLE-CAMP-1";
  d.file_sha256 = ctest::sha256_hex("campaign file example");
  d.def_hash = ctest::sha256_hex("campaign definition example");
  d.base_files = {lg::FileDigest{"scenarios/scn_arc_single.toml", ctest::sha256_hex("base scenario example")}};
  d.master_seed = 20261023;
  d.cell_kind = "LOOK";
  d.run_index_base = 0;
  d.runs_per_cell = 3;
  d.runs_total = 3;
  d.log_level = lg::LogLevel::L1;
  d.detail_runs_per_cell = 2;
  auto plugins = [](std::initializer_list<const char*> ids) {
    sim::serial::Value a = sim::serial::Value::array();
    for (const char* id : ids) a.push_back(sim::serial::Value::string(id));
    return a;
  };
  d.arms = {lg::CampaignArm{"EDF", {lg::CampaignSetItem{"policy.plugins", plugins({"ALG-EDF-v1"})}}},
            lg::CampaignArm{"EDF-WMDD", {lg::CampaignSetItem{"policy.plugins", plugins({"ALG-EDF-v1", "ALG-WMDD-v1"})}}}};
  d.t1_double = false;
  for (std::int64_t c = 0; c < 2; ++c) {
    lg::CampaignCellRecord rec;
    rec.cell = c;
    rec.arm = in.arms[static_cast<std::size_t>(c)];
    rec.config_hash = ctest::sha256_hex("cell " + std::to_string(c) + " configuration example");
    rec.n_stage1 = 3;
    m.cells.push_back(rec);
  }
  m.runs = r.hash_runs;
  m.mixed_build = r.mixed_build;
  m.warnings = r.warnings;
  m.env = lg::CampaignEnv{1, "example CPU string", "Windows 10.0.26100", "2026-10-23T00:00:00Z", "2026-10-23T00:00:30Z",
                          30.5, {}};
  return m;
}

lg::CampaignManifestResult write_manifest(const lg::CampaignManifestInputs& m) {
  std::string err;
  const std::optional<sim::serial::JsonSchema> schema = lg::load_embedded_schema(lg::kCampaignManifestSchemaPath, &err);
  INFO(err);
  REQUIRE(schema.has_value());
  return lg::write_campaign_manifest(m, *schema);
}

// The expected values of the first case of tests/vectors/TV-LOG-010.toml ("campaign manifest file").
struct Tv010Expected {
  std::int64_t bytes = 0;
  std::string sha256;
  std::string manifest_digest;
  std::string manifest_file;   // case.input.manifest, relative to the tree
};

Tv010Expected tv010_expected() {
  const sim::serial::TomlParseResult tv =
      sim::serial::parse_toml(ctest::read_text(ctest::repo_root() / "tests" / "vectors" / "TV-LOG-010.toml"));
  REQUIRE(tv.ok());
  const sim::serial::TomlValue* cases = tv.root.find("case");
  REQUIRE(cases != nullptr);
  REQUIRE(cases->is_array());
  const sim::serial::TomlValue& first = cases->as_array().front();
  const sim::serial::TomlValue* name = first.find_path("name");
  REQUIRE(name != nullptr);
  REQUIRE(name->as_string() == "campaign manifest file");
  Tv010Expected x;
  x.bytes = first.find_path("expected.bytes")->as_int();
  x.sha256 = first.find_path("expected.sha256")->as_string();
  x.manifest_digest = first.find_path("expected.manifest_digest")->as_string();
  x.manifest_file = first.find_path("input.manifest")->as_string();
  return x;
}

}  // namespace

TEST_CASE("TV-LOG-010: the campaign manifest of the TV-LOG-009 campaign from this aggregation", "[campaign][tv]") {
  const cp::AggregateInput in = tv009_input();
  const cp::AggregateResult r = cp::aggregate(in);
  lg::CampaignManifestInputs m = tv010_inputs(in, r);
  // TV-LOG-010 pins the 15-column header. Verify the full extension before writing the vector's manifest.
  auto capacity = cp::batch_capacity_csv(r.capacity);
  const std::string suffix = ",search_share_low";
  REQUIRE(capacity.text.ends_with(suffix + "\n"));
  capacity.text.erase(capacity.text.size() - suffix.size() - 1, suffix.size());
  const std::pair<const char*, cp::BatchText> files[] = {{"batch_capacity.csv", capacity},
                                                         {"batch_cells.csv", cp::batch_cells_csv(r.cells)},
                                                         {"batch_pairs.csv", cp::batch_pairs_csv(r.pairs)},
                                                         {"batch_runs.csv", r.runs_csv},
                                                         {"batch_timeseries.csv", cp::batch_timeseries_csv(r.timeseries)}};
  for (const auto& [name, text] : files) {
    m.batch_files.push_back(lg::BatchFile{name, text.rows, ctest::sha256_hex(text.text)});
  }
  const lg::CampaignManifestResult out = write_manifest(m);
  REQUIRE(out.schema_ok);
  // The vector: file size, file SHA-256 and manifest_digest of its first case.
  const Tv010Expected want = tv010_expected();
  CHECK(static_cast<std::int64_t>(out.bytes.size()) == want.bytes);
  CHECK(ctest::sha256_hex(out.bytes) == want.sha256);
  CHECK(out.bytes.find("\"manifest_digest\": \"" + want.manifest_digest + "\"") != std::string::npos);
  // The vector's manifest file byte for byte, and its batch_files table entry by entry.
  const std::string data = ctest::read_text(ctest::repo_root() / ctest::fs::path(want.manifest_file));
  CHECK(out.bytes == data);
  const sim::serial::JsonParseResult json = sim::serial::parse_json(data);
  REQUIRE(json.ok);
  const sim::serial::Value* table = json.value.find("batch_files");
  REQUIRE(table != nullptr);
  REQUIRE(table->as_array().size() == m.batch_files.size());
  for (std::size_t i = 0; i < m.batch_files.size(); ++i) {
    const sim::serial::Value& e = table->as_array()[i];
    INFO(m.batch_files[i].path);
    CHECK(e.find("path")->as_string() == m.batch_files[i].path);
    CHECK(e.find("rows")->as_int() == m.batch_files[i].rows);
    CHECK(e.find("sha256")->as_string() == m.batch_files[i].sha256);
  }
}

TEST_CASE("TV-LOG-010: the manifest writer on the vector's batch_files table (CH12 12.10.2)", "[campaign][tv]") {
  const cp::AggregateInput in = tv009_input();
  const cp::AggregateResult r = cp::aggregate(in);
  lg::CampaignManifestInputs m = tv010_inputs(in, r);
  // The batch_files table of docs CH12 12.10.2 TV-LOG-010, supplied to the writer.
  const std::tuple<const char*, std::int64_t, const char*> table[] = {
      {"batch_capacity.csv", 0, "1086ee87e6fec0bc1f5d1801d1ebc40f9dcaea722113986aa84fe7f2a34e8b24"},
      {"batch_cells.csv", 2, "2bd3c8ddd6beb608c2b83d861190e4d5c9bb9a5c13ef70525f32024e23eb7dd4"},
      {"batch_pairs.csv", 0, "05a923f675a7b93a9b9814529672fd837ee7ddee2407ea16f05f447cf0ff5f0d"},
      {"batch_runs.csv", 6, "94278bd2d844ab45a306170efebfd0fb8c232fbf571669158e7730e3323e7437"},
      {"batch_timeseries.csv", 0, "3ed21569bf229aeba0a2583f0f02f746ba1511dd50cb82663449e7d7d9779e15"}};
  for (const auto& [name, rows, sha] : table) m.batch_files.push_back(lg::BatchFile{name, rows, sha});
  const lg::CampaignManifestResult out = write_manifest(m);
  REQUIRE(out.schema_ok);
  CHECK(out.bytes.size() == 4119);
  CHECK(ctest::sha256_hex(out.bytes) == "9e4c7e93f834f3fa8a70f813ab372bf910f12ba7453c843082f20c6eab374dc4");
  CHECK(out.bytes.find("\"manifest_digest\": \"6195c9729fc825f87ade20575f28dbd4a3e3952573937232cd405eba0ed1f5db\"") !=
        std::string::npos);
}

namespace {

// TV-LOG-011 (docs CH12 12.10.4; tools/python/ch12/tv_log.py, TV011): six targets.csv rows of the two OK runs of
// one cell, evaluation.acc.sample_set = MAINTAINED. Columns: run, TargetId, class_id, weight, state, n_acc,
// sse_pos_m2; the last two columns (sse_pos_man0_m2, n_acc_man0) are the inputs of the separate metric-13 case.
struct Tv011Row {
  std::uint32_t run;
  std::uint32_t id;
  const char* cls;
  double weight;
  st::TargetState state;
  std::int64_t n_acc;
  double sse;
  double sse_man0;
  std::int64_t n_acc_man0;
};
constexpr st::TargetState kFailed = st::TargetState::kFailed;
constexpr st::TargetState kCensored = st::TargetState::kCensored;
constexpr Tv011Row kTv011[] = {
    {0, 0, "aircraft", 1.0, kCensored, 4, 100.0, 30.0, 1},
    {0, 1, "aircraft", 1.0, kFailed, 3, 900.0, 0.0, 0},
    {0, 2, "aircraft_w2", 2.0, kCensored, 5, 50.0, 20.0, 2},
    {1, 0, "aircraft", 1.0, kCensored, 2, 40.0, 0.0, 0},
    {1, 1, "aircraft", 1.0, kCensored, 6, 60.0, 15.0, 2},
    {1, 2, "aircraft_w2", 2.0, kFailed, 1, 10.0, 0.0, 0},
};

cp::SummaryRow fixed_row(std::int64_t e, std::string metric, std::string form) {
  cp::SummaryRow r;
  r.e = e;
  r.metric = std::move(metric);
  r.group = "ALL";
  r.form = std::move(form);
  return r;
}

// The cell of TV-LOG-011 with the given fixed rows (metrics 1, 8, 10, 13). The ALL rows of a run are the per-target
// terms of stats::target_term summed over its rows in ascending TargetId: 1 failed / eligible, 8 the weights of the
// censored rows, 10 sse_pos_m2 / n_acc of the censored rows, 13 the non-manoeuvre part (sse - sse_man0) /
// (n_acc - n_acc_man0) of the censored rows.
cp::AggregateInput tv011_input(const std::vector<cp::SummaryRow>& fixed) {
  cp::AggregateInput in;
  in.arms = {"EDF"};
  in.decision = false;
  in.params.master_seed = 20261023;
  in.intervals = false;
  in.stage1_runs = 2;
  cp::CellSetup s;
  s.cell = 0;
  s.arm = "EDF";
  s.acc = st::AccSampleSet::kMaintained;
  s.fixed_rows = fixed;
  in.cells.push_back(s);
  std::vector<cp::RunData> runs;
  for (std::uint32_t run = 0; run < 2; ++run) {
    cp::RunData d = run_of(0, run, lg::RunStatus::OK);
    double fails = 0.0, rows = 0.0, y = 0.0, a10 = 0.0, b10 = 0.0, a13 = 0.0, b13 = 0.0;
    for (const Tv011Row& t : kTv011) {
      if (t.run != run) continue;
      st::TargetRow row;
      row.target_id = t.id;
      row.class_id = t.cls;
      row.weight = t.weight;
      row.state = t.state;
      row.n_acc = t.n_acc;
      row.sse_pos_m2 = t.sse;
      row.sse_pos_man_m2 = {t.sse_man0};
      row.sse_vel_man_m2ps2 = {0.0};
      row.n_acc_man = {t.n_acc_man0};
      d.targets.push_back(row);
      rows += 1.0;
      if (t.state == kFailed) {
        fails += 1.0;
        continue;
      }
      y += t.weight;
      a10 += t.sse;
      b10 += static_cast<double>(t.n_acc);
      a13 += t.sse - t.sse_man0;
      b13 += static_cast<double>(t.n_acc - t.n_acc_man0);
    }
    for (const cp::SummaryRow& f : fixed) {
      cp::SummaryRow m = f;
      if (*f.e == 1) {
        m = ratio_row(1, f.metric, fails, rows, static_cast<std::int64_t>(rows));
      } else if (*f.e == 8) {
        m.y = y;
        m.value = y;
        m.n = 1;
      } else {
        m.a = *f.e == 10 ? a10 : a13;
        m.b = *f.e == 10 ? b10 : b13;
        m.value = std::sqrt(*m.a / *m.b);
        m.n = static_cast<std::int64_t>(*m.b);
      }
      d.summary.push_back(m);
    }
    runs.push_back(std::move(d));
  }
  in.load = cp::in_memory(std::move(runs));
  return in;
}

constexpr const char* kCellsHeader =
    "cell,arm,row_kind,e,metric,group,form,estimate,ci_lo,ci_hi,ci_method,ci_level,n_runs,n_targets,n_samples,n_ok,"
    "n_abort,n_rejected,stage_max,decision,exploratory,search_share_low\n";

double real_of(const char* text) { return std::strtod(text, nullptr); }

}  // namespace

TEST_CASE("TV-LOG-011: the nine class-aggregation rows of CH12 12.10.4 (metrics 1, 8, 10)", "[campaign][tv]") {
  const cp::AggregateResult r = cp::aggregate(tv011_input(
      {fixed_row(1, "FAIL_FRAC", "RATIO"), fixed_row(8, "W_SUCCESS_SUM", "MEAN"), fixed_row(10, "RMSE_POS_M", "RMS")}));
  const cp::BatchText cells = cp::batch_cells_csv(r.cells);
  // The estimates, written out from the six rows (run 0 then run 1, TargetId order; MAINTAINED: censored rows only
  // for 8 and 10; 1 counts every eligible row). The literals are the shortest round-trip texts of CH12 12.2.2.
  //   ALL          1: (1 + 1) / (3 + 3)           8: ((1 + 2) + (1 + 1)) / 2   10: sqrt((100 + 50 + 40 + 60) / (4 + 5 + 2 + 6))
  //   aircraft     1: (1 + 0) / (2 + 2)           8: (1 + (1 + 1)) / 2         10: sqrt((100 + 40 + 60) / (4 + 2 + 6))
  //   aircraft_w2  1: (0 + 1) / (1 + 1)           8: (2 + 0) / 2               10: sqrt(50 / 5)
  CHECK(real_of("0.3333333333333333") == (1.0 + 1.0) / (3.0 + 3.0));
  CHECK(real_of("2.5") == ((1.0 + 2.0) + (1.0 + 1.0)) / 2.0);
  CHECK(real_of("3.834824944236852") == std::sqrt((100.0 + 50.0 + 40.0 + 60.0) / (4.0 + 5.0 + 2.0 + 6.0)));
  CHECK(real_of("0.25") == (1.0 + 0.0) / (2.0 + 2.0));
  CHECK(real_of("1.5") == (1.0 + (1.0 + 1.0)) / 2.0);
  CHECK(real_of("4.08248290463863") == std::sqrt((100.0 + 40.0 + 60.0) / (4.0 + 2.0 + 6.0)));
  CHECK(real_of("0.5") == (0.0 + 1.0) / (1.0 + 1.0));
  CHECK(real_of("1") == (2.0 + 0.0) / 2.0);
  CHECK(real_of("3.1622776601683795") == std::sqrt(50.0 / 5.0));
  // n_targets: the evaluated rows (6, class 4 and 2); n_samples: rows for RATIO, defined runs for MEAN, the sample
  // count b for RMS (17, 12, 5).
  const std::string expected = std::string(kCellsHeader) +
                               "0,EDF,DESC,1,FAIL_FRAC,ALL,RATIO,0.3333333333333333,,,NONE,,2,6,6,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,8,W_SUCCESS_SUM,ALL,MEAN,2.5,,,NONE,,2,6,2,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,10,RMSE_POS_M,ALL,RMS,3.834824944236852,,,NONE,,2,6,17,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,1,FAIL_FRAC,CLASS:aircraft,RATIO,0.25,,,NONE,,2,4,4,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,8,W_SUCCESS_SUM,CLASS:aircraft,MEAN,1.5,,,NONE,,2,4,2,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,10,RMSE_POS_M,CLASS:aircraft,RMS,4.08248290463863,,,NONE,,2,4,12,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,1,FAIL_FRAC,CLASS:aircraft_w2,RATIO,0.5,,,NONE,,2,2,2,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,8,W_SUCCESS_SUM,CLASS:aircraft_w2,MEAN,1,,,NONE,,2,2,2,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,10,RMSE_POS_M,CLASS:aircraft_w2,RMS,3.1622776601683795,,,NONE,,2,2,5,2,0,0,1,,0,0\n";
  CHECK(cells.text == expected);
  CHECK(cells.rows == 9);
}

TEST_CASE("CH12 12.10.4: class rows of the non-manoeuvre RMSE, metric 13 (a_i = sse_pos_m2 - sse_pos_man0_m2)",
          "[campaign]") {
  const cp::AggregateResult r =
      cp::aggregate(tv011_input({fixed_row(1, "FAIL_FRAC", "RATIO"), fixed_row(13, "RMSE_POS_NOMAN0_M", "RMS")}));
  // Censored rows only (MAINTAINED); a_i and b_i per row, summed by TargetId within a run, then by run:
  //   ALL          sqrt(((100 - 30) + (50 - 20) + (40 - 0) + (60 - 15)) / ((4 - 1) + (5 - 2) + (2 - 0) + (6 - 2)))
  //   aircraft     sqrt(((100 - 30) + (40 - 0) + (60 - 15)) / ((4 - 1) + (2 - 0) + (6 - 2)))
  //   aircraft_w2  sqrt((50 - 20) / (5 - 2))
  CHECK(real_of("3.926406329796582") == std::sqrt((70.0 + 30.0 + 40.0 + 45.0) / (3.0 + 3.0 + 2.0 + 4.0)));
  CHECK(real_of("4.14996653266291") == std::sqrt((70.0 + 40.0 + 45.0) / (3.0 + 2.0 + 4.0)));
  CHECK(real_of("3.1622776601683795") == std::sqrt(30.0 / 3.0));
  const std::string expected = std::string(kCellsHeader) +
                               "0,EDF,DESC,1,FAIL_FRAC,ALL,RATIO,0.3333333333333333,,,NONE,,2,6,6,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,13,RMSE_POS_NOMAN0_M,ALL,RMS,3.926406329796582,,,NONE,,2,6,12,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,1,FAIL_FRAC,CLASS:aircraft,RATIO,0.25,,,NONE,,2,4,4,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,13,RMSE_POS_NOMAN0_M,CLASS:aircraft,RMS,4.14996653266291,,,NONE,,2,4,9,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,1,FAIL_FRAC,CLASS:aircraft_w2,RATIO,0.5,,,NONE,,2,2,2,2,0,0,1,,0,0\n"
                               "0,EDF,DESC,13,RMSE_POS_NOMAN0_M,CLASS:aircraft_w2,RMS,3.1622776601683795,,,NONE,,2,2,3,2,0,0,1,,0,0\n";
  CHECK(cp::batch_cells_csv(r.cells).text == expected);
}

TEST_CASE("Environment-caused stops of CH12 12.1.3", "[campaign]") {
  CHECK(cp::environment_stop(lg::RunStatus::ABORT_IO, "MANIFEST_SCHEMA"));
  CHECK(cp::environment_stop(lg::RunStatus::ABORT_USER, "STOP_USER"));
  for (const char* rule : {"MEMORY", "INTERNAL", "MXCSR_START", "MXCSR_ENGINE", "MXCSR_END"})
    CHECK(cp::environment_stop(lg::RunStatus::ABORT_RESOURCE, rule));
  CHECK_FALSE(cp::environment_stop(lg::RunStatus::ABORT_RESOURCE, "QUEUE_LIMIT"));
  CHECK_FALSE(cp::environment_stop(lg::RunStatus::ABORT_NUMERIC, "NONFINITE"));
  CHECK_FALSE(cp::environment_stop(lg::RunStatus::ABORT_PLUGIN, "MXCSR_PLUGIN"));
  CHECK_FALSE(cp::environment_stop(lg::RunStatus::OK, ""));
}

TEST_CASE("DONE parsing (CH12 12.1.3)", "[campaign]") {
  const std::string h(64, 'a');
  const auto ok = cp::parse_done("status=OK\nresult_hash=" + h + "\nmanifest_sha256=" + h + "\n");
  REQUIRE(ok);
  CHECK(ok->status == lg::RunStatus::OK);
  CHECK(cp::parse_done("status=REJECTED\nresult_hash=\nmanifest_sha256=" + h + "\n"));
  CHECK_FALSE(cp::parse_done("status=OK\nresult_hash=0123456789abcdef\nmanifest_sha256=" + h + "\n"));   // 16 digits
  CHECK_FALSE(cp::parse_done("status=OK\nresult_hash=" + h + "\nmanifest_sha256=" + h));          // no final LF
  CHECK_FALSE(cp::parse_done("status=DONE\nresult_hash=" + h + "\nmanifest_sha256=" + h + "\n"));
  CHECK_FALSE(cp::parse_done("status=REJECTED\nresult_hash=" + h + "\nmanifest_sha256=" + h + "\n"));
  CHECK_FALSE(cp::parse_done("status=OK\nresult_hash=" + h + "\nmanifest_sha256=" + h + "\nextra\n"));
}

namespace {

// A DECISION campaign of 2 arms x 2 values of n (EQ-10-020: cell = 2 * arm + i_n) with 10 targets per run, metrics
// 1, 3 and 10, three runs per cell; cell 3 has a REJECTED run and cell 1 a deterministic stop.
cp::AggregateInput decision_input() {
  cp::AggregateInput in;
  in.axis_sizes = {2};
  in.arms = {"A", "B"};
  in.decision = true;
  in.params.master_seed = 99;
  in.params.n_boot = 999;
  in.capacity = cp::CapacityAxis{0, {10, 20}};
  in.pairs = {cp::PairDecl{"H-1", "A", {"B"}, {1, 10}}};
  in.stage1_runs = 3;
  cp::SummaryRow e10 = ratio_row(10, "RMSE_POS_M", std::nullopt, std::nullopt, 0);
  e10.form = "RMS";
  const std::vector<cp::SummaryRow> rows = {ratio_row(1, "FAIL_FRAC", std::nullopt, std::nullopt, 0),
                                            ratio_row(3, "FAIL_F1_FRAC", std::nullopt, std::nullopt, 0), e10};
  for (std::int64_t c = 0; c < 4; ++c) {
    cp::CellSetup s;
    s.cell = c;
    s.arm = in.arms[static_cast<std::size_t>(c / 2)];
    s.axis_index = {static_cast<std::size_t>(c % 2)};
    s.fixed_rows = rows;
    in.cells.push_back(s);
  }
  std::vector<cp::RunData> runs;
  for (std::int64_t c = 0; c < 4; ++c) {
    for (std::uint32_t r = 0; r < 3; ++r) {
      lg::RunStatus status = lg::RunStatus::OK;
      if (c == 1 && r == 2) status = lg::RunStatus::ABORT_NUMERIC;
      if (c == 3 && r == 1) status = lg::RunStatus::REJECTED;
      cp::RunData d = run_of(c, r, status);
      d.n_max = 10;
      d.n_max_class["aircraft"] = 10;
      if (status == lg::RunStatus::REJECTED) {
        d.result_hash = {};
        d.result_hash_hex.clear();
      } else if (status == lg::RunStatus::OK) {
        double fails = 0.0, a10 = 0.0, b10 = 0.0;
        for (std::uint32_t t = 0; t < 10; ++t) {
          st::TargetRow row;
          row.target_id = 65536 + t;
          row.class_id = "aircraft";
          const bool failed = t < static_cast<std::uint32_t>(c + r) % 3;
          row.state = failed ? st::TargetState::kFailed : st::TargetState::kCensored;
          row.cause = failed ? st::Cause::kF1 : st::Cause::kNone;
          row.n_acc = 5;
          row.sse_pos_m2 = 100.0 * (1 + t + c);
          d.targets.push_back(row);
          if (failed) fails += 1.0;
          else {
            a10 += row.sse_pos_m2;
            b10 += 5.0;
          }
        }
        cp::SummaryRow m10 = e10;
        m10.a = a10;
        m10.b = b10;
        m10.n = static_cast<std::int64_t>(b10);
        d.summary = {ratio_row(1, "FAIL_FRAC", fails, 10.0, 10), ratio_row(3, "FAIL_F1_FRAC", fails, 10.0, 10), m10};
      } else {
        d.summary = rows;
      }
      runs.push_back(std::move(d));
    }
  }
  in.load = cp::in_memory(std::move(runs));
  return in;
}

}  // namespace

TEST_CASE("Decision, capacity and pair rows of Algorithm 12.5 on a synthetic DECISION campaign", "[campaign]") {
  const cp::AggregateInput in = decision_input();
  const cp::AggregateResult r = cp::aggregate(in);
  const std::vector<std::string> cells = ctest::lines_of(cp::batch_cells_csv(r.cells).text);
  INFO(cp::batch_cells_csv(r.cells).text);
  // Per cell: 3 summary DESC rows, then the class rows of the target-level metrics 1, 3, 10, then for metrics 1 and 3
  // the DECISION rows ALL, CLASS:aircraft, PER_CLASS_MAX.
  CHECK(cells.size() == 1 + 4 * (3 + 3 + 6));
  CHECK(cells[1].rfind("0,A,DESC,1,FAIL_FRAC,ALL,RATIO,", 0) == 0);
  CHECK(cells[4].rfind("0,A,DESC,1,FAIL_FRAC,CLASS:aircraft,RATIO,", 0) == 0);
  CHECK(cells[7].rfind("0,A,DECISION,1,FAIL_FRAC,ALL,RATIO,", 0) == 0);
  CHECK(cells[7].find(",DEC_MAX,0.975,") != std::string::npos);   // multi-target cell, a_s = alpha / 2
  CHECK(cells[9].rfind("0,A,DECISION,1,FAIL_FRAC,PER_CLASS_MAX,RATIO,", 0) == 0);
  // Cell 1: the stopped run is imputed in the DECISION rows (n_runs 3), not in the DESC rows (n_runs 2).
  CHECK(cells[13].rfind("1,A,DESC,1,FAIL_FRAC,ALL,RATIO,", 0) == 0);
  CHECK(cells[13].find(",2,20,20,2,1,0,1,,0") != std::string::npos);
  CHECK(cells[19].rfind("1,A,DECISION,1,FAIL_FRAC,ALL,RATIO,", 0) == 0);
  CHECK(cells[19].find(",3,30,") != std::string::npos);
  // Cell 3 has a REJECTED run: INVALID decision rows.
  for (std::size_t i = 37 + 6; i < 37 + 12; ++i) CHECK(cells[i].find(",INVALID,") != std::string::npos);
  REQUIRE(r.decisions.size() == 4);
  CHECK(r.decisions[3].decision == st::Decision::kInvalid);
  CHECK(r.decisions[1].n_stopped == 1);
  // batch_runs.csv: the REJECTED run has the fixed rows without values.
  const std::string& runs = r.runs_csv.text;
  CHECK(runs.find("3,1,1,REJECTED,0,,1,FAIL_FRAC,ALL,RATIO,,,,,0\n") != std::string::npos);
  CHECK(runs.find("3,1,1,REJECTED,0,,10,RMSE_POS_M,ALL,RMS,,,,,0\n") != std::string::npos);
  // batch_capacity.csv: per arm (cap 0 - 3: A, 4 - 7: B) the (e, criterion) order of 12.10.3, n ascending.
  const std::vector<std::string> cap = ctest::lines_of(cp::batch_capacity_csv(r.capacity).text);
  REQUIRE(cap.size() == 1 + 8 * 2);
  CHECK(cap[1].rfind("0,A,1,POOLED,10,0,", 0) == 0);
  CHECK(cap[2].rfind("0,A,1,POOLED,20,1,", 0) == 0);
  CHECK(cap[3].rfind("1,A,1,PER-CLASS-MAX,10,0,", 0) == 0);
  CHECK(cap[5].rfind("2,A,3,POOLED,10,0,", 0) == 0);
  CHECK(cap[9].rfind("4,B,1,POOLED,10,2,", 0) == 0);
  CHECK(cap[10].find(",INVALID,") != std::string::npos);   // cell 3
  // batch_pairs.csv: arm B against base A at equal n, metrics in listed order.
  const std::vector<std::string> pairs = ctest::lines_of(cp::batch_pairs_csv(r.pairs).text);
  REQUIRE(pairs.size() == 1 + 4);
  CHECK(pairs[0] ==
        "hypothesis,cell_a,cell_b,e,metric,form,n_common,n_surv,diff,ci_lo,ci_hi,ci_method,ci_level,p,exploratory,r_ab,"
        "n_abort,comparable");
  CHECK(pairs[1].rfind("H-1,2,0,1,FAIL_FRAC,RATIO,3,", 0) == 0);
  CHECK(pairs[2].rfind("H-1,2,0,10,RMSE_POS_M,RMS,3,25,", 0) == 0);   // n_surv: 8 + 9 + 8 common survivors
  // Cell 3's REJECTED run 1 leaves the common runs 0 and 2; the stopped run of cell 1 is a stopped pair (n_abort,
  // column 17). No search share is declared (rho_s = 0) and metrics 1 and 10 are no deadline metrics: comparable.
  CHECK(pairs[3].rfind("H-1,3,1,1,FAIL_FRAC,RATIO,1,", 0) == 0);
  for (std::size_t i = 1; i < pairs.size(); ++i) {
    const std::vector<std::string> f = csv_cells(pairs[i]);
    REQUIRE(f.size() == 18);
    CHECK(f[16] == (i >= 3 ? "1" : "0"));
    CHECK(f[17] == "1");
  }
  // W-ABORTED for cell 1.
  REQUIRE_FALSE(r.warnings.empty());
  CHECK(r.warnings[0].message == kStoppedRuns);
}

namespace {

// One cell of the search-share and comparable cases: declared rho_s, the run values of metrics 38 and 39 (nullopt:
// undefined in every run), the ratios a / 10 of metrics 84 - 86, and the L1 identity of the cell's arm.
struct ShareCell {
  double rho_s = 0.0;
  std::optional<double> y38, y39;
  double gate84 = 0.0, gate85 = 0.0, gate86 = 0.0;
  std::string l1 = "EDF";
  double f3 = 0., discarded = 0.;
};

cp::SummaryRow mean_row(std::int64_t e, std::string metric, std::optional<double> y) {
  cp::SummaryRow r;
  r.e = e;
  r.metric = std::move(metric);
  r.group = "ALL";
  r.form = "MEAN";
  r.y = y;
  r.value = y;
  r.n = y ? 1 : 0;
  return r;
}

// A LOOK campaign of the two arms A (cell 0) and B (cell 1), two OK runs per cell with 10 evaluated targets, the
// summary values used by the comparison checks, and one [[pair]] B against base A over the given metrics.
cp::AggregateInput share_input(const ShareCell& a, const ShareCell& b, std::vector<std::int64_t> metrics) {
  cp::AggregateInput in;
  in.arms = {"A", "B"};
  in.decision = false;
  in.params.master_seed = 5;
  in.intervals = false;
  in.stage1_runs = 2;
  in.pairs = {cp::PairDecl{"H-S", "A", {"B"}, std::move(metrics)}};
  const ShareCell* cells[] = {&a, &b};
  std::vector<cp::RunData> runs;
  for (std::int64_t c = 0; c < 2; ++c) {
    const ShareCell& x = *cells[c];
    cp::SummaryRow count;
    count.metric = "N_JOBS_DISCARDED";
    count.group = "KIND_TRACK";
    count.form = "COUNT";
    count.value = x.discarded;
    auto other = count;
    other.group = "KIND_SEARCH";
    other.value = 1.;
    const std::vector<cp::SummaryRow> rows = {
        ratio_row(1, "FAIL_FRAC", 1.0, 10.0, 10),
        ratio_row(6, "FAIL_F3_FRAC", x.f3, 10.0, 10),
        ratio_row(7, "TSR_DL_FRAC", 9., 10., 10),
        mean_row(42, "U_NOM_MEAN_FRAC", 0.4),
        mean_row(43, "U_NOM_END_FRAC", 0.3),
        count, other,
        ratio_row(27, "DEADLINE_MISS_FRAC", 0.0, 40.0, 40),
        mean_row(38, "OCC_SEARCH_FRAC", x.y38),
        mean_row(39, "OCC_RESERVED_FRAC", x.y39),
        ratio_row(83, "DEADLINE_MISS_REQ_FRAC", 0.0, 40.0, 40),
        ratio_row(84, "DEADLINE_POSTPONED_FRAC", x.gate84 * 10.0, 10.0, 10),
        ratio_row(85, "CANCEL_BEFORE_DEADLINE_FRAC", x.gate85 * 10.0, 10.0, 10),
        ratio_row(86, "DEADLINE_NONIMPLICIT_FRAC", x.gate86 * 10.0, 10.0, 10)};
    cp::CellSetup s;
    s.cell = c;
    s.arm = in.arms[static_cast<std::size_t>(c)];
    s.rho_s = x.rho_s;
    for (cp::SummaryRow f : rows) {
      f.a.reset();
      f.b.reset();
      f.y.reset();
      f.value.reset();
      f.n = 0;
      s.fixed_rows.push_back(f);
    }
    in.cells.push_back(s);
    for (std::uint32_t r = 0; r < 2; ++r) {
      cp::RunData d = run_of(c, r, lg::RunStatus::OK);
      d.l1_identity = x.l1;
      d.summary = rows;
      runs.push_back(std::move(d));
    }
  }
  in.load = cp::in_memory(std::move(runs));
  return in;
}

// Column 22 of every batch_cells.csv row of a cell, and column 18 of the batch_pairs.csv rows in metric order.
std::vector<std::string> share_column(const cp::AggregateResult& r, std::int64_t cell) {
  std::vector<std::string> out;
  const std::vector<std::string> lines = ctest::lines_of(cp::batch_cells_csv(r.cells).text);
  for (std::size_t i = 1; i < lines.size(); ++i) {
    const std::vector<std::string> f = csv_cells(lines[i]);
    REQUIRE(f.size() == 22);
    if (f[0] == std::to_string(cell)) out.push_back(f[21]);
  }
  return out;
}

std::vector<std::string> comparable_column(const cp::AggregateResult& r) {
  std::vector<std::string> out;
  const std::vector<std::string> lines = ctest::lines_of(cp::batch_pairs_csv(r.pairs).text);
  for (std::size_t i = 1; i < lines.size(); ++i) {
    const std::vector<std::string> f = csv_cells(lines[i]);
    REQUIRE(f.size() == 18);
    out.push_back(f[17]);
  }
  return out;
}

}  // namespace

TEST_CASE("Every capacity point carries its own search flag, including a shortfall below the last load", "[campaign]") {
  auto in = decision_input();
  for (auto& c : in.cells) {
    c.rho_s = 0.5;
    c.fixed_rows.push_back(mean_row(38, "OCC_SEARCH_FRAC", {}));
    c.fixed_rows.push_back(mean_row(39, "OCC_RESERVED_FRAC", {}));
  }
  // The boundary cells have two OK runs, so averaging preserves 0.495 exactly.
  const auto load = in.load;
  in.load = [load](std::int64_t cell) {
    auto runs = load(cell);
    for (auto& run : runs) {
      if (run.status == lg::RunStatus::REJECTED) continue;
      run.summary.push_back(mean_row(38, "OCC_SEARCH_FRAC", cell == 0 ? 0.494 : cell == 2 ? 0.5 : 0.495));
      run.summary.push_back(mean_row(39, "OCC_RESERVED_FRAC", 0.));
    }
    return runs;
  };
  const auto r = cp::aggregate(in);
  const auto lines = ctest::lines_of(cp::batch_capacity_csv(r.capacity).text);
  REQUIRE(lines.size() == 17);
  CHECK(lines[0].ends_with(",above_grid_cons,search_share_low"));
  for (std::size_t i = 1; i < lines.size(); ++i) {
    const auto fields = csv_cells(lines[i]);
    REQUIRE(fields.size() == 16);
    CHECK(fields.back() == (fields[5] == "0" ? "1" : "0"));
  }
  CHECK(comparable_column(r) == std::vector<std::string>{"0", "0", "1", "1"});
  CHECK(r.pairs.front().reason.find("Cell 0 gave search 0.494 of the declared 0.5") != std::string::npos);
}

TEST_CASE("Requested utilization and deadline metrics use their own comparison conditions", "[campaign]") {
  const ShareCell ok;
  ShareCell b;
  const auto paired = [&] { return cp::aggregate(share_input(ok, b, {1, 7, 27, 83, 42, 43})); };
  using Col = std::vector<std::string>;
  CHECK(comparable_column(paired()) == Col{"1", "1", "1", "1", "1", "1"});
  b.gate84 = 0.1;
  CHECK(comparable_column(paired()) == Col{"1", "0", "0", "1", "0", "0"});
  CHECK(paired().pairs[4].reason.find("postponed deadlines = 0.1") != std::string::npos);
  b = ok;
  b.gate86 = 0.1;
  CHECK(comparable_column(paired()) == Col{"1", "0", "0", "0", "0", "0"});
  CHECK(paired().pairs[5].reason.find("OCC_TRACK_FRAC") != std::string::npos);
  b = ok;
  b.l1 = "VKB";
  b.gate85 = 0.1;
  CHECK(comparable_column(paired()) == Col{"1", "0", "0", "0", "1", "1"});
  b = ok;
  b.f3 = 1.;
  CHECK(comparable_column(paired()) == Col{"1", "1", "0", "0", "1", "1"});
  CHECK(paired().pairs[3].reason.find("dropped or rejected (F3) = 0.1") != std::string::npos);
  b = ok;
  b.discarded = 1.;
  CHECK(comparable_column(paired()) == Col{"1", "0", "0", "0", "1", "1"});
  CHECK(paired().pairs[2].reason.find("discarded tracking looks per run = 1") != std::string::npos);
  CHECK(paired().pairs[2].reason.find("FAIL_FRAC") != std::string::npos);
}

TEST_CASE("Every OK run in each cell must agree on the revisit owner", "[campaign][role-owner]") {
  auto in = share_input(ShareCell{}, ShareCell{}, {1, 27, 83});
  const auto load = in.load;
  in.load = [load](std::int64_t cell) {
    auto runs = load(cell);
    if (cell == 0) runs.back().l1_identity = "another owner";
    return runs;
  };
  CHECK(comparable_column(cp::aggregate(in)) == std::vector<std::string>{"1", "0", "0"});
  ShareCell unknown;
  unknown.l1.clear();
  CHECK(comparable_column(cp::aggregate(share_input(unknown, unknown, {1, 27, 83}))) ==
        std::vector<std::string>{"1", "0", "0"});
}

TEST_CASE("CH12 12.10.3: search_share_low (batch_cells.csv column 22) and comparable (batch_pairs.csv column 18)",
          "[campaign]") {
  using Col = std::vector<std::string>;
  const Col all0(14, "0"), all1(14, "1");   // all summary DESC rows of a cell
  SECTION("realized search share below 0.99 rho_s in cell A: every row of A, no pair is comparable") {
    // Cell A: 0.05 + 0.0 < 0.99 * 0.1; cell B: 0.1 + 0.0 is not below 0.99 * 0.1.
    ShareCell a{0.1, 0.05, 0.0};
    ShareCell b{0.1, 0.1, 0.0};
    const cp::AggregateResult r = cp::aggregate(share_input(a, b, {1, 27, 38}));
    CHECK(share_column(r, 0) == all1);
    CHECK(share_column(r, 1) == all0);
    CHECK(comparable_column(r) == Col{"0", "0", "0"});
  }
  SECTION("rho_s = 0 or an undefined estimate is not low") {
    const cp::AggregateResult zero = cp::aggregate(share_input(ShareCell{0.0, 0.0, 0.0}, ShareCell{0.0, 0.0, 0.0}, {1}));
    CHECK(share_column(zero, 0) == all0);
    CHECK(comparable_column(zero) == Col{"1"});
    const cp::AggregateResult undefined =
        cp::aggregate(share_input(ShareCell{0.1, std::nullopt, 0.0}, ShareCell{0.1, 0.05, std::nullopt}, {1}));
    CHECK(share_column(undefined, 0) == all0);
    CHECK(share_column(undefined, 1) == all0);
    CHECK(comparable_column(undefined) == Col{"1"});
    // The two estimates are summed: 0.06 + 0.04 is not below 0.99 * 0.1.
    const cp::AggregateResult summed = cp::aggregate(share_input(ShareCell{0.1, 0.06, 0.04}, ShareCell{0.1, 0.1, 0.0}, {1}));
    CHECK(share_column(summed, 0) == all0);
  }
  SECTION("a deadline metric needs zero metrics 84 - 86 in both cells and the same L1 identity") {
    const ShareCell ok{0.0, 0.0, 0.0};
    // Metric 27 is a deadline metric, metrics 1 and 32 are not; metric 32 is absent from these rows, so the pair
    // list stays 1 and 27 (deadline metrics: 7, 27 - 31, 69, 70, 83).
    CHECK(comparable_column(cp::aggregate(share_input(ok, ok, {1, 27}))) == Col{"1", "1"});
    ShareCell postponed = ok;
    postponed.gate84 = 0.1;
    CHECK(comparable_column(cp::aggregate(share_input(ok, postponed, {1, 27}))) == Col{"1", "0"});
    ShareCell cancelled = ok;
    cancelled.gate85 = 0.1;
    CHECK(comparable_column(cp::aggregate(share_input(cancelled, ok, {1, 27}))) == Col{"1", "0"});
    ShareCell nonimplicit = ok;
    nonimplicit.gate86 = 0.1;
    CHECK(comparable_column(cp::aggregate(share_input(ok, nonimplicit, {27}))) == Col{"0"});
    ShareCell other_l1 = ok;
    other_l1.l1 = "DM";
    CHECK(comparable_column(cp::aggregate(share_input(ok, other_l1, {1, 27}))) == Col{"1", "0"});
  }
  SECTION("metric 83 (requested deadline) needs zero metrics 85 and 86 and the same L1, not a zero metric 84") {
    // A postponed deadline does not change a miss against the requested one. A job canceled by its requested deadline
    // leaves the count, and metric 85 stands in for these jobs.
    const ShareCell ok{0.0, 0.0, 0.0};
    CHECK(comparable_column(cp::aggregate(share_input(ok, ok, {83}))) == Col{"1"});
    ShareCell postponed = ok;
    postponed.gate84 = 0.1;
    CHECK(comparable_column(cp::aggregate(share_input(ok, postponed, {27, 83}))) == Col{"0", "1"});
    ShareCell cancelled = ok;
    cancelled.gate85 = 0.1;
    CHECK(comparable_column(cp::aggregate(share_input(cancelled, ok, {83}))) == Col{"0"});
    ShareCell nonimplicit = ok;
    nonimplicit.gate86 = 0.1;
    CHECK(comparable_column(cp::aggregate(share_input(ok, nonimplicit, {83}))) == Col{"0"});
    ShareCell other_l1 = ok;
    other_l1.l1 = "DM";
    CHECK(comparable_column(cp::aggregate(share_input(other_l1, ok, {83}))) == Col{"0"});
  }
}

namespace {

// One cell of a GENERAL campaign of the arms A (cell 0) and B (cell 1) with its own evaluation.rt.quantiles, two OK
// runs whose quant.csv of metric 28 holds ten lateness samples 0 and ten 100 us.
cp::AggregateInput quantile_input(double q_a, double q_b) {
  cp::AggregateInput in;
  in.arms = {"A", "B"};
  in.decision = false;
  in.params.master_seed = 11;
  in.params.n_boot = 199;
  in.stage1_runs = 2;
  in.pairs = {cp::PairDecl{"H-Q", "B", {"A"}, {28}}};
  cp::SummaryRow q28;
  q28.e = 28;
  q28.metric = "LATENESS_Q0_US";
  q28.group = "ALL";
  q28.form = "QUANT";
  std::vector<cp::RunData> runs;
  for (std::int64_t c = 0; c < 2; ++c) {
    cp::CellSetup s;
    s.cell = c;
    s.arm = in.arms[static_cast<std::size_t>(c)];
    s.rt_quantiles = {c == 0 ? q_a : q_b, 0.95, 0.99};
    s.fixed_rows = {q28};
    in.cells.push_back(s);
    for (std::uint32_t r = 0; r < 2; ++r) {
      cp::RunData d = run_of(c, r, lg::RunStatus::OK);
      cp::SummaryRow row = q28;
      row.n = 20;
      d.summary = {row};
      std::vector<double> samples(20, 0.0);
      std::fill(samples.begin() + 10, samples.end(), 100.0);
      d.quant = {cp::QuantSamples{28, std::move(samples)}};
      runs.push_back(std::move(d));
    }
  }
  in.load = cp::in_memory(std::move(runs));
  return in;
}

}  // namespace

TEST_CASE("CH11 EQ-11-047: a paired QUANT row takes each cell's estimate at that cell's own quantile",
          "[campaign]") {
  // Arm A at p = 0.5, arm B at p = 0.9, both cells with ten samples 0 and ten 100 in each of two runs. The pooled
  // multiset (n = 40) gives the nearest-rank values Q_0.5 = sorted[20 - 1] = 0 and Q_0.9 = sorted[36 - 1] = 100
  // (EQ-11-041); theta_A - theta_B = 0 - 100. Every bootstrap replicate draws runs with the same samples, so every
  // replicate difference is -100 too.
  const cp::AggregateResult r = cp::aggregate(quantile_input(0.5, 0.9));
  REQUIRE(r.pairs.size() == 1);
  const st::PairRow& row = r.pairs[0].row;
  CHECK(row.cell_a == 0);
  CHECK(row.cell_b == 1);
  REQUIRE(row.diff.has_value());
  CHECK(*row.diff == -100.0);
  REQUIRE(row.method == st::CiMethod::kBootPct);
  CHECK(*row.ci_lo == -100.0);
  CHECK(*row.ci_hi == -100.0);
  // Equal levels give no difference.
  CHECK(*cp::aggregate(quantile_input(0.9, 0.9)).pairs[0].row.diff == 0.0);
}

namespace {

std::vector<std::string> warning_texts(const cp::AggregateResult& r) {
  std::vector<std::string> out;
  for (const lg::CampaignWarning& w : r.warnings) out.push_back(w.message);
  return out;
}

// The RATIO row of a / b events; without a denominator its value is empty (CH12 12.6.4).
cp::SummaryRow events_row(std::int64_t e, std::string metric, double a, double b) {
  cp::SummaryRow r = ratio_row(e, std::move(metric), a, b, static_cast<std::int64_t>(b));
  if (b == 0.0) r.value.reset();
  return r;
}

// A LOOK campaign of the arms A (cell 0) and B (cell 1) with ten OK runs per cell. A run has four tracking jobs, one
// (A) or two (B) of them missed, except that the runs 0 - 5 of A and 4 - 9 of B have none, or all runs if any_jobs is
// false. One [[pair]] B against base A over metric 27.
cp::AggregateInput sparse_pair_input(bool any_jobs = true) {
  cp::AggregateInput in;
  in.arms = {"A", "B"};
  in.decision = false;
  in.params.master_seed = 20261023;
  in.stage1_runs = 10;
  in.pairs = {cp::PairDecl{"H-U", "A", {"B"}, {27}}};
  std::vector<cp::RunData> runs;
  for (std::int64_t c = 0; c < 2; ++c) {
    cp::CellSetup s;
    s.cell = c;
    s.arm = in.arms[static_cast<std::size_t>(c)];
    s.fixed_rows = {ratio_row(27, "DEADLINE_MISS_FRAC", std::nullopt, std::nullopt, 0)};
    in.cells.push_back(s);
    for (std::uint32_t r = 0; r < 10; ++r) {
      const bool jobs = any_jobs && (c == 0 ? r > 5 : r < 4);
      const double missed = c == 0 ? 1.0 : 2.0;
      cp::RunData d = run_of(c, r, lg::RunStatus::OK);
      d.summary = {events_row(27, "DEADLINE_MISS_FRAC", jobs ? missed : 0.0, jobs ? 4.0 : 0.0)};
      runs.push_back(std::move(d));
    }
  }
  in.load = cp::in_memory(std::move(runs));
  return in;
}

// One DECISION cell with three runs of the given status and the metrics 1 and 3. An OK run 0 or 1 has four aircraft,
// one of them lost to position error, an OK run 2 has no evaluated target.
cp::AggregateInput sparse_decision_input(std::vector<lg::RunStatus> status) {
  cp::AggregateInput in;
  in.params.master_seed = 20261023;
  in.stage1_runs = 3;
  cp::CellSetup s;
  s.fixed_rows = {ratio_row(1, "FAIL_FRAC", std::nullopt, std::nullopt, 0),
                  ratio_row(3, "FAIL_F1_FRAC", std::nullopt, std::nullopt, 0)};
  in.cells.push_back(s);
  std::vector<cp::RunData> runs;
  for (std::uint32_t r = 0; r < 3; ++r) {
    cp::RunData d = run_of(0, r, status[r]);
    d.n_max = 4;
    d.n_max_class["aircraft"] = 4;
    if (status[r] == lg::RunStatus::OK) {
      const std::uint32_t n = r < 2 ? 4 : 0;
      const double x = r < 2 ? 1.0 : 0.0;
      d.summary = {events_row(1, "FAIL_FRAC", x, n), events_row(3, "FAIL_F1_FRAC", x, n)};
      for (std::uint32_t t = 0; t < n; ++t) {
        st::TargetRow row;
        row.target_id = 65536 + t;
        row.class_id = "aircraft";
        row.state = t == 0 ? st::TargetState::kFailed : st::TargetState::kCensored;
        row.cause = t == 0 ? st::Cause::kF1 : st::Cause::kNone;
        d.targets.push_back(row);
      }
    } else if (status[r] != lg::RunStatus::REJECTED) {
      d.summary = s.fixed_rows;
    }
    runs.push_back(std::move(d));
  }
  in.load = cp::in_memory(std::move(runs));
  return in;
}

}  // namespace

TEST_CASE("W-BOOTUNDEF of a pair whose two cells keep their intervals (CH11 EQ-11-043)", "[campaign]") {
  // tools/python/ch11/ref_stat_rows.py: 66 of the 9999 replicates draw only runs of A without a job and 54 only runs
  // of B without one, each below 1 %. No replicate does both, so 120 have no difference, above 1 %.
  cp::AggregateInput in = sparse_pair_input();
  const cp::AggregateResult r = cp::aggregate(in);
  REQUIRE(r.cells.size() == 2);
  for (const cp::CellRow& c : r.cells) CHECK(c.row.method == st::CiMethod::kBootPct);
  REQUIRE(r.pairs.size() == 1);
  const st::PairRow& row = r.pairs[0].row;
  CHECK(row.diff == 0.25);
  CHECK(row.method == st::CiMethod::kNone);
  CHECK_FALSE(row.ci_lo.has_value());
  CHECK_FALSE(row.ci_hi.has_value());
  CHECK(row.n_undef == 120);
  REQUIRE(r.warnings.size() == 1);
  CHECK(r.warnings[0].code == "W-BOOTUNDEF");
  CHECK_FALSE(r.warnings[0].cell.has_value());
  CHECK(r.warnings[0].message ==
        "W-BOOTUNDEF campaign e = 27: undefined bootstrap replicates 120 of 9999 for the pair cell_a = 1, cell_b = 0; "
        "its paired interval is dropped");
  // Without intervals no row has one to lose.
  in.intervals = false;
  CHECK(cp::aggregate(in).warnings.empty());
  // A metric that no run defines, such as the search misses without a search, has neither estimates nor a difference.
  const cp::AggregateResult none = cp::aggregate(sparse_pair_input(false));
  REQUIRE(none.pairs.size() == 1);
  CHECK(none.pairs[0].row.n_common == 10);
  CHECK_FALSE(none.pairs[0].row.diff.has_value());
  CHECK(none.warnings.empty());
}

TEST_CASE("W-BOOTUNDEF names the row kind and the group of each cell row (CH12 12.10.2)", "[campaign]") {
  using S = lg::RunStatus;
  using Texts = std::vector<std::string>;
  SECTION("a run without an evaluated target") {
    // tools/python/ch11/ref_stat_rows.py: 383 (e = 1) and 343 (e = 3) of the 9999 replicates draw only run 2.
    const std::string e1 = "W-BOOTUNDEF campaign:c0 e = 1: undefined bootstrap replicates 383 of 9999 in the ";
    const std::string e3 = "W-BOOTUNDEF campaign:c0 e = 3: undefined bootstrap replicates 343 of 9999 in the ";
    CHECK(warning_texts(cp::aggregate(sparse_decision_input({S::OK, S::OK, S::OK}))) ==
          Texts{e1 + "DESC row of group ALL", e3 + "DESC row of group ALL", e1 + "DESC row of group CLASS:aircraft",
                e3 + "DESC row of group CLASS:aircraft", e1 + "DECISION row of group ALL",
                e1 + "DECISION row of group CLASS:aircraft", e3 + "DECISION row of group ALL",
                e3 + "DECISION row of group CLASS:aircraft"});
  }
  SECTION("only rejected runs: no run to resample") {
    CHECK(warning_texts(cp::aggregate(sparse_decision_input({S::REJECTED, S::REJECTED, S::REJECTED}))) ==
          Texts{"W-EMPTYCELL campaign:c0 n_targets = 0: no evaluated target in the cell",
                "W-BOOTUNDEF campaign:c0 e = 1: no runs for the bootstrap in the DECISION row of group ALL",
                "W-BOOTUNDEF campaign:c0 e = 3: no runs for the bootstrap in the DECISION row of group ALL"});
  }
  SECTION("a stopped run stays in the sample with its resolved targets") {
    const cp::AggregateResult r =
        cp::aggregate(sparse_decision_input({S::REJECTED, S::ABORT_NUMERIC, S::REJECTED}));
    for (const lg::CampaignWarning& w : r.warnings) CHECK(w.code != "W-BOOTUNDEF");
  }
}

TEST_CASE("The smallest evaluation.stat.alpha keeps the bootstrap term of the decision limits (CH11 EQ-11-045)",
          "[campaign]") {
  cp::AggregateInput in = decision_input();
  in.params.n_boot = st::kBootstrapB;
  in.params.alpha = 0.001;
  const cp::AggregateResult r = cp::aggregate(in);
  for (const lg::CampaignWarning& w : r.warnings) CHECK(w.code != "W-BOOTUNDEF");
  std::size_t n = 0;
  for (const cp::CellRow& c : r.cells) {
    if (c.row.kind != st::RowKind::kDecision || c.row.group == "PER_CLASS_MAX") continue;
    CHECK(c.row.method == st::CiMethod::kDecMax);
    CHECK(c.row.ci_level == 1.0 - 0.0005);
    ++n;
  }
  CHECK(n == 16);   // metrics 1 and 3, groups ALL and CLASS:aircraft, four cells
}

TEST_CASE("The method of a pair follows from its stage-one runs alone (CH11 11.10.1, 11.10.7)", "[campaign]") {
  // Arms A (cell 0) and B (cell 1) with one evaluated target in each of six stage-one runs, never lost in A and always
  // lost in B: six discordant pairs on one side, p = 2 / 2^6 (EQ-11-048). A seventh run of B has two targets.
  const auto with_seventh_run = [](std::uint8_t stage) {
    cp::AggregateInput in;
    in.arms = {"A", "B"};
    in.params.master_seed = 17;
    in.params.n_boot = 199;
    in.stage1_runs = 6;
    in.pairs = {cp::PairDecl{"H-M", "A", {"B"}, {1}}};
    std::vector<cp::RunData> runs;
    for (std::int64_t c = 0; c < 2; ++c) {
      cp::CellSetup s;
      s.cell = c;
      s.arm = in.arms[static_cast<std::size_t>(c)];
      s.fixed_rows = {ratio_row(1, "FAIL_FRAC", std::nullopt, std::nullopt, 0),
                      ratio_row(3, "FAIL_F1_FRAC", std::nullopt, std::nullopt, 0)};
      in.cells.push_back(s);
      for (std::uint32_t r = 0; r < (c == 0 ? 6u : 7u); ++r) {
        const std::int64_t n = r < 6 ? 1 : 2;
        const auto x = static_cast<double>(c);
        cp::RunData d = run_of(c, r, lg::RunStatus::OK);
        if (r == 6) d.stage = stage;
        d.summary = {ratio_row(1, "FAIL_FRAC", x, static_cast<double>(n), n),
                     ratio_row(3, "FAIL_F1_FRAC", x, static_cast<double>(n), n)};
        runs.push_back(std::move(d));
      }
    }
    in.load = cp::in_memory(std::move(runs));
    return cp::aggregate(in);
  };
  const auto desc_method = [](const cp::AggregateResult& r, std::int64_t cell) {
    const auto it = std::find_if(r.cells.begin(), r.cells.end(), [cell](const cp::CellRow& c) {
      return c.row.cell == cell && c.row.kind == st::RowKind::kDesc && c.row.e == 1;
    });
    REQUIRE(it != r.cells.end());
    return it->row.method;
  };

  const cp::AggregateResult two = with_seventh_run(2);
  REQUIRE(two.pairs.size() == 1);
  const st::PairRow& row = two.pairs[0].row;
  CHECK(row.n_common == 6);
  CHECK(row.diff == 1.0);
  CHECK(row.method == st::CiMethod::kMcNemar);
  REQUIRE(row.p.has_value());
  CHECK(std::fabs(*row.p - 0.03125) <= 1e-10);
  CHECK_FALSE(row.ci_lo.has_value());
  // The rows of the cells use the runs of both stages: cell 1 is no single-target cell there.
  CHECK(desc_method(two, 0) == st::CiMethod::kCp);
  CHECK(desc_method(two, 1) == st::CiMethod::kDecMax);   // one target without a failure (EQ-11-058)

  // As a run of stage one it decides the method, although it has no partner in A.
  const cp::AggregateResult one = with_seventh_run(1);
  REQUIRE(one.pairs.size() == 1);
  CHECK(one.pairs[0].row.n_common == 6);
  CHECK(one.pairs[0].row.method == st::CiMethod::kBootPct);
  CHECK_FALSE(one.pairs[0].row.p.has_value());
}

TEST_CASE("CH11 EQ-11-023: the common survivors of a pair use each cell's own sample set", "[campaign]") {
  // Cell A (arm A) MAINTAINED, cell B (arm B) PRE-FAILURE; one common run with targets 1 and 2.
  // Target 1 fails in A: A's rule drops it. Target 2 fails in B after 3 samples: B's PRE-FAILURE rule keeps it
  // (b = n_acc = 3 > 0), A keeps it (not failed in A). K = {2}: n_surv = 1; RMSE_POS of A over K = sqrt(8 / 2) = 2,
  // of B over K = sqrt(27 / 3) = 3; the difference is -1.
  cp::AggregateInput in;
  in.arms = {"A", "B"};
  in.decision = false;
  in.params.master_seed = 13;
  in.intervals = false;
  in.stage1_runs = 1;
  in.pairs = {cp::PairDecl{"H-K", "B", {"A"}, {10}}};
  cp::SummaryRow e10 = ratio_row(10, "RMSE_POS_M", std::nullopt, std::nullopt, 0);
  e10.form = "RMS";
  const auto target = [](std::uint32_t id, st::TargetState state, double sse, std::int64_t n) {
    st::TargetRow t;
    t.target_id = id;
    t.class_id = "aircraft";
    t.state = state;
    t.sse_pos_m2 = sse;
    t.n_acc = n;
    return t;
  };
  std::vector<cp::RunData> runs;
  for (std::int64_t c = 0; c < 2; ++c) {
    cp::CellSetup s;
    s.cell = c;
    s.arm = in.arms[static_cast<std::size_t>(c)];
    s.acc = c == 0 ? st::AccSampleSet::kMaintained : st::AccSampleSet::kPreFailure;
    s.fixed_rows = {e10};
    in.cells.push_back(s);
    cp::RunData d = run_of(c, 0, lg::RunStatus::OK);
    d.summary = {e10};
    if (c == 0) {
      d.targets = {target(1, st::TargetState::kFailed, 50.0, 2), target(2, st::TargetState::kCensored, 8.0, 2)};
    } else {
      d.targets = {target(1, st::TargetState::kCensored, 18.0, 2), target(2, st::TargetState::kFailed, 27.0, 3)};
    }
    runs.push_back(std::move(d));
  }
  in.load = cp::in_memory(std::move(runs));
  const cp::AggregateResult r = cp::aggregate(in);
  REQUIRE(r.pairs.size() == 1);
  const st::PairRow& row = r.pairs[0].row;
  REQUIRE(row.n_surv.has_value());
  CHECK(*row.n_surv == 1);
  REQUIRE(row.diff.has_value());
  CHECK(*row.diff == 2.0 - 3.0);
}

TEST_CASE("CH12 12.10.3: the time series needs exactly one non-EXCLUDED target row in every OK run", "[campaign]") {
  // Two OK runs with grid errors: run 0 has one CENSORED target, run 1 only an EXCLUDED one. The statistical
  // single-target cell of CH11 11.10.1 holds (N <= 1 in both runs), the time-series predicate does not.
  cp::AggregateInput in;
  in.decision = false;
  in.params.master_seed = 3;
  in.intervals = false;
  in.stage1_runs = 2;
  cp::CellSetup s;
  s.cell = 0;
  s.fixed_rows = {ratio_row(1, "FAIL_FRAC", std::nullopt, std::nullopt, 0)};
  in.cells.push_back(s);
  const auto make = [](std::uint32_t r, st::TargetState state, double n) {
    cp::RunData d = run_of(0, r, lg::RunStatus::OK);
    st::TargetRow t;
    t.target_id = 65536;
    t.class_id = "aircraft";
    t.state = state;
    d.targets = {t};
    d.grid_err = std::vector<cp::GridErrRow>{{65536, 0, 4.0, 1.0, 0.25}, {65536, 50000, 9.0, 4.0, 1.0}};
    d.summary = {ratio_row(1, "FAIL_FRAC", 0.0, n, static_cast<std::int64_t>(n))};
    return d;
  };
  std::vector<cp::RunData> runs = {make(0, st::TargetState::kCensored, 1.0), make(1, st::TargetState::kExcluded, 0.0)};
  in.load = cp::in_memory(runs);
  CHECK(cp::aggregate(in).timeseries.empty());
  CHECK(cp::batch_timeseries_csv(cp::aggregate(in).timeseries).text ==
        "cell,t_rel_us,n_runs,rmse_pos_m,rmse_vel_mps,rmse_acc_mps2\n");
  // With the target of run 1 CENSORED too, both runs are sampled: sqrt((4 + 4) / 2) = 2, sqrt((9 + 9) / 2) = 3.
  runs[1] = make(1, st::TargetState::kCensored, 1.0);
  in.load = cp::in_memory(runs);
  const cp::AggregateResult r = cp::aggregate(in);
  CHECK(cp::batch_timeseries_csv(r.timeseries).text ==
        "cell,t_rel_us,n_runs,rmse_pos_m,rmse_vel_mps,rmse_acc_mps2\n"
        "0,0,2,2,1,0.5\n"
        "0,50000,2,3,2,1\n");
}

TEST_CASE("CH12 12.6.4: an OK run without the full fixed summary row set is not pooled", "[campaign]") {
  cp::AggregateInput in = tv009_input();
  std::vector<cp::RunData> runs;
  for (std::int64_t c = 0; c < 2; ++c) {
    const std::vector<cp::RunData> cell = in.load(c);
    runs.insert(runs.end(), cell.begin(), cell.end());
  }
  for (cp::RunData& d : runs) {
    if (d.cell == 0 && d.run == 2) d.summary.clear();   // a summary.csv cut before its rows
  }
  in.load = cp::in_memory(std::move(runs));
  bool refused = false;
  try {
    (void)cp::aggregate(in);
  } catch (const st::StatsError& e) {
    refused = std::string(e.rule) == "AGG_SUMMARY_ROWS";
  }
  CHECK(refused);
}

namespace {

// A run folder as Algorithm 12.5 reads it, written by hand: DONE, manifest.json with run.status, results.result_hash,
// log.level, log.files (sha256_content of the listed CSV files) and config.files (scenario.resolved.toml), and the
// files themselves.
struct Folder {
  std::string status = "OK";
  std::map<std::string, std::string> csv;   // file name -> bytes; listed in log.files
  std::vector<std::string> unlisted;        // written, but not listed in log.files
  std::optional<std::string> scenario;      // scenario.resolved.toml bytes
  bool scenario_listed = true;              // its config.files entry
  std::optional<std::string> scenario_sha;  // config.files sha256 (default: of the bytes)
  std::string level = "L1";                 // manifest log.level (the effective level)
  std::string done_hash = std::string(64, 'a');   // DONE result_hash (empty for REJECTED)
  std::optional<std::string> manifest_status;     // manifest run.status (default: status)
  std::optional<std::string> manifest_hash;       // manifest results.result_hash (default: done_hash)
  bool results_member = true;                     // false: the manifest has no member results
  std::string stop;                               // JSON of the manifest's run.stop (empty: no such member)
};

// The header of summary.csv: the twelve columns of the CH12 12.6.4 table in table order (12.2.1).
constexpr std::string_view kSummaryHeader = "run,status,result_hash16,e,metric,group,form,a,b,y,value,n";
// run, status and result_hash16 of every fixture row (run 0 of an OK run with result hash a...a); the aggregation
// reads the columns e to n (12.10.4).
constexpr std::string_view kRowHead = "0,OK,aaaaaaaaaaaaaaaa,";

std::string fixed_summary(std::size_t drop_last = 0) {
  std::string text = std::string(kSummaryHeader) + "\n";
  const std::vector<sim::core::records::SummaryRowDef> set = lg::summary_row_set();
  for (std::size_t i = 0; i + drop_last < set.size(); ++i) {
    const sim::core::records::SummaryRowDef& d = set[i];
    text += std::string(kRowHead) + (d.e != 0 ? std::to_string(d.e) : std::string()) + "," + std::string(d.metric) +
            "," + std::string(d.group) + "," + std::string(sim::core::records::token(d.form)) + ",,,,,0\n";
  }
  return text;
}

ctest::fs::path write_folder(const ctest::fs::path& dir, const Folder& f,
                             sim::serial::Value m = sim::serial::Value::object()) {
  ctest::fs::create_directories(dir);
  sim::serial::Value files = sim::serial::Value::array();
  for (const auto& [name, bytes] : f.csv) {
    ctest::write_text(dir / name, bytes);
    if (std::find(f.unlisted.begin(), f.unlisted.end(), name) != f.unlisted.end()) continue;
    sim::serial::Value e = sim::serial::Value::object();
    e.set("path", sim::serial::Value::string(name));
    e.set("sha256_content", sim::serial::Value::string(ctest::sha256_hex(bytes)));
    files.push_back(std::move(e));
  }
  sim::serial::Value config_files = sim::serial::Value::array();
  if (f.scenario) {
    ctest::write_text(dir / "scenario.resolved.toml", *f.scenario);
    if (f.scenario_listed) {
      sim::serial::Value e = sim::serial::Value::object();
      e.set("path", sim::serial::Value::string("scenario.resolved.toml"));
      e.set("sha256", sim::serial::Value::string(f.scenario_sha.value_or(ctest::sha256_hex(*f.scenario))));
      config_files.push_back(std::move(e));
    }
  }
  if (!m.find("config")) m.set("config", sim::serial::Value::object());
  m.find("config")->set("files", std::move(config_files));
  sim::serial::Value log = sim::serial::Value::object();
  log.set("files", std::move(files));
  log.set("level", sim::serial::Value::string(f.level));
  m.set("log", std::move(log));
  sim::serial::Value run = sim::serial::Value::object();
  run.set("status", sim::serial::Value::string(f.manifest_status.value_or(f.status)));
  if (!f.stop.empty()) run.set("stop", sim::serial::parse_json(f.stop).value);
  m.set("run", std::move(run));
  if (f.results_member && f.status == "REJECTED" && !f.manifest_hash) {
    m.set("results", sim::serial::Value::null());
  } else if (f.results_member) {
    sim::serial::Value results = sim::serial::Value::object();
    results.set("result_hash", sim::serial::Value::string(f.manifest_hash.value_or(f.done_hash)));
    m.set("results", std::move(results));
  }
  std::string manifest;
  REQUIRE(sim::serial::write_jcs(m, manifest).ok());
  ctest::write_text(dir / "manifest.json", manifest);
  ctest::write_text(dir / "DONE", "status=" + f.status + "\nresult_hash=" + f.done_hash +
                                      "\nmanifest_sha256=" + ctest::sha256_hex(manifest) + "\n");
  return dir;
}

Folder ok_folder() {
  Folder f;
  f.csv["summary.csv"] = fixed_summary();
  f.csv["quant.csv"] = "e,value,count\n";
  f.csv["targets.csv"] = "target_id,class_id,state\n65536,aircraft,CENSORED\n";
  return f;
}

}  // namespace

TEST_CASE("Compare the recorded role owner, its resolved parameters and L1 class dwell counts", "[campaign][role-owner]") {
  using sim::serial::Value;
  const auto parsed = sim::serial::parse_json(R"({
    "plugins": [
      {"alg_id":"ALG-EXT-EX-v1","variant":"BASE","layers":["L1","L3"],"interface":"POLICY","events":["FRAME","TIMER"]},
      {"alg_id":"ALG-TB-v1","variant":"BASE","layers":["L2"]}
    ],
    "config":{"resolved":{"alg":{"ext_ex":{"aircraft":{"periods":[2,3]}},"tb":{"gain":5}}}}
  })");
  REQUIRE(parsed.ok);
  const auto dir = ctest::fresh("read_role_owner");
  const auto identity = [&](const Value& m) {
    const auto run = cp::read_run_folder(write_folder(dir, ok_folder(), m), 0, 0, 1, true, false);
    REQUIRE(run.kind == cp::RunRead::Kind::kOk);
    return run.data.l1_identity;
  };
  const std::string original = identity(parsed.value);
  REQUIRE_FALSE(original.empty());
  Value m = parsed.value;
  auto& plugins = m.find("plugins")->as_array();
  Value& owner = plugins[0];
  Value& alg = *m.find("config")->find("resolved")->find("alg");

  SECTION("role and event sets are unordered, other roles and display fields do not affect L1") {
    std::reverse(owner.find("layers")->as_array().begin(), owner.find("layers")->as_array().end());
    std::reverse(owner.find("events")->as_array().begin(), owner.find("events")->as_array().end());
    owner.set("short_name", Value::string("Renamed"));
    owner.set("order", Value::integer(1));
    alg.find("tb")->set("gain", Value::integer(6));
    std::reverse(plugins.begin(), plugins.end());
    CHECK(identity(m) == original);
  }
  SECTION("another owner, variant, role set, interface, subscription or class parameter differs") {
    SECTION("owner") { owner.set("alg_id", Value::string("ALG-EXT-OTHER-v1")); }
    SECTION("variant") { owner.set("variant", Value::string("OTHER")); }
    SECTION("single role") { owner.find("layers")->as_array().pop_back(); }
    SECTION("legacy interface") { owner.erase("interface"); owner.erase("events"); }
    SECTION("subscription") { owner.find("events")->as_array().pop_back(); }
    SECTION("parameter array order") {
      auto& periods = alg.find("ext_ex")->find("aircraft")->find("periods")->as_array();
      std::reverse(periods.begin(), periods.end());
    }
    const auto changed = identity(m);
    CHECK_FALSE(changed.empty());
    CHECK(changed != original);
  }
  SECTION("only the dwell counts of the recorded classes enter the L1 identity") {
    CHECK(original.find("\"dwells\"") == std::string::npos);
    auto& classes = m.find("config")->find("resolved")->set("track_class", Value::object());
    auto& aircraft = classes.set("aircraft", Value::object());
    aircraft.set("weight", Value::number(1.0));
    CHECK(identity(m) == original);
    aircraft.set("dwells", Value::string("2"));
    auto& other = classes.set("other", Value::object());
    other.set("dwells", Value::string("3"));
    const auto both = identity(m);
    REQUIRE(both.find(R"("dwells":{"aircraft":"2","other":"3"})") != std::string::npos);
    classes.find("aircraft")->set("weight", Value::number(2.0));
    CHECK(identity(m) == both);
    other.set("dwells", Value::string("4"));
    CHECK(identity(m) != both);
    plugins.erase(plugins.begin());
    CHECK(identity(m).empty());
  }
  SECTION("a legacy record with no role-specific settings still identifies its owner") {
    owner.erase("events");
    owner.erase("interface");
    alg.erase("ext_ex");
    const auto legacy = identity(m);
    REQUIRE_FALSE(legacy.empty());
    alg.set("ext_ex", Value::object());
    CHECK(identity(m) == legacy);
  }
  SECTION("missing or ambiguous ownership cannot qualify a deadline comparison") {
    SECTION("no owner") { plugins.erase(plugins.begin()); }
    SECTION("two owners") { plugins[1].find("layers")->push_back(Value::string("L1")); }
    SECTION("missing resolved configuration") { m.erase("config"); }
    CHECK(identity(m).empty());
  }
}

TEST_CASE("CH12 12.10.4: the files of an OK run and the fixed summary rows before pooling", "[campaign][read]") {
  const ctest::fs::path root = ctest::fresh("read_ok");
  // Complete: summary.csv with the 125 fixed rows, quant.csv, targets.csv; grid_err.csv absent (level L1).
  const cp::RunRead full = cp::read_run_folder(write_folder(root / "full", ok_folder()), 0, 0, 1, true, false);
  INFO(full.detail);
  CHECK(full.kind == cp::RunRead::Kind::kOk);
  CHECK(full.data.summary.size() == lg::summary_row_set().size());
  CHECK_FALSE(full.data.grid_err.has_value());
  // Each of the three files missing from log.files (the file itself on disk) stops the aggregation.
  for (const char* name : {"summary.csv", "quant.csv", "targets.csv"}) {
    Folder f = ok_folder();
    f.unlisted.push_back(name);
    const cp::RunRead r = cp::read_run_folder(write_folder(root / ("no_" + std::string(name)), f), 0, 0, 1, true, false);
    INFO(name);
    CHECK(r.kind == cp::RunRead::Kind::kMismatch);
    CHECK(r.detail == std::string(name) + " is not listed in manifest log.files");
  }
  // A summary.csv whose hash matches log.files but that ends before the last fixed row.
  Folder cut = ok_folder();
  cut.csv["summary.csv"] = fixed_summary(1);
  const cp::RunRead truncated = cp::read_run_folder(write_folder(root / "cut", cut), 0, 0, 1, true, false);
  CHECK(truncated.kind == cp::RunRead::Kind::kMismatch);
  CHECK(truncated.detail == "summary.csv does not hold the fixed row set of CH12 12.6.4");
  // A deterministic stop that lists no targets.csv is read (its rows are not pooled).
  Folder stopped = ok_folder();
  stopped.status = "ABORT_NUMERIC";
  stopped.unlisted.push_back("targets.csv");
  CHECK(cp::read_run_folder(write_folder(root / "stopped", stopped), 0, 0, 1, true, false).kind ==
        cp::RunRead::Kind::kOk);
}

TEST_CASE("CH12 12.10.4: the scenario target count of a stopped run comes from a checked scenario.resolved.toml",
          "[campaign][read]") {
  const ctest::fs::path root = ctest::fresh("read_scenario");
  const std::string two = "[[target]]\nid = 1\ntrack_class = \"aircraft\"\n[[target]]\nid = 2\ntrack_class = \"aircraft\"\n";
  Folder f = ok_folder();
  f.status = "ABORT_NUMERIC";
  f.scenario = two;
  const cp::RunRead good = cp::read_run_folder(write_folder(root / "good", f), 0, 0, 1, true, true);
  INFO(good.detail);
  REQUIRE(good.kind == cp::RunRead::Kind::kOk);
  CHECK(good.data.n_max == 2);
  CHECK(good.data.n_max_class.at("aircraft") == 2);
  // The file lost a target after the manifest recorded its SHA-256: refused, not one target less.
  Folder changed = f;
  changed.scenario_sha = ctest::sha256_hex(two);
  changed.scenario = "[[target]]\nid = 1\ntrack_class = \"aircraft\"\n";
  const cp::RunRead r1 = cp::read_run_folder(write_folder(root / "changed", changed), 0, 0, 1, true, true);
  CHECK(r1.kind == cp::RunRead::Kind::kMismatch);
  CHECK(r1.detail == "scenario.resolved.toml differs from manifest config.files sha256");
  // No config.files entry for it.
  Folder unlisted = f;
  unlisted.scenario_listed = false;
  const cp::RunRead r2 = cp::read_run_folder(write_folder(root / "unlisted", unlisted), 0, 0, 1, true, true);
  CHECK(r2.kind == cp::RunRead::Kind::kMismatch);
  CHECK(r2.detail == "scenario.resolved.toml has no manifest config.files entry");
}

TEST_CASE("The reason of a stopped run names its code, time and rule once", "[campaign][read]") {
  const ctest::fs::path root = ctest::fresh("read_reason");
  int i = 0;
  const auto reason = [&](const char* status, std::string stop) {
    Folder f = ok_folder();
    f.status = status;
    f.stop = std::move(stop);
    const cp::RunRead r = cp::read_run_folder(write_folder(root / std::to_string(i++), f), 0, 0, 1, false, false);
    REQUIRE(r.kind == cp::RunRead::Kind::kOk);
    return r.reason;
  };
  CHECK(reason("OK", {}).empty());
  CHECK(reason("ABORT_PLUGIN", R"({"t_us":"2345","code":"E-PLG","rule":"PLUGIN_ERROR",
      "message":"PLUGIN_ERROR: refused"})") == "E-PLG t_us=2345 PLUGIN_ERROR: refused");
  // The message of a manifest that fails its schema is the path alone.
  CHECK(reason("ABORT_IO", R"({"t_us":"-1","code":"E-IO","rule":"MANIFEST_SCHEMA",
      "message":"/build/exe_sha256"})") == "E-IO t_us=-1 MANIFEST_SCHEMA: /build/exe_sha256");
  CHECK(reason("ABORT_USER", R"({"t_us":"7","code":null,"rule":"STOP_USER","message":"STOP_USER: step=1"})") ==
        "- t_us=7 STOP_USER: step=1");
}

TEST_CASE("CH12 12.1.3, 12.7.1: DONE status and result hash agree with the manifest they authenticate",
          "[campaign][read]") {
  const ctest::fs::path root = ctest::fresh("read_done_manifest");
  // One lower-case hex digit of DONE.result_hash changed, manifest.json and its SHA-256 untouched.
  Folder altered = ok_folder();
  altered.done_hash = std::string(63, 'a') + "b";
  altered.manifest_hash = std::string(64, 'a');
  const cp::RunRead r = cp::read_run_folder(write_folder(root / "hash", altered), 0, 0, 1, false, false);
  CHECK(r.kind == cp::RunRead::Kind::kMismatch);
  CHECK(r.detail == "DONE result_hash differs from manifest results.result_hash");
  // A DONE status that is not the manifest's run.status.
  Folder status = ok_folder();
  status.manifest_status = "ABORT_NUMERIC";
  const cp::RunRead s = cp::read_run_folder(write_folder(root / "status", status), 0, 0, 1, false, false);
  CHECK(s.kind == cp::RunRead::Kind::kMismatch);
  CHECK(s.detail == "DONE status OK differs from manifest run.status");
  // REJECTED: an empty DONE result_hash and results null agree; results with a hash do not.
  Folder rejected;
  rejected.status = "REJECTED";
  rejected.done_hash.clear();
  CHECK(cp::read_run_folder(write_folder(root / "rejected", rejected), 0, 0, 1, false, false).kind ==
        cp::RunRead::Kind::kOk);
  Folder rejected_hash = rejected;
  rejected_hash.manifest_hash = std::string(64, 'a');
  const cp::RunRead rh = cp::read_run_folder(write_folder(root / "rejected_hash", rejected_hash), 0, 0, 1, false, false);
  CHECK(rh.kind == cp::RunRead::Kind::kMismatch);
  CHECK(rh.detail == "a REJECTED DONE needs an empty result_hash and manifest results null");
  // 12.7.5 writes results = null for REJECTED: a manifest without the member contradicts the REJECTED DONE.
  Folder rejected_absent = rejected;
  rejected_absent.results_member = false;
  const cp::RunRead ra =
      cp::read_run_folder(write_folder(root / "rejected_absent", rejected_absent), 0, 0, 1, false, false);
  CHECK(ra.kind == cp::RunRead::Kind::kMismatch);
  CHECK(ra.detail == "a REJECTED DONE needs an empty result_hash and manifest results null");
  // The checked manifest gives the same verdict through the function the readers share.
  const cp::DoneFile done{lg::RunStatus::OK, std::string(63, 'a') + "b", std::string(64, '0')};
  sim::serial::Value m = sim::serial::Value::object();
  sim::serial::Value run = sim::serial::Value::object();
  run.set("status", sim::serial::Value::string("OK"));
  m.set("run", std::move(run));
  sim::serial::Value results = sim::serial::Value::object();
  results.set("result_hash", sim::serial::Value::string(std::string(64, 'a')));
  m.set("results", std::move(results));
  CHECK(cp::done_manifest_mismatch(done, m).has_value());
  m.find("results")->set("result_hash", sim::serial::Value::string(done.result_hash));
  CHECK_FALSE(cp::done_manifest_mismatch(done, m).has_value());
}

TEST_CASE("CH12 12.1.2, 12.10.4: grid_err.csv of an L2 / L3 run and the summary rows of a stopped run",
          "[campaign][read]") {
  const ctest::fs::path root = ctest::fresh("read_grid_abort");
  // An OK run at effective level L2 that does not list grid_err.csv is refused; at L1 (and L0) the file
  // is not written, and its absence is valid.
  Folder l2 = ok_folder();
  l2.level = "L2";
  const cp::RunRead r2 = cp::read_run_folder(write_folder(root / "l2", l2), 0, 0, 1, true, false);
  CHECK(r2.kind == cp::RunRead::Kind::kMismatch);
  CHECK(r2.detail == "grid_err.csv is not listed in manifest log.files");
  Folder l3 = l2;
  l3.level = "L3";
  CHECK(cp::read_run_folder(write_folder(root / "l3", l3), 0, 0, 1, true, false).kind == cp::RunRead::Kind::kMismatch);
  for (const char* level : {"L0", "L1"}) {
    Folder low = ok_folder();
    low.level = level;
    INFO(level);
    CHECK(cp::read_run_folder(write_folder(root / level, low), 0, 0, 1, true, false).kind == cp::RunRead::Kind::kOk);
  }
  Folder listed = l2;
  listed.csv["grid_err.csv"] = "target_id,t_rel_us,e2_pos_m2,e2_vel_m2ps2,e2_acc_m2ps4\n";
  const cp::RunRead with_grid = cp::read_run_folder(write_folder(root / "l2_grid", listed), 0, 0, 1, true, false);
  CHECK(with_grid.kind == cp::RunRead::Kind::kOk);
  CHECK(with_grid.data.grid_err.has_value());
  // A deterministic stop: its summary.csv rows enter batch_runs.csv, so they are the fixed row set in the ABORT form
  // of 12.6.4 (a, b, y, value empty, n = 0), and the file is listed.
  Folder stopped = ok_folder();
  stopped.status = "ABORT_NUMERIC";
  CHECK(cp::read_run_folder(write_folder(root / "stopped", stopped), 0, 0, 1, true, false).kind ==
        cp::RunRead::Kind::kOk);
  Folder stopped_cut = stopped;
  stopped_cut.csv["summary.csv"] = fixed_summary(1);
  const cp::RunRead cut = cp::read_run_folder(write_folder(root / "stopped_cut", stopped_cut), 0, 0, 1, true, false);
  CHECK(cut.kind == cp::RunRead::Kind::kMismatch);
  CHECK(cut.detail == "summary.csv does not hold the fixed row set of CH12 12.6.4");
  Folder stopped_value = stopped;
  std::string text = fixed_summary();
  const std::size_t first_row = text.find('\n') + 1;
  const std::size_t first_end = text.find('\n', first_row);
  text.replace(first_row, first_end - first_row, std::string(kRowHead) + "1,FAIL_FRAC,ALL,RATIO,2,50,,0.04,50");
  stopped_value.csv["summary.csv"] = text;
  const cp::RunRead valued = cp::read_run_folder(write_folder(root / "stopped_value", stopped_value), 0, 0, 1, true,
                                                 false);
  CHECK(valued.kind == cp::RunRead::Kind::kMismatch);
  CHECK(valued.detail == "summary.csv of a stopped run is not in the ABORT form of CH12 12.6.4");
  Folder stopped_unlisted = stopped;
  stopped_unlisted.unlisted.push_back("summary.csv");
  const cp::RunRead none = cp::read_run_folder(write_folder(root / "stopped_unlisted", stopped_unlisted), 0, 0, 1,
                                               true, false);
  CHECK(none.kind == cp::RunRead::Kind::kMismatch);
  CHECK(none.detail == "summary.csv is not listed in manifest log.files");
}

namespace {

// summary.csv text of fixed_summary() with the columns e to n of data row i (0-based) replaced by `line`.
std::string with_row(std::size_t i, std::string_view line) {
  std::string text = fixed_summary();
  std::size_t from = text.find('\n') + 1;
  for (std::size_t k = 0; k < i; ++k) from = text.find('\n', from) + 1;
  text.replace(from, text.find('\n', from) - from, std::string(kRowHead) + std::string(line));
  return text;
}

// A CSV text with the 0-based column `col` removed from the header and from every row.
std::string without_column(std::string_view text, std::size_t col) {
  std::string out;
  std::size_t from = 0;
  while (from < text.size()) {
    const std::size_t nl = text.find('\n', from);
    const std::vector<std::string> cells = csv_cells(text.substr(from, nl - from));
    std::string line;
    bool first = true;
    for (std::size_t k = 0; k < cells.size(); ++k) {
      if (k == col) continue;
      if (!first) line += ',';
      line += cells[k];
      first = false;
    }
    out += line + "\n";
    from = nl + 1;
  }
  return out;
}

}  // namespace

TEST_CASE("CH12 12.6.4, 12.10.4: summary.csv cells are numbers or empty; the ABORT form needs empty a, b, y, value "
          "and n = 0",
          "[campaign][read]") {
  const ctest::fs::path root = ctest::fresh("read_summary_cells");
  Folder stopped = ok_folder();
  stopped.status = "ABORT_NUMERIC";
  // n is an int64 that is never empty (12.6.4 column table): "oops" in the first row of a stopped run is not n = 0.
  Folder bad_n = stopped;
  bad_n.csv["summary.csv"] = with_row(0, "1,FAIL_FRAC,ALL,RATIO,,,,,oops");
  const cp::RunRead rn = cp::read_run_folder(write_folder(root / "bad_n", bad_n), 0, 0, 1, true, false);
  CHECK(rn.kind == cp::RunRead::Kind::kMismatch);
  CHECK(rn.detail == "summary.csv row 1: n is not a number");
  // A nonempty a that is no float64 is not an empty a.
  Folder bad_a = stopped;
  bad_a.csv["summary.csv"] = with_row(0, "1,FAIL_FRAC,ALL,RATIO,x1,,,,0");
  const cp::RunRead ra = cp::read_run_folder(write_folder(root / "bad_a", bad_a), 0, 0, 1, true, false);
  CHECK(ra.kind == cp::RunRead::Kind::kMismatch);
  CHECK(ra.detail == "summary.csv row 1: a is not a number");
  // The same rule in the rows of an OK run: e of a count row is empty (12.6.4), "x" is not.
  const std::vector<sim::core::records::SummaryRowDef> set = lg::summary_row_set();
  std::size_t count_row = 0;
  while (set[count_row].e != 0) ++count_row;
  const sim::core::records::SummaryRowDef& d = set[count_row];
  Folder bad_e = ok_folder();
  bad_e.csv["summary.csv"] = with_row(count_row, "x," + std::string(d.metric) + "," + std::string(d.group) + "," +
                                                     std::string(sim::core::records::token(d.form)) + ",,,,,0");
  const cp::RunRead re = cp::read_run_folder(write_folder(root / "bad_e", bad_e), 0, 0, 1, true, false);
  CHECK(re.kind == cp::RunRead::Kind::kMismatch);
  CHECK(re.detail == "summary.csv row " + std::to_string(count_row + 1) + ": e is not a number");
  // Numbers and empty cells where 12.6.4 allows them are read as such.
  Folder valued = ok_folder();
  valued.csv["summary.csv"] = with_row(0, "1,FAIL_FRAC,ALL,RATIO,2,50,,0.04,50");
  const cp::RunRead rv = cp::read_run_folder(write_folder(root / "valued", valued), 0, 0, 1, true, false);
  INFO(rv.detail);
  REQUIRE(rv.kind == cp::RunRead::Kind::kOk);
  CHECK(rv.data.summary[0].a == 2.0);
  CHECK(rv.data.summary[0].b == 50.0);
  CHECK_FALSE(rv.data.summary[0].y.has_value());
  CHECK(rv.data.summary[0].value == 0.04);
  CHECK(rv.data.summary[0].n == 50);
}

TEST_CASE("CH12 12.2.1, 12.6.4, 12.10.4: summary.csv has the header of its schema before a row is read, and a real "
          "cell is finite",
          "[campaign][read]") {
  const ctest::fs::path root = ctest::fresh("read_summary_header");
  // Column 8 (a) removed from the header and from every row of a stopped run's summary: the rows keep the width of
  // the shortened header and would read as an empty a, which is the ABORT form. The header is not that of 12.6.4.
  Folder stopped = ok_folder();
  stopped.status = "ABORT_NUMERIC";
  REQUIRE(cp::read_run_folder(write_folder(root / "stopped", stopped), 0, 0, 1, true, false).kind ==
          cp::RunRead::Kind::kOk);
  Folder no_a = stopped;
  no_a.csv["summary.csv"] = without_column(fixed_summary(), 7);
  REQUIRE(no_a.csv["summary.csv"].rfind("run,status,result_hash16,e,metric,group,form,b,y,value,n\n", 0) == 0);
  const cp::RunRead ra = cp::read_run_folder(write_folder(root / "no_a", no_a), 0, 0, 1, true, false);
  CHECK(ra.kind == cp::RunRead::Kind::kMismatch);
  CHECK(ra.detail == "summary.csv does not have the header of CH12 12.6.4");
  // The same in an OK run, and the twelve names in another order (a and b exchanged in the header only).
  Folder ok_no_a = ok_folder();
  ok_no_a.csv["summary.csv"] = without_column(fixed_summary(), 7);
  const cp::RunRead roa = cp::read_run_folder(write_folder(root / "ok_no_a", ok_no_a), 0, 0, 1, true, false);
  CHECK(roa.kind == cp::RunRead::Kind::kMismatch);
  CHECK(roa.detail == "summary.csv does not have the header of CH12 12.6.4");
  Folder swapped = ok_folder();
  std::string text = fixed_summary();
  text.replace(0, kSummaryHeader.size(), "run,status,result_hash16,e,metric,group,form,b,a,y,value,n");
  swapped.csv["summary.csv"] = text;
  const cp::RunRead rs = cp::read_run_folder(write_folder(root / "swapped", swapped), 0, 0, 1, true, false);
  CHECK(rs.kind == cp::RunRead::Kind::kMismatch);
  CHECK(rs.detail == "summary.csv does not have the header of CH12 12.6.4");
  // 12.2.2 writes finite reals only (12.2.1: a nonfinite value is E-NUM at the producer): "nan" and "inf" in a real
  // cell of an OK run are no numbers of their column, as "x1" is not.
  struct Bad {
    const char* line;
    const char* detail;
  };
  const Bad bad[] = {{"1,FAIL_FRAC,ALL,RATIO,2,50,,nan,50", "summary.csv row 1: value is not a number"},
                     {"1,FAIL_FRAC,ALL,RATIO,inf,50,,0.04,50", "summary.csv row 1: a is not a number"},
                     {"1,FAIL_FRAC,ALL,RATIO,2,-inf,,0.04,50", "summary.csv row 1: b is not a number"}};
  int i = 0;
  for (const Bad& b : bad) {
    INFO(b.line);
    Folder f = ok_folder();
    f.csv["summary.csv"] = with_row(0, b.line);
    const cp::RunRead r = cp::read_run_folder(write_folder(root / ("nonfinite" + std::to_string(i++)), f), 0, 0, 1,
                                              true, false);
    CHECK(r.kind == cp::RunRead::Kind::kMismatch);
    CHECK(r.detail == b.detail);
  }
}
