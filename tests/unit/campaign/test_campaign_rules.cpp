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

TEST_CASE("a campaign with a non-table meta fails the file-kind check", "[campaign][rules]") {
  const path dir = ctest::fresh("rules_meta");
  for (const std::string header : {"meta = 5\n", "[[meta]]\n"}) {
    const auto lines = file_lines(dir, "c.toml", header + kHead.substr(kHead.find("[campaign]")));
    INFO(dump(lines));
    REQUIRE(lines.size() == 1);
    CHECK(has(lines, "E-CFG CFG_FILE_KIND", "meta"));
  }
}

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

TEST_CASE("TST-SCN-024: CFG_CAMPAIGN_CONFLICT when a cell sets another key of an element that it renames",
          "[campaign][rules]") {
  // A path finds an element by its present name, so the keys alone do not show that they concern one element.
  const path dir = ctest::fresh("rules_renamed");
  using Lines = std::vector<std::string>;
  const auto check = [&](const std::string& body) {
    Lines out;
    for (const std::string& l : file_lines(dir, "c.toml", kHead + body)) {
      CHECK(l.starts_with("E-CFG CFG_CAMPAIGN_CONFLICT "));
      out.push_back(l.substr(l.find(" target") + 1));   // without the position in the file
    }
    return out;
  };
  const std::string group = " of the same element in one cell. Remove target_group[ac].name from the campaign and name the "
                            "element in the base scenario.";
  const std::string target = " of the same element in one cell. Remove target[t].name from the campaign and name the "
                             "element in the base scenario.";
  // The count of the first key would be a label of the cell, the count of the last key its number of targets.
  CHECK(check(R"(
[[axis]]
keys = ["target_group[ac].count", "target_group[ac].name", "target_group[alt].count"]
values = [[2, "alt", 3], [4, "alt", 5]]
)") == Lines{"target_group[ac].name = -: an axis renames target_group[ac], and an axis sets target_group[ac].count" + group,
             "target_group[alt].count = -: an axis renames target_group[ac], and an axis sets target_group[alt].count" + group});
  // The name of an arm and the key of an axis, by the new and by the old name.
  const std::string near = "\n[[arm]]\nname = \"NEAR\"\nset = [ { key = \"target[t].name\", value = \"u\" } ]\n";
  CHECK(check(near + "[[axis]]\nkey = \"target[u].spawn_us\"\nvalues = [0, 1000000]\n") ==
        Lines{"target[t].name = -: arm NEAR renames target[t], and an axis sets target[u].spawn_us" + target});
  CHECK(check(near + "[[axis]]\nkey = \"target[t].spawn_us\"\nvalues = [0, 1000000]\n") ==
        Lines{"target[t].name = -: arm NEAR renames target[t], and an axis sets target[t].spawn_us" + target});
  // Each name of an axis counts, also for campaign.set and an arm, which come before it.
  const std::string names = "\n[[axis]]\nkey = \"target[t].name\"\nvalues = [\"u\", \"v\"]\n";
  CHECK(check("set = [ { key = \"target[t].spawn_us\", value = 5 } ]\n" + names) ==
        Lines{"target[t].name = -: an axis renames target[t], and campaign.set sets target[t].spawn_us" + target});
  CHECK(check(names + "[[arm]]\nname = \"A\"\nset = [ { key = \"target[v].spawn_us\", value = 5 } ]\n") ==
        Lines{"target[v].spawn_us = -: an axis renames target[t], and arm A sets target[v].spawn_us" + target});
  // A second name for the same element.
  CHECK(check("set = [ { key = \"target[t].name\", value = \"u\" } ]\n\n[[arm]]\nname = \"A\"\n"
              "set = [ { key = \"target[u].name\", value = \"v\" } ]\n") ==
        Lines{"target[u].name = -: campaign.set renames target[t], and arm A sets target[u].name" + target});

  // A name alone is allowed, next to keys of other elements. A target and a target group of one name are two elements.
  CHECK(check(near + "[[arm]]\nname = \"FAR\"\nset = [ { key = \"target[t].spawn_us\", value = 5 } ]\n"
              "[[axis]]\nkeys = [\"target_group[t].count\", \"target_group[u].count\", \"target[x].spawn_us\"]\n"
              "values = [[1, 2, 3]]\n").empty());
  // Two elements: the name that the first one gives up goes to the second one.
  CHECK(check("set = [ { key = \"target[a].name\", value = \"c\" }, { key = \"target[b].name\", value = \"a\" } ]\n").empty());
  const auto named = cp::prepare_campaign(ctest::write_campaign(dir, "named.toml", kHead + names), {}, false, ctest::shared());
  INFO(dump(named.lines));
  CHECK_FALSE(named.error);
  REQUIRE(named.campaign);
  REQUIRE(named.campaign->cells.size() == 2);
  for (std::size_t c = 0; c < 2; ++c) {
    const auto& config = named.campaign->cells[c].resolved.config;
    REQUIRE(config);
    CHECK(config->tree.find("target")->as_array().at(0).find("name")->as_string() == (c == 0 ? "u" : "v"));
  }
}

TEST_CASE("TST-SCN-024: CFG_CAMPAIGN_CONFLICT when --set changes a key of an axis or an arm", "[campaign][rules]") {
  // The value would reach every cell, while the tables name the cells by their axis entry and their arm.
  const path file = ctest::write_campaign(ctest::fresh("rules_set_conflict"), "c.toml", kHead + R"(set = [ { key = "track_class.aircraft.weight", value = 2.0 } ]

[[arm]]
name = "EDF"
set = [ { key = "policy.plugins", value = ["ALG-EDF-v1"] } ]
[[arm]]
name = "SHORT"
set = [ { key = "policy.plugins", value = ["ALG-EDF-v1"] }, { key = "radar", value = { pt_w = 900000.0 } } ]

[[axis]]
key = "run.end_us"
values = [20000000, 25000000]
[[axis]]
key = "target[t].spawn_us"
values = [0, 1000000]
)");
  const auto conflicts_of = [](const path& f, std::vector<std::string> set_list, bool unknown = false) {
    std::vector<std::string> conflicts;
    for (const std::string& l : cp::prepare_campaign(f, set_list, unknown, ctest::shared()).lines) {
      INFO(l);
      CHECK_FALSE((l.starts_with("E-") && l.find("CFG_CAMPAIGN_CONFLICT") == std::string::npos));
      if (l.starts_with("E-")) conflicts.push_back(l);
    }
    return conflicts;
  };
  const auto lines_of = [&](std::vector<std::string> set_list) { return conflicts_of(file, std::move(set_list)); };
  const std::string rest = " of this campaign. --set would give every cell the same value. Change the campaign file instead.";
  using Lines = std::vector<std::string>;
  CHECK(lines_of({"run.end_us=5000000"}) ==
        Lines{"E-CFG CFG_CAMPAIGN_CONFLICT --set#1 run.end_us = 5000000: the path is set by axis run.end_us" + rest});
  // A table counts as the keys it holds, and the message names the option that conflicts.
  CHECK(lines_of({"track_class.aircraft.weight=1.5", "run={end_us=5000000}"}) ==
        Lines{"E-CFG CFG_CAMPAIGN_CONFLICT --set#2 run.end_us = -: the path is set by axis run.end_us" + rest});
  const Lines plugins = lines_of({"policy.plugins=['ALG-EDF-v1','ALG-DM-v1']"});
  REQUIRE(plugins.size() == 1);
  CHECK(plugins[0].starts_with("E-CFG CFG_CAMPAIGN_CONFLICT --set#1 policy.plugins = "));
  CHECK(plugins[0].ends_with(": the path is set by arm EDF" + rest));
  CHECK(lines_of({"radar.pt_w=950000.5"}) ==
        Lines{"E-CFG CFG_CAMPAIGN_CONFLICT --set#1 radar.pt_w = 950000.5: the path is set by arm SHORT" + rest});
  // With a new name for its element, a later --set could reach the key of the axis.
  CHECK(lines_of({"target[t].name='x'", "target[x].spawn_us=5", "target[x].name='t'"}) ==
        Lines{"E-CFG CFG_CAMPAIGN_CONFLICT --set#1 target[t].name = \"x\": the element is named by axis target[t].spawn_us" + rest});
  // Other keys, also one of campaign.set, can be changed.
  CHECK(lines_of({"track_class.aircraft.weight=1.5", "evaluation.stat.runs_look_metric=10", "radar.beam_switch_us=1"}) ==
        Lines{});
  // An unknown key that --allow-unknown-keys leaves out changes nothing, also below a key of the axis.
  CHECK(conflicts_of(file, {"run.end_us.x=1", "run={'end_us.x'=4}"}, true) == Lines{});
  // The arm renames its element. --set finds it by the new name.
  const path named = ctest::write_campaign(ctest::fresh("rules_set_renamed"), "c.toml", kHead + R"(
[[arm]]
name = "NEAR"
set = [ { key = "target[t].name", value = "u" }, { key = "models.MDL-RAD-DWELL-v1", value = "BLAIR" } ]
)");
  CHECK(conflicts_of(named, {"track_class.aircraft.weight=1.5", "target[u].spawn_us=5"}) == Lines{});
  CHECK(conflicts_of(named, {"target[u].name='w'"}) ==
        Lines{"E-CFG CFG_CAMPAIGN_CONFLICT --set#1 target[u].name = \"w\": the element is named by arm NEAR" + rest});
  CHECK(conflicts_of(named, {"models.MDL-RAD-DWELL-v1='BY-RANGE'"}) ==
        Lines{"E-CFG CFG_CAMPAIGN_CONFLICT --set#1 models.MDL-RAD-DWELL-v1 = \"BY-RANGE\": the path is set by arm NEAR" + rest});
  // A faulty argument keeps its own message.
  const auto faulty = cp::prepare_campaign(file, std::vector<std::string>{"run.end_us[0]=4"}, false, ctest::shared()).lines;
  CHECK(has(faulty, "CFG_PATH"));
  CHECK_FALSE(has(faulty, "CFG_CAMPAIGN_CONFLICT"));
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

TEST_CASE("campaign assignments include the keys inside table values", "[campaign][rules]") {
  const path dir = ctest::fresh("table_keys");
  const auto check = [&](const std::string& body) { return file_lines(dir, "c.toml", kHead + body); };
  CHECK(has(check(R"(
[[axis]]
key = "evaluation"
values = [{ stat = { runs_stage1 = 10 } }, { stat = { runs_stage1 = 20 } }]
)"), "E-CFG CFG_CAMPAIGN ", "evaluation.stat"));
  CHECK(has(check(R"(
[[axis]]
keys = ["run.end_us", "evaluation"]
values = [[2000000, { gospa = { enable = "ON" } }], [3000000, { cap = { f_max = 0.1 } }]]
)"), "E-CFG CFG_CAMPAIGN ", "evaluation.cap"));
  CHECK(has(check(R"(
[[arm]]
name = "A"
set = [{ key = "evaluation", value = { stat = { runs_stage1 = 10 } } }]
)"), "E-CFG CFG_CAMPAIGN ", "evaluation.stat"));

  const std::string dwell = "\n[[axis]]\nkey = \"radar.dwell_time_us\"\nvalues = [1000, 2000]\n";
  CHECK(has(check("set = [{ key = 'radar', value = { dwell_time_us = 1000 } }]\n" + dwell),
            "CFG_CAMPAIGN_CONFLICT", "radar.dwell_time_us"));
  CHECK(has(check(dwell + R"(
[[axis]]
key = "radar"
values = [{ pt_w = 200000.0 }, { dwell_time_us = 1000 }]
)"), "CFG_CAMPAIGN_CONFLICT", "radar.dwell_time_us"));
  CHECK(has(check(dwell + R"(
[[arm]]
name = "A"
set = [{ key = "radar", value = { dwell_time_us = 1000 } }]
)"), "CFG_CAMPAIGN_CONFLICT", "radar.dwell_time_us"));
  CHECK(has(check(R"(
set = [{ key = "radar", value = { monopulse = { sigma_model = "OFFAXIS" } } }]
[[axis]]
key = "radar.monopulse"
values = [{ sigma_model = "BLAIR-249" }]
)"), "CFG_CAMPAIGN_CONFLICT", "radar.monopulse.sigma_model"));
  CHECK(check("set = [{ key = 'radar', value = { pt_w = 200000.0 } }]\n" + dwell).empty());
  CHECK(check("[[axis]]\nkey = 'evaluation'\nvalues = [{ gospa = { enable = 'ON' } }]\n").empty());
}

TEST_CASE("campaign text length counts Unicode scalar values", "[campaign][rules]") {
  const path dir = ctest::fresh("text_limits");
  const struct {
    const char* key;
    std::size_t limit;
    const char* field;
  } fields[] = {{"meta.title", 200, "title"}, {"meta.description", 4000, "description"},
                {"axis[0].name", 64, "name"}, {"arm[0].label", 64, "label"}};
  for (const auto& f : fields) {
    CAPTURE(f.key);
    for (std::size_t n : {f.limit, f.limit + 1}) {
      const std::string line = std::string(f.field) + " = \"" + std::string(n - 1, 'x') + "한\"\n";
      std::string text = kHead;
      if (std::string_view(f.key).starts_with("meta")) text.insert(text.find("[campaign]"), line);
      else if (std::string_view(f.key).starts_with("axis"))
        text += "[[axis]]\nkey = 'run.end_us'\nvalues = [2000000]\n" + line;
      else text += "[[arm]]\nname = 'A'\n" + line;
      const auto lines = file_lines(dir, "c.toml", text);
      INFO(dump(lines));
      if (n == f.limit) CHECK(lines.empty());
      else {
        CHECK(has(lines, "E-CFG CFG_RANGE", f.key));
        CHECK(has(lines, "string length " + std::to_string(n), "0-" + std::to_string(f.limit) + " characters"));
      }
    }
  }
}

TEST_CASE("capacity accepts an integer but rejects fractional or out-of-range real counts", "[campaign][rules]") {
  const path dir = ctest::fresh("capacity_values");
  for (const std::string value : {"0.5", "9e15", "9000000000000000"}) {
    CAPTURE(value);
    const auto file = ctest::write_campaign(dir, "limit.toml", kHead + R"(
set = [{ key = "evaluation.cap.axis", value = "radar.pt_w" }]
[[axis]]
key = "radar.pt_w"
values = [)" + value + "]\n");
    const auto r = cp::prepare_campaign(file, {}, false, ctest::shared());
    INFO(dump(r.lines));
    if (value == "9000000000000000") {
      CHECK_FALSE(r.error);
      REQUIRE(r.campaign);
      CHECK(r.campaign->capacity_key.has_value());
    } else {
      CHECK(r.error);
      CHECK(has(r.lines, "evaluation.cap.axis",
                "the capacity axis needs integers, or reals without a fraction and of magnitude below 9e15"));
    }
  }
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
  // Arm B changes a key outside the policy keys: refused for every pair of cells with the same position on every axis.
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
  const path vkb = ctest::write_campaign(dir, "vkb.toml", head + R"(
set = [ { key = "policy.plugins", value = ["ALG-VKB-v1"] } ]
[[arm]]
name = "Two"
set = [ { key = "track_class.aircraft.dwells", value = 2 } ]
[[arm]]
name = "Three"
set = [ { key = "track_class.aircraft.dwells", value = 3 } ]
)");
  const auto counts = cp::prepare_campaign(vkb, {}, false, ctest::shared());
  INFO(dump(counts.lines));
  REQUIRE_FALSE(counts.error);
  REQUIRE(counts.campaign.has_value());
  REQUIRE(counts.campaign->cells.size() == 2);
  CHECK(counts.campaign->cells[0].resolved.config->find("track_class.aircraft.dwells")->as_int() == 2);
  CHECK(counts.campaign->cells[1].resolved.config->find("track_class.aircraft.dwells")->as_int() == 3);
  const path restricted = ctest::write_campaign(dir, "restricted.toml", head + R"(
[[arm]]
name = "A"
[[arm]]
name = "B"
set = [ { key = "radar_control.policy_may_change", value = ["K"] } ]
)");
  const auto grants = cp::prepare_campaign(restricted, {}, false, ctest::shared());
  INFO(dump(grants.lines));
  CHECK(grants.error);
  CHECK(has(grants.lines, "E-CFG CFG_FAIRNESS campaign:c0", "radar_control.policy_may_change"));
  // Arm B puts the target into an extra track class inherited from aircraft (with the ALG-EDF-v1 table
  // the class needs). The resolved track_class.spare leaves exist in cell 1 only and the track_class.aircraft leaves
  // in cell 0 only: differences on the union of the leaf paths (no W-CFGINACTIVE removed them), each with "-" for
  // the cell without the leaf. The alg.edf tables and the class dwell counts are policy keys and give no message.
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
  CHECK_FALSE(has(x.lines, "CFG_FAIRNESS", ".dwells"));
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
  // Only the refused cell and its findings are printed. The other two cells have warnings of their own.
  REQUIRE(err.size() >= 2);
  CHECK(err[0] == "cell=1");
  CHECK(err[1].starts_with("E-CFG CFG_RANGE campaign:c1 run.end_us = -5: "));
  CHECK(std::none_of(err.begin() + 1, err.end(), [](const std::string& l) { return l.starts_with("cell="); }));
  const cp::PrepareResult r = cp::prepare_campaign(file, {}, false, ctest::shared());
  REQUIRE(r.campaign.has_value());
  REQUIRE(r.campaign->cells.size() == 3);
  for (const std::size_t valid : {0, 2}) {
    CHECK_FALSE(r.campaign->cells[valid].resolved.log.has_error());
    CHECK_FALSE(r.campaign->cells[valid].resolved.log.messages().empty());
  }
  CHECK(err.size() == 1 + r.campaign->cells[1].resolved.log.messages().size());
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
  // periods of table blair6, CH15 TV-EXP-015). An arm or --set changes those periods in the cells; the baseline of the
  // load estimate keeps the base scenario's declaration (layers 2 - 3).
  const path dir = ctest::fresh("rules_base_edf");
  const std::string arms = kHead + R"(arm_role = "POLICY"

[[arm]]
name = "SLOW"
[[arm]]
name = "FAST"
)";
  const path by_arm = ctest::write_campaign(dir, "edf.toml", arms + R"(set = [ { key = "alg.edf.aircraft.period_us", value = [500000, 500000, 500000, 500000, 500000, 500000, 500000] } ]
)");
  const path by_set = ctest::write_campaign(dir, "edf_set.toml", arms);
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
    const cp::PrepareResult r =
        cp::prepare_campaign(set_list.empty() ? by_arm : by_set, set_list, false, ctest::shared());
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
