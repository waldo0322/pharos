// SPDX-License-Identifier: MIT
// tests/unit/config/test_layers.cpp: TV-SCN-003 (five-layer order of EQ-10-001, table recursion, array
// replacement), the layer rules of 10.1.3 / 10.1.4 / 10.2.1 and the message sources and order of 10.5.1 / 10.5.3.
#include <catch2/catch_test_macros.hpp>

#include <iterator>
#include <string>

#include "core/config/path.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;
using sim::serial::TomlValue;

constexpr std::string_view kPresetTv003 = R"(# SPDX-License-Identifier: MIT
[meta]
kind = "PRESET"
format_version = "1.0"
title = "TV-SCN-003 preset layer"

[radar_control]
pfa_lin = 1e-5

[track_class.aircraft]
weight = 2.0

[alg.edf.aircraft]
band_edges_m = [0.0, 80000.0]
period_us = [1000000, 2000000]
k = [1, 1]
)";

std::vector<double> floats(const TomlValue* v) {
  std::vector<double> out;
  for (const TomlValue& x : v->as_array()) out.push_back(x.as_float());
  return out;
}

std::vector<std::int64_t> ints(const TomlValue* v) {
  std::vector<std::int64_t> out;
  for (const TomlValue& x : v->as_array()) out.push_back(x.as_int());
  return out;
}

Case tv003() {
  Case c;
  c.presets["tv003"] = std::string(kPresetTv003);
  c.edit = [](std::string& s) {
    replace(s, "purpose = \"EXPERIMENT\"", "presets = [\"tv003\"]\npurpose = \"EXPERIMENT\"");
    s += "\n[radar_control]\npfa_lin = 1e-4\n";
  };
  c.cell = cfg::CampaignCell{0, {cfg::Assignment{"radar_control.pfa_lin", TomlValue::real(1e-8)}}};
  c.set_list = {"radar_control.pfa_lin=1e-12", "track_class.aircraft.weight=5.0"};
  return c;
}

}  // namespace

TEST_CASE("TV-SCN-003: registry < preset < scenario < campaign cell < --set", "[config][layers][TV-SCN-003][TST-SCN-002]") {
  const Run r = resolve(tv003());
  INFO(r.lines());
  REQUIRE(r.result.config.has_value());
  const auto& c = *r.result.config;
  CHECK(c.find("radar_control.pfa_lin")->as_float() == 1e-12);
  CHECK(c.find("track_class.aircraft.weight")->as_float() == 5.0);
  CHECK(c.find("track_class.aircraft.dwells")->as_int() == 2);
  // Arrays are replaced whole: the preset's second band does not survive.
  CHECK(floats(c.find("alg.edf.aircraft.band_edges_m")) == std::vector<double>{0.0});
  CHECK(ints(c.find("alg.edf.aircraft.period_us")) == std::vector<std::int64_t>{1000000});
  CHECK(ints(c.find("alg.edf.aircraft.k")) == std::vector<std::int64_t>{2});
  // A layer that sets nothing keeps the lower layer, and L1 fills the rest (registry default).
  CHECK(c.find("track_class.aircraft.v_min_mps")->as_float() == 251.0);
}

TEST_CASE("each layer stops at its own place in the order", "[config][layers][TV-SCN-003][TST-SCN-002]") {
  Case only_preset = tv003();
  only_preset.cell.reset();
  only_preset.set_list.clear();
  only_preset.edit = [](std::string& s) {
    replace(s, "purpose = \"EXPERIMENT\"", "presets = [\"tv003\"]\npurpose = \"EXPERIMENT\"");
  };
  Run r = resolve(only_preset);
  INFO(r.lines());
  REQUIRE(r.result.config);
  CHECK(r.result.config->find("radar_control.pfa_lin")->as_float() == 1e-5);
  CHECK(r.result.config->find("track_class.aircraft.weight")->as_float() == 2.0);
  Case scenario = tv003();
  scenario.cell.reset();
  scenario.set_list.clear();
  r = resolve(scenario);
  REQUIRE(r.result.config);
  CHECK(r.result.config->find("radar_control.pfa_lin")->as_float() == 1e-4);
  Case cell = tv003();
  cell.set_list.clear();
  r = resolve(cell);
  REQUIRE(r.result.config);
  CHECK(r.result.config->find("radar_control.pfa_lin")->as_float() == 1e-8);
}

TEST_CASE("path grammar and selectors of CH10 10.1.3", "[config][layers]") {
  auto p = cfg::parse_path("target[a1].segments.alt_m");
  REQUIRE(p);
  REQUIRE(p->segments.size() == 3);
  CHECK(p->segments[0].selector == "a1");
  CHECK(p->plain() == "target.segments.alt_m");
  CHECK(cfg::parse_path("models.MDL-RAD-LOOKCOMB-v1"));
  CHECK_FALSE(cfg::parse_path("target[1a].x"));
  CHECK_FALSE(cfg::parse_path("radar..x"));
  CHECK_FALSE(cfg::parse_path("radar.x y"));
  const auto s = cfg::parse_set("models.MDL-RAD-LOOKCOMB-v1=\"NCI\"");
  CHECK(s.issues.empty());
  CHECK(s.assignment.path == "models.MDL-RAD-LOOKCOMB-v1");
  CHECK(s.assignment.value.as_string() == "NCI");
  const auto t = cfg::parse_set("run.end_us=60_000_000");
  CHECK(t.assignment.value.as_int() == 60000000);
  CHECK_FALSE(cfg::parse_set("run.end_us=NCI").issues.empty());
  CHECK_FALSE(cfg::parse_set("run.end_us").has_equals);
}

TEST_CASE("--set and campaign values: selectors, layer rules and their sources", "[config][layers]") {
  Case c;
  c.set_list = {"target[t1].rcs_mean_m2=2.0"};
  Run r = resolve(c);
  REQUIRE(r.result.config);
  CHECK(r.result.config->tree.find("target")->as_array()[0].find("rcs_mean_m2")->as_float() == 2.0);
  // A --set value outside the range names its --set position (10.5.3).
  c.set_list = {"run.end_us=1", "radar_control.pfa_lin=0.5"};
  r = resolve(c);
  INFO(r.lines());
  REQUIRE(r.has("CFG_RANGE"));
  CHECK(r.first("CFG_RANGE")->source.text() == "--set#2");
  CHECK(r.first("CFG_RANGE")->line() ==
        "E-CFG CFG_RANGE --set#2 radar_control.pfa_lin = 0.5: value outside [1.0e-12, 1.0e-2]");
  // Layers 4 and 5 change [run] only through end_us, never [meta] (10.2.1).
  c.set_list = {"run.master_seed=5"};
  CHECK(resolve(c).has("CFG_SECTION_NOT_ALLOWED"));
  c.set_list = {"meta.title=\"x\""};
  CHECK(resolve(c).has("CFG_SECTION_NOT_ALLOWED"));
  // An array of tables gains no element through a path.
  c.set_list = {"target.rcs_mean_m2=2.0"};
  CHECK(resolve(c).has("CFG_PATH"));
  c.set_list = {"radar_control.pfa_lin"};
  CHECK(resolve(c).has("CFG_PATH"));
  // A campaign cell value names the cell.
  Case cell;
  cell.cell = cfg::CampaignCell{47, {cfg::Assignment{"radar_control.pfa_lin", TomlValue::real(2.0)}}};
  r = resolve(cell);
  REQUIRE(r.has("CFG_RANGE"));
  CHECK(r.first("CFG_RANGE")->source.text() == "campaign:c47");
}

TEST_CASE("messages sort by stage, source rank and number, line, column, rule (10.5.1)", "[config][layers]") {
  Case c;
  c.presets["sort_check"] = "[meta]\nkind = \"PRESET\"\nformat_version = \"1.0\"\n\n[track_mgmt]\ninit_dwells = 1.0\n";
  c.edit = [](std::string& s) {
    replace(s, "purpose = \"EXPERIMENT\"", "presets = [\"sort_check\"]\npurpose = \"EXPERIMENT\"");
    replace(s, "dwells = 2 ", "dwells = 2.5 ");
    replace(s, "master_seed = 1101", "master_seed = 1101.0");
  };
  c.set_list = {"radar_control.pfa_lin=7"};
  const Run r = resolve(c);
  INFO(r.lines());
  const auto msgs = r.result.log.messages();
  REQUIRE(msgs.size() == 4);
  // preset (rank 0), then the scenario (rank 1) by line, then --set (rank 4).
  CHECK(msgs[0].source.where == "presets/sort_check.toml");
  CHECK(msgs[1].source.where == "scenarios/scn_arc_single.toml");
  CHECK(msgs[2].source.where == "scenarios/scn_arc_single.toml");
  CHECK(msgs[1].source.line < msgs[2].source.line);
  CHECK(msgs[1].path == "run.master_seed");
  CHECK(msgs[2].path == "track_class.aircraft.dwells");
  CHECK(msgs[2].line() ==
        "E-CFG CFG_TYPE scenarios/scn_arc_single.toml:21:1 track_class.aircraft.dwells = 2.5: int64 key holds a float value");
  CHECK(msgs[3].source.where == "--set#1");
  CHECK(r.result.config == std::nullopt);
}
