// SPDX-License-Identifier: MIT
// tests/unit/config/test_validate.cpp: the S0 - S2 rows of TV-SCN-012 and every case of TV-SCN-016 on edits of
// SCN-ARC-SINGLE, the format-version cases of TST-SCN-008, string lengths and repeated elements at S1, unknown keys in
// both modes, W-CFGINACTIVE and CFG_REQUIRED, the keys of the dwell length and the distance limits of a target.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/config/schema.hpp"
#include "core/registry/embedded.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;

Run with_edit(std::function<void(std::string&)> edit) {
  Case c;
  c.edit = std::move(edit);
  return resolve(c);
}

void append(std::string& s, std::string_view text) { s.append(text); }

// The rules of the run, each once, in message order.
std::vector<std::string> only(const Run& r) {
  std::vector<std::string> out;
  for (const std::string& x : r.rules()) {
    if (out.empty() || out.back() != x) out.push_back(x);
  }
  return out;
}

using Rules = std::vector<std::string>;

}  // namespace

TEST_CASE("SCN-ARC-SINGLE resolves without messages (TV-SCN-012 and TV-SCN-016 base)", "[config][validate]") {
  const Run r = resolve(Case{});
  INFO(r.lines());
  CHECK(r.result.log.messages().empty());
  REQUIRE(r.result.config);
}

TEST_CASE("S1 requires tables for scenario and preset sections", "[config][validate]") {
  for (const std::string section : {"[[radar]]\ndwell_time_us = 1000", "[[policy]]\nplugins = [\"ALG-EDF-v1\"]",
                                    "radar = [1]", "radar = []", "[[evaluation.stat]]", "[[track_class.aircraft]]"}) {
    for (bool preset : {false, true}) {
      CAPTURE(section, preset);
      Case c;
      if (preset) {
        c.presets["bad"] = section.starts_with("radar =") ? section + "\n" : "";
        c.presets["bad"] += "[meta]\nkind = \"PRESET\"\nformat_version = \"1.0\"\n";
        if (section.starts_with("[[")) c.presets["bad"] += section + "\n";
        c.edit = [](std::string& s) { replace(s, "[meta]", "[meta]\npresets = [\"bad\"]"); };
      } else {
        c.edit = [&](std::string& s) {
          if (section.starts_with("radar =")) s.insert(0, section + "\n");
          else if (section == "[[track_class.aircraft]]") replace(s, "[track_class.aircraft]", section);
          else append(s, "\n" + section + "\n");
        };
      }
      const Run r = resolve(c);
      INFO(r.lines());
      REQUIRE(r.rules() == Rules{"CFG_TYPE"});
      const cfg::Message& m = *r.first("CFG_TYPE");
      CHECK(m.stage == cfg::Stage::kS1);
      CHECK(m.text == m.path + " is a table ([" + m.path + "]), not an array");
    }
  }
  const Run nested = with_edit([](std::string& s) { append(s, "\n[[target.aircraft.markov]]\n"); });
  REQUIRE(nested.rules() == Rules{"CFG_TYPE"});
  CHECK(nested.first("CFG_TYPE")->path == "target[t1].aircraft.markov");
  for (const std::string axis : {"[[axis]]", "[[axis]]\nkey = \"run.end_us\""}) {
    const Run r = with_edit([&](std::string& s) { append(s, "\n" + axis + "\n"); });
    CHECK(r.rules() == Rules{"CFG_SECTION_NOT_ALLOWED"});
  }
  const Run bad = with_edit([](std::string& s) { append(s, "\n[[radar]]\ndwell_time_us = 0\n"); });
  CHECK(bad.count("CFG_RANGE") == 1);
  CHECK(bad.count("CFG_TYPE") == 1);
}

TEST_CASE("type messages use the article of the supplied kind", "[config][validate]") {
  for (const std::string value : {"1", "[1]"}) {
    Case c;
    c.edit = [&](std::string& s) { replace(s, "purpose = \"EXPERIMENT\"", "purpose = " + value); };
    const auto r = resolve(c);
    REQUIRE(r.first("CFG_TYPE"));
    CHECK(r.first("CFG_TYPE")->text == (value == "1" ? "enumeration key holds an integer value"
                                                     : "enumeration key holds an array value"));
  }
}

TEST_CASE("S1 reports only the file kind for a non-table meta", "[config][validate]") {
  for (const std::string header : {"meta = 5\n", "[[meta]]\n"}) {
    CAPTURE(header);
    const Run r = with_edit([&](std::string& s) { s = header + s.substr(s.find("[run]")); });
    CHECK(r.rules() == Rules{"CFG_FILE_KIND"});
    Case c;
    c.presets["bad"] = header;
    c.edit = [](std::string& s) { replace(s, "[meta]", "[meta]\npresets = [\"bad\"]"); };
    CHECK(resolve(c).rules() == Rules{"CFG_FILE_KIND"});
  }
}

TEST_CASE("warning mode drops unknown assignments after checking selectors", "[config][validate]") {
  const Run base = resolve(Case{});
  REQUIRE(base.result.config);
  for (const std::string key : {"run.end_us.x", "target[t1].typo", "target[missing].typo"}) {
    for (bool cell : {false, true}) {
      CAPTURE(key, cell);
      Case c;
      c.allow_unknown = true;
      if (cell) c.cell = cfg::CampaignCell{0, {{key, sim::serial::TomlValue::integer(1)}}};
      else c.set_list = {key + "=1"};
      const Run r = resolve(c);
      INFO(r.lines());
      REQUIRE(r.first("CFG_UNKNOWN_KEY"));
      CHECK(r.first("CFG_UNKNOWN_KEY")->severity == "W-CFGUNKNOWN");
      if (key == "target[missing].typo") {
        CHECK(r.rules() == Rules{"CFG_UNKNOWN_KEY", "CFG_PATH"});
        CHECK_FALSE(r.result.config);
      } else {
        CHECK(r.rules() == Rules{"CFG_UNKNOWN_KEY"});
        REQUIRE(r.result.config);
        CHECK(r.result.config->config_hash == base.result.config->config_hash);
      }
    }
  }
}

TEST_CASE("radar limits reject out-of-range values at S1", "[config][validate]") {
  for (const std::string value : {"dwell_time_us=0", "dwell_time_us=1000001", "dwell_max_us=0", "dwell_max_us=1000001",
                                  "dwell_step_us=0", "dwell_step_us=1000001", "dwell_margin_m=-1.0",
                                  "dwell_margin_m=100001.0", "min_set_interval_us=-1",
                                  "min_set_interval_us=2147483648", "n_elem=0", "stc.range_m=-1.0",
                                  "stc.exponent=-1", "stc.exponent=9", "pt_w=0.0", "gain_lin=0.0",
                                  "wavelength_m=0.0", "prop_factor_lin=0.0", "loss_tot_lin=0.0", "t0_k=0.0",
                                  "noise_figure_lin=0.0", "monopulse.km0_prad=0.0", "monopulse.r_max_lin=0.0",
                                  "pattern.norm_const_lin=0.0", "pattern.squint0_deg=0.0", "range.track_gate_half_m=0.0"}) {
    CAPTURE(value);
    const Run r = with_edit([&](std::string& s) { append(s, "\n[radar]\n" + value + "\n"); });
    INFO(r.lines());
    REQUIRE(r.rules() == Rules{"CFG_RANGE"});
    const cfg::Message& m = *r.first("CFG_RANGE");
    CHECK(m.stage == cfg::Stage::kS1);
    CHECK(m.path == "radar." + value.substr(0, value.find('=')));
    CHECK(m.source.line > 0);
    CHECK_FALSE(r.result.config);
  }
}

TEST_CASE("S2 checks the dwell count, band spacing and receive window", "[config][validate]") {
  Case c;
  c.set_list = {"radar.max_dwells_per_look=2", "track_mgmt.init_dwells=3"};
  const Run init = resolve(c);
  REQUIRE(init.rules() == Rules{"CFG_CROSS_KEY"});
  CHECK(init.first("CFG_CROSS_KEY")->path == "track_mgmt.init_dwells");
  CHECK(init.first("CFG_CROSS_KEY")->text == "X27: init_dwells > radar.max_dwells_per_look = 2");
  c.set_list.back() = "track_mgmt.init_dwells=2";
  CHECK(resolve(c).rules().empty());

  c.set_list = {"radar.min_set_interval_us=200000", "alg.edf.aircraft.period_us=[199999]"};
  const Run period = resolve(c);
  REQUIRE(period.rules() == Rules{"CFG_CROSS_KEY"});
  CHECK(period.first("CFG_CROSS_KEY")->path == "alg.edf.aircraft.period_us");
  CHECK(period.first("CFG_CROSS_KEY")->text ==
        "X28: band period 0 = 199999 us is shorter than radar.min_set_interval_us = 200000 us");
  c.set_list.back() = "alg.edf.aircraft.period_us=[200000]";
  CHECK(resolve(c).rules().empty());
  c.set_list = {"radar.min_set_interval_us=200000", "alg.edf.aircraft.period_us=[200000,199999,150000]",
                "alg.edf.aircraft.band_edges_m=[0.0,190000.0,200000.0]", "alg.edf.aircraft.k=[2,2,2]"};
  const Run bands = resolve(c);
  REQUIRE(bands.rules() == Rules{"CFG_CROSS_KEY"});
  CHECK(bands.first("CFG_CROSS_KEY")->text.starts_with("X28: band period 1 = 199999 us"));

  for (bool group : {false, true}) {
    Case dwell;
    if (group) {
      dwell.scenario = "scn_load_base";
      dwell.set_list = {"target_group[ac].count=0"};
    }
    dwell.set_list.push_back("radar.dwell_time_us=187");
    const Run r = resolve(dwell);
    INFO(r.lines());
    REQUIRE(r.count("CFG_CROSS_KEY") == 1);
    CHECK(r.first("CFG_CROSS_KEY")->path == "radar.dwell_time_us");
    CHECK(r.first("CFG_CROSS_KEY")->text.starts_with("X29:"));
    dwell.set_list.back() = "radar.dwell_time_us=1000";
    CHECK(resolve(dwell).result.config.has_value());
  }
}

TEST_CASE("the shortest dwell of BY-RANGE is at most the longest (X30)", "[config][validate][TST-RAD-004]") {
  Case c;
  c.set_list = {"radar.dwell_time_us=2500"};
  const Run above = resolve(c);
  INFO(above.lines());
  REQUIRE(above.rules() == Rules{"CFG_CROSS_KEY"});
  CHECK(above.first("CFG_CROSS_KEY")->path == "radar.dwell_time_us");
  CHECK(above.first("CFG_CROSS_KEY")->severity == "E-CFG");
  CHECK(above.first("CFG_CROSS_KEY")->text ==
        "X30: the shortest dwell is longer than radar.dwell_max_us = 2000 us. Raise radar.dwell_max_us, or select "
        "models.MDL-RAD-DWELL-v1 = \"BLAIR\" for one length of all dwells");
  // Equal lengths, a longer longest dwell, and one length for all dwells are accepted.
  for (const std::vector<std::string>& sets : std::vector<std::vector<std::string>>{
           {"radar.dwell_time_us=2000"},
           {"radar.dwell_time_us=2500", "radar.dwell_max_us=2500"},
           {"radar.dwell_time_us=2500", "models.MDL-RAD-DWELL-v1=\"BLAIR\""}}) {
    c.set_list = sets;
    const Run r = resolve(c);
    INFO(sets.back() << "\n" << r.lines());
    CHECK(r.result.log.messages().empty());
    REQUIRE(r.result.config);
  }
  // A longest dwell below the default shortest.
  c.set_list = {"radar.dwell_max_us=999"};
  CHECK(resolve(c).rules() == Rules{"CFG_CROSS_KEY"});
}

TEST_CASE("the keys of BY-RANGE are in C only with that rule", "[config][validate]") {
  const Run by_range = resolve(Case{});
  REQUIRE(by_range.result.config);
  const cfg::ResolvedConfig& d = *by_range.result.config;
  CHECK(d.variant_of("MDL-RAD-DWELL-v1") == "BY-RANGE");
  CHECK(d.find("radar.dwell_time_us")->as_int() == 1000);
  CHECK(d.find("radar.dwell_step_us")->as_int() == 500);
  CHECK(d.find("radar.dwell_max_us")->as_int() == 2000);
  CHECK(d.find("radar.dwell_margin_m")->as_float() == 5000.0);
  Case c;
  c.set_list = {"models.MDL-RAD-DWELL-v1=\"BLAIR\"", "radar.dwell_max_us=2000"};
  const Run one = resolve(c);
  INFO(one.lines());
  REQUIRE(one.result.config);
  CHECK(one.rules() == Rules{"CFG_INACTIVE_KEY"});   // the declared key has no effect
  CHECK(one.first("CFG_INACTIVE_KEY")->path == "radar.dwell_max_us");
  CHECK(one.result.config->find("radar.dwell_time_us")->as_int() == 1000);
  for (std::string_view key : {"radar.dwell_step_us", "radar.dwell_max_us", "radar.dwell_margin_m"}) {
    INFO(key);
    CHECK(one.result.config->find(key) == nullptr);
  }
}

TEST_CASE("target distances and declared cue ranges reach 500 km with both dwell rules", "[config][validate]") {
  for (const std::string rule : {"BY-RANGE", "BLAIR"}) {
    INFO(rule);
    Case c;
    c.set_list = {"models.MDL-RAD-DWELL-v1=\"" + rule + "\"", "target[t1].cue_range_m=500000.0",
                  "target[t1].arc.slant_range_m=500000.0"};
    CHECK(resolve(c).rules().empty());
    c.set_list = {"models.MDL-RAD-DWELL-v1=\"" + rule + "\"", "target[t1].cue_range_m=500000.1",
                  "target[t1].arc.slant_range_m=500000.1"};
    const Run r = resolve(c);
    INFO(r.lines());
    CHECK(r.rules() == Rules{"CFG_RANGE", "CFG_RANGE"});
  }
  Case g;
  g.scenario = "scn_load_base";
  g.set_list = {"target_group[ac].slant_range_m=[20000.0,500000.0]"};
  CHECK(resolve(g).rules().empty());
  g.set_list = {"target_group[ac].slant_range_m=[20000.0,500000.1]"};
  CHECK(resolve(g).rules() == Rules{"CFG_RANGE"});
}

TEST_CASE("TV-SCN-012 S0 rows #1 - #6 through the resolver", "[config][validate][TV-SCN-012]") {
  CHECK(only(with_edit([](std::string& s) { s.insert(0, "\xEF\xBB\xBF"); })) == Rules{"CFG_BOM"});
  CHECK(only(with_edit([](std::string& s) { replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"EXPERIMENT\"\nwhen = 2026-10-23"); })) ==
        Rules{"CFG_FORBIDDEN_TYPE"});
  for (std::string_view v : {"inf", "nan", "1e400"}) {
    INFO(v);
    CHECK(only(with_edit([v](std::string& s) { append(s, "\n[radar_control]\npfa_lin = " + std::string(v) + "\n"); })) ==
          Rules{"CFG_FORBIDDEN_TYPE"});
  }
  CHECK(only(with_edit([](std::string& s) { replace(s, "end_us = 180_000_000", "end_us = 180_000_000\nend_us = 1"); })) ==
        Rules{"CFG_TOML_SYNTAX"});
  CHECK(only(with_edit([](std::string& s) { replace(s, "[[target]]", "[target]\nname = \"x\"\n\n[[target]]"); })) ==
        Rules{"CFG_TOML_SYNTAX"});
  CHECK(only(with_edit([](std::string& s) { replace(s, "master_seed = 1101", "master_seed = 9223372036854775808"); })) ==
        Rules{"CFG_TOML_SYNTAX"});
}

TEST_CASE("TV-SCN-012 S1 rows #7 - #13", "[config][validate][TV-SCN-012]") {
  CHECK(only(with_edit([](std::string& s) { replace(s, "dwells = 2 ", "dwells = 3.0 "); })) == Rules{"CFG_TYPE"});
  CHECK(only(with_edit([](std::string& s) { append(s, "\n[radar_control]\npfa_lin = 1\n"); })) == Rules{"CFG_RANGE"});
  {
    const Run r = with_edit([](std::string& s) { replace(s, "end_us = 180_000_000", "end_us = 0xABA9500"); });
    INFO(r.lines());
    REQUIRE(r.result.config);
    CHECK(r.result.config->find("run.end_us")->as_int() == 180000000);
  }
  {
    const Run base = resolve(Case{});
    const Run r = with_edit([](std::string& s) {
      replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\n\"MDL-RAD-LOOKCOMB-v1\" = \"NCI\"");
    });
    INFO(r.lines());
    REQUIRE(r.result.config);
    CHECK(r.result.config->variant_of("MDL-RAD-LOOKCOMB-v1") == "NCI");
    // The default variant declared or not: the same C and H_cfg (10.1.4).
    CHECK(r.result.config->config_hash == base.result.config->config_hash);
  }
  CHECK(only(with_edit([](std::string& s) { append(s, "\n[radar]\npfa_lin = 1e-6\n"); })) == Rules{"CFG_UNKNOWN_KEY"});
  CHECK(only(with_edit([](std::string& s) { replace(s, "format_version = \"1.0\"", "format_version = \"2.0\""); })) ==
        Rules{"CFG_FORMAT_VERSION"});
  CHECK(only(with_edit([](std::string& s) { replace(s, "period_us = [1_000_000]", "period_us = [50_000]"); })) ==
        Rules{"CFG_REVISIT_MIN"});
  {
    // The table minimum also holds without a minimum revisit interval.
    const Run r = with_edit([](std::string& s) {
      replace(s, "period_us = [1_000_000]", "period_us = [80_000]");
      append(s, "\n[radar]\nmin_set_interval_us = 0\n");
    });
    CHECK(only(r) == Rules{"CFG_REVISIT_MIN"});
    REQUIRE(r.first("CFG_REVISIT_MIN"));
    CHECK(r.first("CFG_REVISIT_MIN")->stage == cfg::Stage::kS1);
    CHECK(r.first("CFG_REVISIT_MIN")->text == "band period 0 below the table minimum of 100000 us");
  }
}

TEST_CASE("TV-SCN-012 #14: k = 6 is outside [1, 5] for both keys at S1, so no S2 rule runs", "[config][validate][TV-SCN-012][TST-RAD-004]") {
  const Run r = with_edit([](std::string& s) {
    replace(s, "dwells = 2 ", "dwells = 6 ");
    replace(s, "k = [2]", "k = [6]");
  });
  INFO(r.lines());
  CHECK(r.count("CFG_RANGE") == 2);
  CHECK(r.result.log.messages().size() == 2);
  for (const cfg::Message& m : r.result.log.messages()) CHECK(m.stage == cfg::Stage::kS1);
}

TEST_CASE("TV-SCN-012 #16 - #18: preset section, missing preset, selector path", "[config][validate][TV-SCN-012]") {
  // SCN-ARC-SINGLE calls no preset (CH10 10.7.6): the rows add one to its [meta].
  {
    Case c;
    std::string p = read_text(repo_root() / "presets" / "blair96_radar.toml");
    p += "\n[[target]]\nname = \"x\"\nkind = \"AIRCRAFT-ARC\"\n";
    c.presets["blair96_radar"] = p;
    c.edit = [](std::string& s) { replace(s, "purpose = \"EXPERIMENT\"", "presets = [\"blair96_radar\"]\npurpose = \"EXPERIMENT\""); };
    const Run r = resolve(c);
    INFO(r.lines());
    CHECK(only(r) == Rules{"CFG_SECTION_NOT_ALLOWED"});
    CHECK(r.first("CFG_SECTION_NOT_ALLOWED")->source.where == "presets/blair96_radar.toml");
  }
  {
    const Run r = with_edit([](std::string& s) {
      replace(s, "purpose = \"EXPERIMENT\"", "presets = [\"no_such_preset\"]\npurpose = \"EXPERIMENT\"");
    });
    INFO(r.lines());
    CHECK(only(r) == Rules{"CFG_PRESET_NOT_FOUND"});
    CHECK(r.first("CFG_PRESET_NOT_FOUND")->stage == cfg::Stage::kS1);
  }
  {
    Case c;
    c.set_list = {"target[foo].rcs_mean_m2=2.0"};
    const Run r = resolve(c);
    INFO(r.lines());
    CHECK(only(r) == Rules{"CFG_PATH"});
    CHECK(r.first("CFG_PATH")->source.text() == "--set#1");
  }
}

TEST_CASE("TV-SCN-016: look-combination default and the one-waveform rule", "[config][validate][TV-SCN-016][TST-SCN-002]") {
  {
    const Run r = resolve(Case{});
    REQUIRE(r.result.config);
    CHECK(r.result.config->variant_of("MDL-RAD-LOOKCOMB-v1") == "NCI");
    CHECK(r.result.config->find("radar.waveform.id")->as_int() == 8);
  }
  {
    const Run r = with_edit([](std::string& s) {
      replace(s, "purpose = \"EXPERIMENT\"", "presets = [\"blair96_radar\"]\npurpose = \"EXPERIMENT\"");
    });
    INFO(r.lines());
    REQUIRE(r.result.config);
    CHECK(r.result.config->variant_of("MDL-RAD-LOOKCOMB-v1") == "BLAIR-OR");
  }
  CHECK(only(with_edit([](std::string& s) { append(s, "\n[radar.waveform]\nid = 7\n"); })) == Rules{"CFG_RANGE"});
  CHECK(only(with_edit([](std::string& s) { append(s, "\n[radar.search]\nwaveform_id = 8\n"); })) == Rules{"CFG_UNKNOWN_KEY"});
  CHECK(only(with_edit([](std::string& s) { append(s, "\n[track_mgmt]\nwaveform_id = 8\n"); })) == Rules{"CFG_UNKNOWN_KEY"});
  CHECK(only(with_edit([](std::string& s) { replace(s, "dwells = 2 ", "waveform_id = 8\ndwells = 2 "); })) ==
        Rules{"CFG_UNKNOWN_KEY"});
  CHECK(only(with_edit([](std::string& s) { append(s, "\n[radar_control.waveform]\nid = 8\n"); })) ==
        Rules{"CFG_UNKNOWN_KEY"});
  CHECK(only(with_edit([](std::string& s) { append(s, "\n[radar_control]\npolicy_may_change = [\"PULSE\"]\n"); })) ==
        Rules{"CFG_ENUM"});
  {
    const Run r = with_edit([](std::string& s) {
      replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\nMDL-RAD-WAVEFORM-v1 = \"SELECT\"");
    });
    CHECK(only(r) == Rules{"CFG_MODEL_ID"});
    CHECK(r.first("CFG_MODEL_ID")->stage == cfg::Stage::kS2);
  }
}

TEST_CASE("items of one variant are accepted in [models] and omitted from C (CH10 10.1.4, 10.1.6, 10.1.7)",
          "[config][validate]") {
  const Run cue = with_edit([](std::string& s) {
    replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\nMDL-TGT-CUE-v1 = \"SEARCH-FIRST\"");
  });
  INFO(cue.lines());
  REQUIRE(cue.result.config);
  CHECK(cue.result.log.messages().empty());
  CHECK(cue.result.config->find("models.MDL-TGT-CUE-v1") == nullptr);
  Case unused;
  unused.set_list = {"models.MDL-SCN-MIXGEN-v1=\"BLAIR-SPEC\""};
  const Run mix = resolve(unused);
  REQUIRE(mix.result.config);
  REQUIRE(mix.count("CFG_INACTIVE_KEY") == 1);
  CHECK(mix.first("CFG_INACTIVE_KEY")->severity == "W-CFGINACTIVE");
  CHECK(mix.first("CFG_INACTIVE_KEY")->path == "models.MDL-SCN-MIXGEN-v1");
  // C's [models] holds the items of U with two or more variants; variant_of answers for every item of U.
  const Run r = resolve(Case{});
  INFO(r.lines());
  REQUIRE(r.result.config);
  const auto& c = *r.result.config;
  REQUIRE(registry().find("ALG-EDF-v1") != nullptr);
  REQUIRE(registry().find("ALG-EDF-v1")->variants.size() == 1);
  CHECK(c.find("models.ALG-EDF-v1") == nullptr);
  CHECK(c.variant_of("ALG-EDF-v1") == registry().find("ALG-EDF-v1")->default_variant);
  CHECK(c.find("models.MDL-RAD-LOOKCOMB-v1") != nullptr);
  CHECK(c.variant_of("MDL-RAD-LOOKCOMB-v1") == "NCI");
  for (const auto& m : c.find("models")->as_table()) {
    INFO(m.key);
    CHECK(registry().find(m.key)->variants.size() >= 2);
  }
}

TEST_CASE("TST-SCN-008: format version read rules", "[config][validate][TST-SCN-008]") {
  for (std::string_view v : {"2.0", "1.9", "1.00", "1", "01.0", "x"}) {
    INFO(v);
    CHECK(only(with_edit([v](std::string& s) {
            replace(s, "format_version = \"1.0\"", "format_version = \"" + std::string(v) + "\"");
          })) == Rules{"CFG_FORMAT_VERSION"});
  }
  // A key that exists since 1.1 in a 1.0 file (a test schema; CH10 10.1.10).
  std::string text;
  for (const auto& f : reg::embedded::schema_files()) {
    if (f.path == "schemas/config.schema.toml") text.assign(reinterpret_cast<const char*>(f.bytes.data()), f.bytes.size());
  }
  const auto at = text.find("path = \"radar_control.pfa_lin\"");
  REQUIRE(at != std::string::npos);
  text.replace(text.find("since = \"1.0\"", at), 13, "since = \"1.1\"");
  const auto s11 = cfg::Schema::parse(text);
  REQUIRE(s11);
  MemoryFiles files;
  std::string bytes = read_text(scenario_path("scn_arc_single")) + "\n[radar_control]\npfa_lin = 1e-6\n";
  files.put(scenario_path("scn_arc_single"), bytes);
  cfg::ResolveOptions o;
  o.deploy_root = repo_root();
  o.plugins = test_plugins();
  const auto res = cfg::resolve_config({scenario_path("scn_arc_single"), std::nullopt}, o, *s11, registry(), files);
  REQUIRE(res.log.messages().size() == 1);
  const cfg::Message& m = res.log.messages()[0];
  CHECK(m.rule == "CFG_UNKNOWN_KEY");
  CHECK(m.path == "radar_control.pfa_lin");
  CHECK(m.source.where == "scenarios/scn_arc_single.toml");
}

TEST_CASE("string lengths and repeated list elements are CFG_RANGE at S1 (CH10 10.1.7, 10.2.2; CH08 8.6.3)",
          "[config][validate]") {
  // meta.title holds at most 200 Unicode scalar values (schema len "0-200").
  const std::string title200(200, 'x');
  CHECK(with_edit([&](std::string& s) {
          replace(s, "title = \"Single aircraft on a constant-range arc (R = 90 km, k = 2, T = 1 s)\"",
                  "title = \"" + title200 + "\"");
        }).count("CFG_RANGE") == 0);
  const Run long_title = with_edit([&](std::string& s) {
    replace(s, "title = \"Single aircraft on a constant-range arc (R = 90 km, k = 2, T = 1 s)\"",
            "title = \"" + title200 + "y\"");
  });
  REQUIRE(long_title.count("CFG_RANGE") == 1);
  CHECK(long_title.first("CFG_RANGE")->stage == cfg::Stage::kS1);
  CHECK(long_title.first("CFG_RANGE")->path == "meta.title");
  CHECK(long_title.first("CFG_RANGE")->text == "string length 201 outside 0-200 characters");
  // Two-byte UTF-8 characters count once: 64 of them fit target.label (0-64), 65 do not.
  std::string label64;
  for (int i = 0; i < 64; ++i) label64 += "\xC3\xA9";
  CHECK(with_edit([&](std::string& s) { replace(s, "spawn_us = 0\n", "spawn_us = 0\nlabel = \"" + label64 + "\"\n"); })
            .count("CFG_RANGE") == 0);
  const Run long_label = with_edit([&](std::string& s) {
    replace(s, "spawn_us = 0\n", "spawn_us = 0\nlabel = \"" + label64 + "\xC3\xA9\"\n");
  });
  REQUIRE(long_label.count("CFG_RANGE") == 1);
  CHECK(long_label.first("CFG_RANGE")->path == "target[t1].label");
  // radar_control.policy_may_change holds no element twice: the repeated element is CFG_RANGE.
  const Run twice = with_edit([](std::string& s) { append(s, "\n[radar_control]\npolicy_may_change = [\"K\", \"SHED\", \"K\"]\n"); });
  REQUIRE(twice.count("CFG_RANGE") == 1);
  CHECK(twice.first("CFG_RANGE")->stage == cfg::Stage::kS1);
  CHECK(twice.first("CFG_RANGE")->value == "\"K\"");
  CHECK(twice.first("CFG_RANGE")->text == "K is listed twice (CH08 8.6.3)");
}

TEST_CASE("evaluation.stat.alpha is at least 0.001 (CH11 11.10.12)", "[config][validate]") {
  const auto with_alpha = [](std::string_view v) {
    return with_edit([v](std::string& s) { append(s, "\n[evaluation.stat]\nalpha = " + std::string(v) + "\n"); });
  };
  for (std::string_view v : {"0.001", "0.2"}) {
    const Run r = with_alpha(v);
    INFO(v << "\n" << r.lines());
    CHECK(r.result.log.messages().empty());
    CHECK(r.result.config);
  }
  for (std::string_view v : {"0.0009", "0.21"}) {
    const Run r = with_alpha(v);
    INFO(v << "\n" << r.lines());
    CHECK_FALSE(r.result.config);
    REQUIRE(only(r) == Rules{"CFG_RANGE"});
    CHECK(r.first("CFG_RANGE")->stage == cfg::Stage::kS1);
    CHECK(r.first("CFG_RANGE")->path == "evaluation.stat.alpha");
    CHECK(r.first("CFG_RANGE")->text == "value outside [0.001, 0.2]");
  }
}

TEST_CASE("unknown keys: E-CFG, or W-CFGUNKNOWN with --allow-unknown-keys (REQ-SCN-003)", "[config][validate]") {
  Case c;
  c.edit = [](std::string& s) { append(s, "\n[radar]\npfa_lin = 1e-6\n\n[foo]\nbar = 1\n"); };
  CHECK(resolve(c).count("CFG_UNKNOWN_KEY") == 2);
  c.allow_unknown = true;
  const Run r = resolve(c);
  INFO(r.lines());
  REQUIRE(r.result.config);
  CHECK(r.count("CFG_UNKNOWN_KEY") == 2);
  CHECK(r.first("CFG_UNKNOWN_KEY")->severity == "W-CFGUNKNOWN");
  CHECK(r.result.config->find("radar.pfa_lin") == nullptr);
  CHECK(r.result.config->find("foo") == nullptr);
  // A quoted key outside the bare-key characters is an unknown key (10.1.1).
  c.allow_unknown = false;
  c.edit = [](std::string& s) { append(s, "\n[radar_control]\n\"pfa lin\" = 1e-6\n"); };
  CHECK(only(resolve(c)) == Rules{"CFG_UNKNOWN_KEY"});
}

TEST_CASE("inactive declarations are warned and left out of C (W-CFGINACTIVE)", "[config][validate]") {
  const Run base = resolve(Case{});
  REQUIRE(base.result.config);
  const Run r = with_edit([](std::string& s) {
    replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\nMDL-TGT-BLAIR6-v1 = \"RECON-FIG\"");
    append(s, "\n[alg.hpedf]\nk_permille = 700\n\n[track_class.fighter]\ndwells = 1\n\n[alg.edf.fighter]\n"
              "band_edges_m = [0.0]\nperiod_us = [250_000]\nk = [1]\n");
  });
  INFO(r.lines());
  REQUIRE(r.result.config);
  CHECK(r.count("CFG_INACTIVE_KEY") == 6);
  for (const cfg::Message& m : r.result.log.messages()) CHECK(m.severity == "W-CFGINACTIVE");
  CHECK(r.result.config->find("models.MDL-TGT-BLAIR6-v1") == nullptr);
  CHECK(r.result.config->find("track_class.fighter") == nullptr);
  CHECK(r.result.config->find("alg.edf.fighter") == nullptr);
  // Unused keys do not change the hash (10.1.4).
  CHECK(r.result.config->config_hash == base.result.config->config_hash);
}

TEST_CASE("required keys: unconditional, per element and by condition (CFG_REQUIRED)", "[config][validate]") {
  {
    const Run r = with_edit([](std::string& s) { replace(s, "arc.speed_mps = 280.0\n", ""); });
    CHECK(only(r) == Rules{"CFG_REQUIRED"});
    CHECK(r.first("CFG_REQUIRED")->path == "target[t1].arc.speed_mps");
  }
  {
    const Run r = with_edit([](std::string& s) { replace(s, "end_us = 180_000_000\n", ""); });
    CHECK(only(r) == Rules{"CFG_REQUIRED"});
    CHECK(r.first("CFG_REQUIRED")->path == "run.end_us");
  }
  {
    const Run r = with_edit([](std::string& s) { replace(s, "cue_range_m = 200_000.0\n", ""); });
    CHECK(only(r) == Rules{"CFG_REQUIRED"});
    CHECK(r.first("CFG_REQUIRED")->path == "target[t1].cue_range_m");
  }
  {
    // The EDF class keys are required for every class that can create tracks (10.2.4); the class "fast" inherits
    // the aircraft class keys (10.2.5) but not the plug-in class table.
    const Run r = with_edit([](std::string& s) {
      replace(s, "kind = \"AIRCRAFT-ARC\"", "kind = \"AIRCRAFT-ARC\"\ntrack_class = \"fast\"");
      replace(s, "[alg.edf.aircraft]", "[track_class.fast]\ninherit = \"aircraft\"\nweight = 3.0\n\n[alg.edf.aircraft]");
    });
    INFO(r.lines());
    CHECK(only(r) == Rules{"CFG_INACTIVE_KEY", "CFG_REQUIRED"});  // scenario sources sort before registry ones
    CHECK(r.count("CFG_REQUIRED") == 3);
    REQUIRE(r.has("CFG_REQUIRED"));
    CHECK(r.first("CFG_REQUIRED")->path == "alg.edf.fast.band_edges_m");
    // aircraft is no class of this run: its declared keys and its EDF table are dropped.
    CHECK(r.count("CFG_INACTIVE_KEY") == 4);
    Case ok;
    ok.edit = [](std::string& s) {
      replace(s, "kind = \"AIRCRAFT-ARC\"", "kind = \"AIRCRAFT-ARC\"\ntrack_class = \"fast\"");
      replace(s, "[alg.edf.aircraft]", "[track_class.fast]\ninherit = \"aircraft\"\nweight = 3.0\ndwells = 2\n\n[alg.edf.fast]");
    };
    const Run r2 = resolve(ok);
    INFO(r2.lines());
    REQUIRE(r2.result.config);
    const auto& c = *r2.result.config;
    CHECK(c.classes == std::vector<std::string>{"fast"});
    CHECK(c.find("track_class.fast.weight")->as_float() == 3.0);
    CHECK(c.find("track_class.fast.a_lat_max_mps2")->as_float() == 68.64655);  // aircraft class default
    CHECK(c.find("track_class.fast.inherit") == nullptr);
    CHECK(c.find("track_class.aircraft") == nullptr);
  }
  {
    // run.master_seed may come from --seed instead (CH02 2.8.5).
    const Run r = with_edit([](std::string& s) { replace(s, "master_seed = 1101\n", ""); });
    CHECK(only(r) == Rules{"CFG_REQUIRED"});
    Case c;
    c.seed = 77;
    c.edit = [](std::string& s) { replace(s, "master_seed = 1101\n", ""); };
    const Run ok = resolve(c);
    REQUIRE(ok.result.config);
    CHECK(ok.result.config->master_seed == 77);
  }
}
