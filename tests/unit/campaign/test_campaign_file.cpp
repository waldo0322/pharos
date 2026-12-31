// SPDX-License-Identifier: MIT
// tests/unit/campaign/test_campaign_file.cpp: the campaign file alone (CH10 10.8.1 - 10.8.3, 10.8.5, 10.8.6):
// TV-SCN-005, [[exclude]] keeping the cell numbers (TST-SCN-021), exclude value matching by schema type, H_cdef,
// the t1_double conditions (TST-SCN-025 file part), detail runs and the stage plans.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <vector>

#include "app/campaign_file.hpp"
#include "log/level.hpp"
#include "core/config/resolve.hpp"
#include "core/config/values.hpp"
#include "core/serial/toml_tree.hpp"
#include "unit/campaign/campaign_test_util.hpp"

namespace cp = sim::app::campaign;
namespace cfg = sim::core::config;
using ctest::fs::path;

namespace {

cp::CampaignFile read_ok(const path& file) {
  cp::CampaignFileResult r = cp::read_campaign_file(file, ctest::schema(), cfg::DiskFileSource(), ctest::repo_root());
  for (const cfg::Message& m : r.log.messages()) UNSCOPED_INFO(m.line());
  REQUIRE(r.file.has_value());
  return std::move(*r.file);
}

std::string value_text(const sim::serial::TomlValue& v) { return cfg::value_text(v); }

// The cell as "(arm, value of each axis key)" in the TV-SCN-005 notation.
std::string cell_text(const cp::CampaignFile& f, std::int64_t cell) {
  const cp::CellPos p = cp::cell_pos(f, cell);
  std::string s = "(" + (p.arm ? f.arms[*p.arm].name : std::string("-"));
  for (std::size_t l = 0; l < f.axes.size(); ++l) {
    const auto& row = f.axes[l].values[p.index[l]];
    s += ", ";
    if (row.size() == 1) {
      s += value_text(row.front());
    } else {
      s += "[";
      for (std::size_t q = 0; q < row.size(); ++q) s += (q == 0 ? "" : ", ") + value_text(row[q]);
      s += "]";
    }
  }
  return s + ")";
}

}  // namespace

TEST_CASE("TV-SCN-005: cells and run IDs of exp_load_ladder.toml (EQ-10-020, EQ-10-021)", "[campaign][tv][TST-SCN-021]") {
  const path file = ctest::repo_root() / "campaigns" / "exp_load_ladder.toml";
  const cp::CampaignFile f = read_ok(file);
  CHECK(f.id == "LOAD-LADDER");
  // The vector quotes the whole file.
  const auto vector = sim::serial::parse_toml(ctest::read_text(ctest::repo_root() / "tests/vectors/TV-SCN-005.toml"));
  REQUIRE(vector.ok());
  CHECK(vector.root.find("case")->as_array().at(0).find_path("input.campaign")->as_string() == ctest::read_text(file));
  REQUIRE(f.arms.size() == 3);
  REQUIRE(f.axes.size() == 2);
  CHECK(f.axes[0].zipped);
  CHECK(cp::cell_count(f) == 90);
  CHECK(cell_text(f, 0) == "(Static-EDF, [\"NONE\", 300], 50)");
  CHECK(cell_text(f, 1) == "(Static-EDF, [\"NONE\", 300], 100)");
  CHECK(cell_text(f, 47) == "(Static-WMDD, [\"SCHEDULED\", 300], 400)");
  CHECK(cell_text(f, 89) == "(VKB-EDF, [\"SCHEDULED\", 600], 500)");
  CHECK(cp::run_id(f.id, 47, 7) == "LOAD-LADDER/c00047/r00007");
  CHECK(cp::run_id("EXP-X", 123456, 4294967295u) == "EXP-X/c123456/r4294967295");
  // EQ-10-020 and its inverse agree on every cell.
  for (std::int64_t nu = 0; nu < cp::cell_count(f); ++nu) CHECK(cp::cell_number(f, cp::cell_pos(f, nu)) == nu);
  // L4 values of cell 47: campaign.set, the arm's set, then the axis keys in file order.
  const std::vector<cfg::Assignment> v = cp::cell_values(f, 47);
  REQUIRE(v.size() == 6);
  CHECK(v[0].path == "evaluation.cap.axis");
  CHECK(v[1].path == "models.MDL-RRM-DECOVH-v1");
  CHECK(value_text(v[1].value) == "\"ZERO\"");
  CHECK(v[2].path == "policy.plugins");
  CHECK(value_text(v[2].value) == "[\"ALG-EDF-v1\", \"ALG-WMDD-v1\"]");
  CHECK(v[3].path == "models.MDL-RRM-SEARCH-v1");
  CHECK(v[4].path == "search.dwells_per_frame");
  CHECK(v[5].path == "target_group[ac].count");
  CHECK(value_text(v[5].value) == "400");
}

TEST_CASE("TST-SCN-021: [[exclude]] removes cells and keeps every cell number (REQ-SCN-021)", "[campaign][TST-SCN-021]") {
  const path dir = ctest::fresh("exclude");
  const std::string text = R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "EXCL-1"
base = "@BASE@"
master_seed = 7
cell_kind = "LOOK"

[[arm]]
name = "A"
[[arm]]
name = "B"

[[axis]]
keys = ["target[t].preset", "run.end_us"]
values = [["T1", 30000000], ["T2", 30000000]]

[[axis]]
key = "track_class.aircraft.weight"
values = [1.0, 2.0, 3.0]

[[exclude]]
match = [{ key = "arm", value = "B" }, { key = "target[t].preset", value = "T2" }, { key = "track_class.aircraft.weight", value = 2 }]
)";
  const cp::CampaignFile f = read_ok(ctest::write_campaign(dir, "excl.toml", text));
  REQUIRE(cp::cell_count(f) == 12);
  std::vector<std::int64_t> out;
  for (std::int64_t nu = 0; nu < 12; ++nu)
    if (cp::excluded(f, ctest::schema(), nu)) out.push_back(nu);
  // (B, T2, 2.0) = ((1 * 2 + 1) * 3 + 1) = 10: the integer 2 equals 2.0 on a float64 key (JCS of J after conversion).
  CHECK(out == std::vector<std::int64_t>{10});
  // The numbers of the other cells are those of the campaign without the exclude.
  CHECK(cell_text(f, 11) == "(B, [\"T2\", 30000000], 3.0)");
  CHECK(cell_text(f, 9) == "(B, [\"T2\", 30000000], 1.0)");
  // cells[].values of the manifest: every key of the zipped axis.
  const sim::serial::Value v = cp::cell_axis_values(f, 10);
  REQUIRE(v.find("target[t].preset") != nullptr);
  CHECK(v.find("target[t].preset")->as_string() == "T2");
  CHECK(v.find("run.end_us")->as_string() == "30000000");   // J maps integers to decimal strings (EQ-10-002)
}

TEST_CASE("H_cdef ignores title, description, axis names and arm labels (CH10 10.8.6)", "[campaign]") {
  const path dir = ctest::fresh("cdef");
  const std::string a = R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"
title = "first title"

[campaign]
id = "CDEF-1"
base = "@BASE@"
master_seed = 7
cell_kind = "LOOK"

[[arm]]
name = "A"
label = "first"

[[axis]]
name = "x"
key = "run.end_us"
values = [30000000]
)";
  std::string b = a;
  const std::string title = "title = \"first title\"";
  b.replace(b.find(title), title.size(), "title = \"other title\"\ndescription = \"text\"");
  b.replace(b.find("\"first\""), 7, "\"second\"");
  b.replace(b.find("name = \"x\""), 10, "name = \"y\"");
  std::string c = a;
  c.replace(c.find("master_seed = 7"), 15, "master_seed = 8");
  const std::string ha = cp::definition_hash(read_ok(ctest::write_campaign(dir, "a.toml", a)));
  const std::string hb = cp::definition_hash(read_ok(ctest::write_campaign(dir, "b.toml", b)));
  const std::string hc = cp::definition_hash(read_ok(ctest::write_campaign(dir, "c.toml", c)));
  CHECK(ha.size() == 64);
  CHECK(ha == hb);
  CHECK(ha != hc);
}

TEST_CASE("TST-SCN-025 (file part): conditions 1 - 2 of the t1_double AUTO rule (CH10 10.8.5)", "[campaign]") {
  const auto base_tree = [](std::string_view scenario) {
    const std::string bytes = ctest::read_text(ctest::repo_root() / "scenarios" / path(std::string(scenario) + ".toml"));
    const sim::serial::TomlParseResult r = sim::serial::parse_toml(bytes);
    REQUIRE(r.ok());
    return r.root;
  };
  const sim::serial::TomlValue blair = base_tree("scn_blair_t1");
  const cp::CampaignFile all = read_ok(ctest::repo_root() / "campaigns" / "blair96_all.toml");
  CHECK(cp::t1_double_conditions(all, blair, false));
  CHECK_FALSE(cp::t1_double_conditions(all, blair, true));   // a cell excluded

  const path dir = ctest::fresh("t1double");
  const std::string head = R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "T1D"
base = "@BASE@"
master_seed = 1996
cell_kind = "DECISION"

[[axis]]
keys = ["target[t].preset", "run.end_us"]
)";
  const cp::CampaignFile no_t6 = read_ok(ctest::write_campaign(
      dir, "no_t6.toml",
      head + "values = [[\"T1\", 1], [\"T2\", 1], [\"T3\", 1], [\"T4\", 1], [\"T5\", 1]]\n"));
  CHECK_FALSE(cp::t1_double_conditions(no_t6, blair, false));
  const cp::CampaignFile t1_twice = read_ok(ctest::write_campaign(
      dir, "t1_twice.toml",
      head + "values = [[\"T1\", 1], [\"T1\", 1], [\"T2\", 1], [\"T3\", 1], [\"T4\", 1], [\"T5\", 1], [\"T6\", 1]]\n"));
  CHECK_FALSE(cp::t1_double_conditions(t1_twice, blair, false));
  const cp::CampaignFile ladder = read_ok(ctest::repo_root() / "campaigns" / "exp_load_ladder.toml");
  CHECK_FALSE(cp::t1_double_conditions(ladder, base_tree("scn_load_base"), false));
  // Condition 1: the same axis on a base with a target group is not the Blair aggregation.
  CHECK_FALSE(cp::t1_double_conditions(all, base_tree("scn_load_base"), false));
}

TEST_CASE("CH10 10.8.1: N_c above 1 000 000 is refused without forming the product (EQ-10-020)", "[campaign]") {
  // Eight axes of 256 values give 2^64 cells, which an int64 product overflows (to 0 in two's complement)
  // before the limit is compared. Each factor is checked against the limit left by the product so far.
  const auto file_of = [](std::size_t arms, std::vector<std::size_t> sizes) {
    cp::CampaignFile f;
    f.arms.resize(arms);
    for (const std::size_t n : sizes) {
      cp::Axis a;
      a.keys = {"run.end_us"};
      a.values.assign(n, std::vector<sim::serial::TomlValue>{sim::serial::TomlValue::integer(1)});
      f.axes.push_back(std::move(a));
    }
    return f;
  };
  CHECK_FALSE(cp::cell_count(file_of(0, std::vector<std::size_t>(8, 256))).has_value());
  CHECK_FALSE(cp::cell_count(file_of(2, std::vector<std::size_t>(8, 256))).has_value());
  // The limit itself is allowed, one more is not; the arm count is the first factor.
  CHECK(cp::cell_count(file_of(0, {1000, 1000})) == std::int64_t{1'000'000});
  CHECK_FALSE(cp::cell_count(file_of(0, {1000, 1001})).has_value());
  CHECK(cp::cell_count(file_of(4, {250, 1000})) == std::int64_t{1'000'000});
  CHECK_FALSE(cp::cell_count(file_of(2, {1000, 1000})).has_value());
  CHECK(cp::cell_count(file_of(0, {})) == std::int64_t{1});
  CHECK(cp::kMaxCells == 1'000'000);
}

TEST_CASE("Detail runs and run numbers of both stages (CH10 10.8.3, CH12 12.1a.2)", "[campaign][TST-LOG-004]") {
  CHECK(cp::stage1_run(100, 0) == 100);
  CHECK(cp::stage2_run(100, 200, 0) == 300);   // stage 2 continues after N1 (REQ-SCN-023: r0 + 200)
  // n_dr counts stage-1 indices j = r - r0, not run numbers; stage-2 runs are never detail runs. run_one passes the
  // campaign position of CampaignCellRef to the logs unit's rule.
  namespace lg = sim::log;
  lg::LoggingConfig l;
  l.level = lg::LogLevel::L1;
  l.detail_runs_per_cell = 2;
  CHECK(lg::effective_level(l, lg::CampaignRunPos{false, 100, 100}) == lg::LogLevel::L3);
  CHECK(lg::effective_level(l, lg::CampaignRunPos{false, 101, 100}) == lg::LogLevel::L3);
  CHECK(lg::effective_level(l, lg::CampaignRunPos{false, 102, 100}) == lg::LogLevel::L1);
  CHECK(lg::effective_level(l, lg::CampaignRunPos{true, 100, 0}) == lg::LogLevel::L1);
  CHECK(lg::effective_level(l, std::nullopt) == lg::LogLevel::L1);
}
