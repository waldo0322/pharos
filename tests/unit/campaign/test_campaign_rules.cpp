// SPDX-License-Identifier: MIT
// tests/unit/campaign/test_campaign_rules.cpp: the campaign rules of CH10 10.8.1, 10.8.5 and 10.8.6 (TST-SCN-024,
// TST-SCN-025): CFG_CAMPAIGN, CFG_CAMPAIGN_CONFLICT, CFG_FAIRNESS, W-CAMPDUP, the t1_double judgement, and a
// campaign with one bad cell that starts no run (exit code 2).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "app/campaign.hpp"
#include "core/config/resolve.hpp"
#include "core/serial/json.hpp"
#include "unit/campaign/campaign_test_util.hpp"

namespace cp = sim::app::campaign;
namespace cfg = sim::core::config;
using ctest::fs::path;

namespace {

const std::string kHead = R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "RULES"
base = "@BASE@"
master_seed = 7
cell_kind = "LOOK"
)";

// Lines of the file check (S0, S1) of one campaign text.
std::vector<std::string> file_lines(const path& dir, std::string_view name, const std::string& text) {
  const cp::CampaignFileResult r =
      cp::read_campaign_file(ctest::write_campaign(dir, name, text), ctest::schema(), cfg::DiskFileSource(), ctest::repo_root());
  std::vector<std::string> out;
  for (const cfg::Message& m : r.log.messages()) out.push_back(m.line());
  return out;
}

bool has(const std::vector<std::string>& lines, std::string_view a, std::string_view b = {}) {
  return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) {
    return l.find(a) != std::string::npos && (b.empty() || l.find(b) != std::string::npos);
  });
}

std::string dump(const std::vector<std::string>& lines) {
  std::string s;
  for (const std::string& l : lines) s += l + "\n";
  return s;
}

}  // namespace

TEST_CASE("TST-SCN-024: CFG_CAMPAIGN_CONFLICT when an arm and an axis set the same path", "[campaign][rules]") {
  const path dir = ctest::fresh("rules_conflict");
  const auto lines = file_lines(dir, "c.toml", kHead + R"(
[[arm]]
name = "A"
set = [ { key = "run.end_us", value = 30000000 } ]

[[axis]]
key = "run.end_us"
values = [20000000, 25000000]
)");
  INFO(dump(lines));
  CHECK(has(lines, "E-CFG CFG_CAMPAIGN_CONFLICT", "run.end_us"));
  // campaign.set against an axis, and a path given twice in campaign.set.
  const auto lines2 = file_lines(dir, "c2.toml", R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "RULES"
base = "@BASE@"
master_seed = 7
cell_kind = "LOOK"
set = [ { key = "run.end_us", value = 1 }, { key = "track_class.aircraft.weight", value = 1.0 }, { key = "track_class.aircraft.weight", value = 2.0 } ]

[[axis]]
key = "run.end_us"
values = [20000000]
)");
  INFO(dump(lines2));
  CHECK(has(lines2, "CFG_CAMPAIGN_CONFLICT", "run.end_us"));
  CHECK(has(lines2, "CFG_CAMPAIGN_CONFLICT", "track_class.aircraft.weight"));
  // Two arms may set the same path (a cell has one arm).
  const auto lines3 = file_lines(dir, "c3.toml", kHead + R"(
[[arm]]
name = "A"
set = [ { key = "run.end_us", value = 30000000 } ]
[[arm]]
name = "B"
set = [ { key = "run.end_us", value = 40000000 } ]
)");
  CHECK(lines3.empty());
}

TEST_CASE("TST-SCN-024: CFG_CAMPAIGN for structure errors and per-campaign keys", "[campaign][rules]") {
  const path dir = ctest::fresh("rules_campaign");
  // An axis that changes logging.level (keys equal in every cell, 10.8.1).
  CHECK(has(file_lines(dir, "a.toml", kHead + "\n[[axis]]\nkey = \"logging.level\"\nvalues = [\"L1\", \"L3\"]\n"),
            "E-CFG CFG_CAMPAIGN", "logging.level"));
  // An arm that sets evaluation.stat.runs_look_metric.
  CHECK(has(file_lines(dir, "b.toml",
                       kHead + "\n[[arm]]\nname = \"A\"\nset = [ { key = \"evaluation.stat.runs_look_metric\", value = 20 } ]\n"),
            "E-CFG CFG_CAMPAIGN", "evaluation.stat.runs_look_metric"));
  // A zipped value of the wrong length, an empty axis, neither key nor keys.
  CHECK(has(file_lines(dir, "c.toml", kHead + "\n[[axis]]\nkeys = [\"run.end_us\", \"target[t].preset\"]\nvalues = [[1]]\n"),
            "E-CFG CFG_CAMPAIGN", "axis[0].values[0]"));
  CHECK(has(file_lines(dir, "d.toml", kHead + "\n[[axis]]\nkey = \"run.end_us\"\nvalues = []\n"), "E-CFG CFG_CAMPAIGN"));
  CHECK(has(file_lines(dir, "e.toml", kHead + "\n[[axis]]\nvalues = [1]\n"), "E-CFG CFG_CAMPAIGN", "axis[0]"));
  // No base scenario file.
  std::string missing = kHead;
  missing.replace(missing.find("@BASE@"), 6, "no_such_scenario.toml");
  CHECK(has(file_lines(dir, "f.toml", missing), "E-CFG CFG_CAMPAIGN", "campaign.base"));
  // [[pair]] without [[arm]], a KM metric in a pair, an exclude key that is no axis key.
  CHECK(has(file_lines(dir, "g.toml", kHead + "\n[[pair]]\nhypothesis = \"H-1\"\nbase = \"A\"\nmetrics = [1]\n"),
            "E-CFG CFG_CAMPAIGN", "pair.base"));
  CHECK(has(file_lines(dir, "h.toml",
                       kHead + "\n[[arm]]\nname = \"A\"\n[[arm]]\nname = \"B\"\n[[pair]]\nhypothesis = \"H-1\"\nbase = \"A\"\n"
                               "metrics = [1, 74]\n"),
            "E-CFG CFG_CAMPAIGN", "pair"));
  CHECK(has(file_lines(dir, "i.toml", kHead + "\n[[exclude]]\nmatch = [ { key = \"run.end_us\", value = 1 } ]\n"),
            "E-CFG CFG_CAMPAIGN", "run.end_us"));
  // Required keys, file kind, sections a campaign file cannot hold.
  CHECK(has(file_lines(dir, "j.toml", "[meta]\nkind = \"CAMPAIGN\"\nformat_version = \"1.0\"\n[campaign]\nbase = \"@BASE@\"\n"
                                      "master_seed = 1\ncell_kind = \"LOOK\"\n"),
            "E-CFG CFG_REQUIRED", "campaign.id"));
  CHECK(has(file_lines(dir, "k.toml", "[meta]\nkind = \"SCENARIO\"\nformat_version = \"1.0\"\n"), "E-CFG CFG_FILE_KIND"));
  CHECK(has(file_lines(dir, "l.toml", kHead + "\n[radar]\npt_w = 1.0\n"), "E-CFG CFG_SECTION_NOT_ALLOWED", "radar"));
  CHECK(has(file_lines(dir, "m.toml", kHead + "\n[[arm]]\nname = \"bad name\"\n"), "E-CFG CFG_RANGE", "arm[0].name"));
}

TEST_CASE("TST-SCN-024: evaluation.cap.axis must be an axis key (S2 campaign rule)", "[campaign][rules]") {
  const path dir = ctest::fresh("rules_cap");
  const path file = ctest::write_campaign(dir, "cap.toml", R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "CAP"
base = "@BASE@"
master_seed = 7
cell_kind = "DECISION"
set = [ { key = "evaluation.cap.axis", value = "run.end_us" } ]

[[axis]]
keys = ["target[t].preset", "run.end_us"]
values = [["T1", 30000000], ["T2", 30000000]]
)");
  const cp::PrepareResult r = cp::prepare_campaign(file, {}, false, ctest::shared());
  INFO(dump(r.lines));
  // run.end_us is an axis key here, so the rule holds; a key that is not one fails.
  CHECK_FALSE(r.error);
  REQUIRE(r.campaign.has_value());
  REQUIRE(r.campaign->capacity_key.has_value());
  CHECK(r.campaign->capacity_key->axis == 0);
  CHECK(r.campaign->capacity_key->key == 1);
  std::string text = ctest::read_text(file);
  const std::string cap = "value = \"run.end_us\"";
  text.replace(text.find(cap), cap.size(), "value = \"track_class.aircraft.weight\"");
  ctest::write_text(file, text);
  const cp::PrepareResult bad = cp::prepare_campaign(file, {}, false, ctest::shared());
  INFO(dump(bad.lines));
  CHECK(bad.error);
  CHECK(has(bad.lines, "E-CFG CFG_CAMPAIGN", "evaluation.cap.axis"));
}

TEST_CASE("TST-SCN-025: the t1_double judgement of blair96_all.toml and of an axis without T1 - T6 (REQ-SCN-025)",
          "[campaign][rules]") {
  const path blair = ctest::repo_root() / "campaigns" / "blair96_all.toml";
  const cp::PrepareResult r = cp::prepare_campaign(blair, {}, false, ctest::shared());
  INFO(dump(r.lines));
  REQUIRE(r.campaign.has_value());
  CHECK(r.campaign->t1_double);
  CHECK(r.campaign->file.cell_kind == cp::CellKind::kDecision);
  CHECK(r.campaign->n1 == 200);
  CHECK(r.campaign->n2 == 1000);
  CHECK(r.campaign->cells.size() == 6);
  CHECK(r.campaign->base_files.size() == 4);   // the scenario file and its three presets
  // An axis that does not hold T1 - T6 (condition 2 of CH10 10.8.5): OFF, and the campaign is valid.
  const path dir = ctest::fresh("rules_t1");
  const path two = ctest::write_campaign(dir, "two.toml", R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "T1D"
base = "@BASE@"
master_seed = 7
cell_kind = "LOOK"

[[axis]]
keys = ["target[t].preset", "run.end_us"]
values = [["T1", 30000000], ["T2", 30000000]]
)");
  const cp::PrepareResult off = cp::prepare_campaign(two, {}, false, ctest::shared());
  INFO(dump(off.lines));
  CHECK_FALSE(off.error);
  REQUIRE(off.campaign.has_value());
  CHECK_FALSE(off.campaign->t1_double);
}

TEST_CASE("CFG_FAIRNESS and W-CAMPDUP across cells (CH10 10.8.6)", "[campaign][rules]") {
  const path dir = ctest::fresh("rules_fair");
  const std::string head = R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "FAIR"
base = "@BASE@"
master_seed = 7
cell_kind = "LOOK"
arm_role = "POLICY"
)";
  // Arm B changes a key outside the policy keys: refused for every pair of cells with the same axis values.
  const path unfair = ctest::write_campaign(dir, "unfair.toml", head + R"(
[[arm]]
name = "A"
[[arm]]
name = "B"
set = [ { key = "track_class.aircraft.weight", value = 2.0 } ]
)");
  const cp::PrepareResult r = cp::prepare_campaign(unfair, {}, false, ctest::shared());
  INFO(dump(r.lines));
  CHECK(r.error);
  CHECK(has(r.lines, "E-CFG CFG_FAIRNESS campaign:c0", "track_class.aircraft.weight"));
  // Arm B puts the target into an extra track class inherited from aircraft (with the ALG-EDF-v1 table
  // the class needs). The resolved track_class.spare leaves exist in cell 1 only and the track_class.aircraft leaves
  // in cell 0 only: differences on the union of the leaf paths (no W-CFGINACTIVE removed them), each with "-" for
  // the cell without the leaf. The alg.edf tables are policy keys and give no message.
  const path extra = ctest::write_campaign(dir, "extra.toml", head + R"(
[[arm]]
name = "A"
[[arm]]
name = "B"
set = [ { key = "track_class.spare.inherit", value = "aircraft" },
        { key = "target[t].track_class", value = "spare" },
        { key = "alg.edf.spare.band_edges_m", value = [0.0] },
        { key = "alg.edf.spare.period_us", value = [1000000] },
        { key = "alg.edf.spare.k", value = [1] } ]
)");
  const cp::PrepareResult x = cp::prepare_campaign(extra, {}, false, ctest::shared());
  INFO(dump(x.lines));
  CHECK(x.error);
  CHECK(has(x.lines, "E-CFG CFG_FAIRNESS campaign:c0 track_class.spare.", " = -: differs from cell 1 ("));
  CHECK(has(x.lines, "E-CFG CFG_FAIRNESS campaign:c0 track_class.aircraft.", "differs from cell 1 (-)"));
  CHECK_FALSE(has(x.lines, "CFG_FAIRNESS", "alg.edf."));
  // Arms equal outside the policy keys pass; two cells with one H_cfg give W-CAMPDUP (a warning).
  const path same = ctest::write_campaign(dir, "same.toml", head + R"(
[[arm]]
name = "A"
[[arm]]
name = "B"
set = [ { key = "policy.plugins", value = ["ALG-EDF-v1"] } ]
)");
  const cp::PrepareResult s = cp::prepare_campaign(same, {}, false, ctest::shared());
  INFO(dump(s.lines));
  CHECK_FALSE(s.error);
  REQUIRE(s.campaign.has_value());
  CHECK(has(s.lines, "W-CAMPDUP CFG_CAMPDUP campaign:c0"));
  REQUIRE(s.campaign->warnings.size() == 1);
  CHECK(s.campaign->warnings[0].code == "W-CAMPDUP");
  CHECK(s.campaign->warnings[0].cell == 1);
  CHECK(s.campaign->warnings[0].message.find("same configuration hash as cell 0") != std::string::npos);
}

TEST_CASE("REQ-SCN-024: one bad cell stops the campaign before any run (exit code 2)", "[campaign][rules]") {
  const path dir = ctest::fresh("rules_badcell");
  const path file = ctest::write_campaign(dir, "bad.toml", R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "BAD-CELL"
base = "@BASE@"
master_seed = 7
cell_kind = "LOOK"
set = [ { key = "evaluation.stat.runs_look_metric", value = 10 } ]

[[axis]]
key = "run.end_us"
values = [20000000, -5, 30000000]
)");
  std::vector<std::string> err;
  cp::CampaignRequest req;
  req.campaign_file = file;
  req.out_root = dir / "out";
  req.threads = 2;
  const cp::CampaignOutcome o = cp::run_campaign(req, ctest::shared(), [&](std::string_view l) { err.emplace_back(l); });
  INFO(dump(err));
  CHECK(o.exit_code == 2);
  CHECK(has(err, "campaign:c1", "CFG_RANGE"));
  std::error_code ec;
  CHECK_FALSE(std::filesystem::exists(dir / "out" / "BAD-CELL", ec));
}

TEST_CASE("CH10 10.8.1: [[pair]] elements: metrics 81 and 88 are not paired, a repeated element is CFG_RANGE",
          "[campaign][rules]") {
  const path dir = ctest::fresh("rules_pair");
  // kHead holds lines 1 - 9, the two arms lines 10 - 13; [[pair]] is line 14 and its third key is line 17.
  const std::string arms = kHead + "[[arm]]\nname = \"A\"\n[[arm]]\nname = \"B\"\n";
  const auto pair_lines = [&](std::string_view name, const std::string& pair) {
    return file_lines(dir, name, arms + "[[pair]]\nhypothesis = \"H-1\"\nbase = \"A\"\n" + pair);
  };
  // CH11 11.10.10: 81 is a policy-independent diagnostic and 88 is not paired. CFG_CAMPAIGN at the element (an
  // out-of-range pair.* value); in "metrics = [1, 81, 88]" (line 17) the elements start at columns 12, 15 and 19.
  const auto refused = pair_lines("refused.toml", "metrics = [1, 81, 88]\n");
  INFO(dump(refused));
  REQUIRE(refused.size() == 2);
  CHECK(has(refused, "E-CFG CFG_CAMPAIGN ", "refused.toml:17:15 pair[0].metrics[1] = 81: "));
  CHECK(has(refused, "E-CFG CFG_CAMPAIGN ", "refused.toml:17:19 pair[0].metrics[2] = 88: "));
  // A metric listed twice: CFG_RANGE at the second occurrence only ("metrics = [1, 3, 1]": column 18).
  const auto twice = pair_lines("twice.toml", "metrics = [1, 3, 1]\n");
  INFO(dump(twice));
  REQUIRE(twice.size() == 1);
  CHECK(has(twice, "E-CFG CFG_RANGE ", "twice.toml:17:18 pair[0].metrics[2] = 1: "));
  // An arm listed twice in pair.arms: in "arms = [\"B\", \"B\"]" (line 17) the second element starts at column 14.
  const auto arms_twice = pair_lines("arms_twice.toml", "arms = [\"B\", \"B\"]\nmetrics = [1]\n");
  INFO(dump(arms_twice));
  REQUIRE(arms_twice.size() == 1);
  CHECK(has(arms_twice, "E-CFG CFG_RANGE ", "arms_twice.toml:17:14 pair[0].arms[1] = \"B\": "));
  // An arm that is pair.base or no arm of the campaign stays CFG_CAMPAIGN, at the element.
  const auto bad_arm = pair_lines("bad_arm.toml", "arms = [\"A\", \"C\"]\nmetrics = [1]\n");
  INFO(dump(bad_arm));
  REQUIRE(bad_arm.size() == 2);
  CHECK(has(bad_arm, "E-CFG CFG_CAMPAIGN ", "bad_arm.toml:17:9 pair[0].arms[0] = \"A\": "));
  CHECK(has(bad_arm, "E-CFG CFG_CAMPAIGN ", "bad_arm.toml:17:14 pair[0].arms[1] = \"C\": "));
  // The valid declaration has no message.
  CHECK(pair_lines("good.toml", "arms = [\"B\"]\nmetrics = [1, 3, 38, 87, 89]\n").empty());
}

TEST_CASE("CH10 10.5.4: the load-estimate tables of a campaign are those of campaign.base, once per campaign",
          "[campaign][rules]") {
  // SCN-BLAIR-T1 takes alg.edf.aircraft from its preset std_edf_cal_blair6 (CH10 10.7.5: seven bands, k = 1, the
  // periods of table blair6, CH15 TV-EXP-015). An arm and --set change those periods in the cells; the baseline of the
  // load estimate keeps the base scenario's declaration (layers 2 - 3).
  const path dir = ctest::fresh("rules_base_edf");
  const path file = ctest::write_campaign(dir, "edf.toml", kHead + R"(arm_role = "POLICY"

[[arm]]
name = "SLOW"
[[arm]]
name = "FAST"
set = [ { key = "alg.edf.aircraft.period_us", value = [500000, 500000, 500000, 500000, 500000, 500000, 500000] } ]
)");
  const auto period_of = [](const cp::PreparedCell& c) {
    REQUIRE(c.resolved.config.has_value());
    const sim::serial::TomlValue* v = c.resolved.config->find("alg.edf.aircraft.period_us");
    REQUIRE(v != nullptr);
    return v->as_array().front().as_int();
  };
  for (const std::vector<std::string>& set_list :
       {std::vector<std::string>{},
        std::vector<std::string>{
            "alg.edf.aircraft.period_us=[2000000, 2000000, 2000000, 2000000, 2000000, 2000000, 2000000]"}}) {
    const cp::PrepareResult r = cp::prepare_campaign(file, set_list, false, ctest::shared());
    INFO(dump(r.lines));
    CHECK_FALSE(r.error);
    REQUIRE(r.campaign.has_value());
    const auto& base = r.campaign->base_edf;
    REQUIRE(base.size() == 1);
    const auto it = base.find("aircraft");
    REQUIRE(it != base.end());
    CHECK(it->second.band_edges_m == std::vector<double>{0.0, 20000.0, 40000.0, 60000.0, 80000.0, 100000.0, 120000.0});
    CHECK(it->second.period_us ==
          std::vector<sim::Time>{1'000'000, 1'000'000, 1'000'000, 980'000, 910'000, 730'000, 530'000});
    CHECK(it->second.k == std::vector<std::int64_t>{1, 1, 1, 1, 1, 1, 1});
    // The cells carry the changed tables: the arm's 0.5 s in cell 1, or the --set value in both cells.
    REQUIRE(r.campaign->cells.size() == 2);
    CHECK(period_of(r.campaign->cells[0]) == (set_list.empty() ? 1'000'000 : 2'000'000));
    CHECK(period_of(r.campaign->cells[1]) == (set_list.empty() ? 500'000 : 2'000'000));
  }
}

TEST_CASE("CH10 10.5.4: a base table that only an arm completes is no baseline: scenario.load is null",
          "[campaign][rules]") {
  // The base declares period_us and k of alg.edf.aircraft but no band edges; the arm supplies
  // band_edges_m = [0.0], so the cell's C passes X3. The layer 2 - 3 table is incomplete, so the load estimate has no
  // table for the target's class: no load is estimated and W-HIGHLOAD is not checked (10.5.4).
  const path dir = ctest::fresh("rules_partial_base");
  std::string base = ctest::read_text(ctest::repo_root() / "scenarios" / "scn_blair_t1.toml");
  const std::string shared_table = ", \"std_edf_cal_blair6\"";
  REQUIRE(base.find(shared_table) != std::string::npos);
  base.erase(base.find(shared_table), shared_table.size());
  base += "\n[alg.edf.aircraft]\nperiod_us = [1000000]\nk = [1]\n";
  ctest::write_text(dir / "partial_t1.toml", base);
  const path file = ctest::write_campaign(dir, "partial.toml", R"([meta]
kind = "CAMPAIGN"
format_version = "1.0"

[campaign]
id = "PARTIAL"
base = "partial_t1.toml"
master_seed = 7
cell_kind = "LOOK"
set = [ { key = "evaluation.stat.runs_look_metric", value = 10 }, { key = "run.end_us", value = 2000000 } ]

[[arm]]
name = "A"
set = [ { key = "alg.edf.aircraft.band_edges_m", value = [0.0] } ]
)");
  const cp::PrepareResult r = cp::prepare_campaign(file, {}, false, ctest::shared());
  INFO(dump(r.lines));
  REQUIRE_FALSE(r.error);
  REQUIRE(r.campaign.has_value());
  CHECK(r.campaign->base_edf.count("aircraft") == 0);
  std::vector<std::string> err;
  cp::CampaignRequest req;
  req.campaign_file = file;
  req.out_root = dir / "out";
  req.threads = 2;
  const cp::CampaignOutcome o = cp::run_campaign(req, ctest::shared(), [&](std::string_view l) { err.emplace_back(l); });
  INFO(dump(err));
  REQUIRE(o.exit_code == 0);
  const std::string manifest = ctest::read_text(dir / "out" / "PARTIAL" / "c00000" / "r00000" / "manifest.json");
  const sim::serial::JsonParseResult m = sim::serial::parse_json(manifest);
  REQUIRE(m.ok);
  const sim::serial::Value* scenario = m.value.find("scenario");
  REQUIRE(scenario != nullptr);
  const sim::serial::Value* load = scenario->find("load");
  REQUIRE(load != nullptr);
  CHECK(load->is_null());
}
