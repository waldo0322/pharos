// SPDX-License-Identifier: MIT
// tests/unit/config/test_resolve_rules.cpp: resolver rules at their edges: keys of unused variants (CH10 10.1.6a,
// 10.7.12), the test. section of a TEST run in the resolved file (10.1.8, REQ-SCN-007), message sources (10.5.3),
// S1 completeness (10.1.5), meta.presets duplicates (10.2.2), class tables named like plug-in keys (10.2.4), the
// [models] table given by --set (10.1.6), the parent's range on an inheriting class (10.2.5), the p0 default
// (CH07 7.7.5), the format version of layers 4 and 5 (10.1.10), the group count bound (10.3.6) and the ranges of M
// and r given by the options.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include "core/config/hash.hpp"
#include "core/config/rules.hpp"
#include "core/config/writer.hpp"
#include "core/registry/embedded.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;
using sim::serial::TomlValue;

void append(std::string& s, std::string_view text) { s.append(text); }

const reg::Registry& all_implemented() {
  static const reg::Registry r = fixture_registry([](sim::serial::Value& files) {
    for (auto& f : files.as_object()) {
      sim::serial::Value* entries = f.value.find("entry");
      if (entries == nullptr || !entries->is_array()) continue;
      for (sim::serial::Value& e : entries->as_array()) {
        sim::serial::Value* vs = e.find("variant");
        if (vs == nullptr || !vs->is_array()) continue;
        for (sim::serial::Value& v : vs->as_array()) v.set("implemented", sim::serial::Value::boolean(true));
      }
    }
  });
  return r;
}

Run run_edit(std::function<void(std::string&)> edit, std::vector<std::string> sets = {}, const reg::Registry* registry = nullptr,
             std::string scenario = "scn_arc_single") {
  Case c;
  c.scenario = std::move(scenario);
  c.edit = std::move(edit);
  c.set_list = std::move(sets);
  c.registry = registry;
  return resolve(c);
}

std::string config_text(const cfg::ResolvedConfig& c) { return cfg::write_canonical(cfg::config_file_tree(c.tree, kVersion), kVersion); }

// Re-reads resolved bytes as <tree>/out/resolve_rules_run/config.resolved.toml.
Run reread(const std::string& bytes) {
  MemoryFiles files;
  const fs::path p = repo_root() / "out" / "resolve_rules_run" / "config.resolved.toml";
  files.put(p, bytes);
  cfg::ResolveOptions o;
  o.deploy_root = repo_root();
  o.plugins = test_plugins();
  return Run{cfg::resolve_config({p, std::nullopt}, o, schema(), registry(), files)};
}

std::size_t errors(const Run& r) {
  std::size_t n = 0;
  for (const cfg::Message& m : r.result.log.messages()) n += m.error() ? 1 : 0;
  return n;
}

}  // namespace

TEST_CASE("CH10 10.7.12: keys of a variant the run does not use are inactive", "[config][fill][variants]") {
  // MDL-RRM-SEARCH-v1 = NONE: the SCHEDULED key is warned and left out of C, and so are the other variant keys
  const Run none = run_edit([](std::string& s) {
    replace(s, "[track_class.aircraft]", "[search]\ndwells_per_frame = 300\n\n[track_class.aircraft]");
  });
  INFO(none.lines());
  REQUIRE(none.result.config);
  CHECK(none.count("CFG_INACTIVE_KEY") == 1);
  CHECK(none.first("CFG_INACTIVE_KEY")->path == "search.dwells_per_frame");
  CHECK(none.first("CFG_INACTIVE_KEY")->severity == "W-CFGINACTIVE");
  CHECK(none.result.config->find("search.dwells_per_frame") == nullptr);
  for (std::string_view key : {"search.phase_us", "search.frame_us", "search.block_us"}) {
    INFO(key);
    CHECK(none.result.config->find(key) == nullptr);
  }
  // the default run: keys of the default variants only (confirmation IMMEDIATE, Pd estimate CMLE-LB, range
  // GATE-RELATIVE, line of sight SPHERICAL, deletion EXISTENCE)
  const Run base = resolve(Case{});
  REQUIRE(base.result.config);
  for (std::string_view key : {"track_mgmt.confirm.m", "track_mgmt.confirm.n", "track_mgmt.confirm.p_confirm",
                               "track_mgmt.pdest.median_window", "radar.range.snr_k_lin", "geo.los.dndh_perm",
                               "track_mgmt.delete.count_k", "track_mgmt.delete.score_dl"}) {
    INFO(key);
    CHECK(base.result.config->find(key) == nullptr);
  }
  // the key reappears when its variant is selected; its default fills C
  const Run seq = run_edit([](std::string& s) { replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\nMDL-TRK-CONFIRM-v1 = \"M-OF-N\""); });
  REQUIRE(seq.result.config);
  REQUIRE(seq.result.config->find("track_mgmt.confirm.n") != nullptr);
  CHECK(seq.result.config->find("track_mgmt.confirm.n")->as_int() == 3);
}

TEST_CASE("resolved settings accept redundant scheduling declarations", "[config][writer]") {
  const Run base = resolve(Case{});
  REQUIRE(base.result.config);
  const std::string text = config_text(*base.result.config);
  std::string saved = text;
  replace(saved, "[models]\n", "[models]\nMDL-RRM-OVERLOAD-v1 = \"DEFER-MINREV\"\nMDL-RRM-RELOOK-v1 = \"NOMINAL\"\n");
  const Run again = reread(saved);
  INFO(again.lines());
  REQUIRE(again.result.config);
  CHECK(again.result.log.messages().empty());
  CHECK(again.result.config->config_hash == base.result.config->config_hash);
  CHECK(config_text(*again.result.config) == text);
  CHECK(text.find("MDL-RRM-OVERLOAD-v1") == std::string::npos);
  CHECK(text.find("MDL-RRM-RELOOK-v1") == std::string::npos);
}

TEST_CASE("unknown scheduling variants are CFG_MODEL_ID in every input layer", "[config][validate]") {
  for (const std::string name : {"FAST", "SKIP", "CATCHUP"}) {
    const std::string id = name == "FAST" ? "MDL-RRM-RELOOK-v1" : "MDL-RRM-OVERLOAD-v1";
    const std::string key = "models." + id;
    const std::string assignment = id + " = \"" + name + "\"\n";
    for (const std::string layer : {"scenario", "preset", "cell", "set"}) {
      CAPTURE(name, layer);
      Case c;
      if (layer == "scenario") {
        c.edit = [&](std::string& s) { replace(s, "[models]\n", "[models]\n" + assignment); };
      } else if (layer == "preset") {
        c.edit = [](std::string& s) { replace(s, "[meta]\n", "[meta]\npresets = [\"bad\"]\n"); };
        c.presets["bad"] = "[meta]\nkind = \"PRESET\"\nformat_version = \"1.0\"\n[models]\n" + assignment;
      } else if (layer == "cell") {
        c.cell = cfg::CampaignCell{0, {{key, TomlValue::string(name)}}};
      } else {
        c.set_list = {key + "=\"" + name + "\""};
      }
      const Run r = resolve(c);
      INFO(r.lines());
      REQUIRE(errors(r) == 1);
      const auto* m = r.first("CFG_MODEL_ID");
      REQUIRE(m);
      CHECK(m->error());
      CHECK(m->path == key);
      CHECK(m->text == id + " has no variant " + name);
    }
  }
}

TEST_CASE("a TEST run keeps its test. section in the resolved file and re-reads to the same C", "[config][writer]") {
  Case c;
  c.edit = [](std::string& s) {
    replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"TEST\"");
    append(s, "\n[test.eval]\nprepoint_off = true\n");
  };
  const Run first = resolve(c);
  INFO(first.lines());
  REQUIRE(first.result.config);
  REQUIRE(first.result.config->find("test.eval.prepoint_off") != nullptr);
  const std::string text = config_text(*first.result.config);
  CHECK(text.find("\n[test.eval]\nprepoint_off = true\n") != std::string::npos);
  // H_cfg recomputed from the resolved bytes by tools/python/ch10/recompute_hcfg.py, an independent reading of
  // 10.1.9 (J, X, JCS, SHA-256); keys of unused variants are left out of C, [models] holds the items of two or more
  // variants
  CHECK(first.result.config->config_hash == "9576eb0446e76948336fddf1cf2e3ad56d0e1329af7e4cb4823c06292adc8d1c");
  const Run again = reread(text);
  INFO(again.lines());
  REQUIRE(again.result.config);
  CHECK(again.result.config->find("test.eval.prepoint_off") != nullptr);
  CHECK(again.result.config->config_hash == first.result.config->config_hash);
  CHECK(config_text(*again.result.config) == text);
  // the switch is hashed; an empty table in the section is no value and leaves C and H_cfg alone
  Case plain;
  plain.edit = [](std::string& s) { replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"TEST\""); };
  const Run p = resolve(plain);
  REQUIRE(p.result.config);
  CHECK(p.result.config->config_hash == "c17ade7fba390f526464ac3187ab9b6c4fdafec43267fc72214c849d3ce78ca6");
  CHECK(p.result.config->config_hash != first.result.config->config_hash);
  Case empty = plain;
  empty.edit = [](std::string& s) {
    replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"TEST\"");
    append(s, "\n[test.eval]\n");
  };
  const Run e = resolve(empty);
  REQUIRE(e.result.config);
  CHECK(e.result.config->find("test") == nullptr);
  CHECK(e.result.config->config_hash == p.result.config->config_hash);
  // outside TEST the section is refused
  const Run exp = run_edit([](std::string& s) { append(s, "\n[test.eval]\nprepoint_off = true\n"); });
  CHECK(exp.count("CFG_COMBINATION") == 1);
}

TEST_CASE("an inheriting class is judged by the range of its standard parent at S2 (CH10 10.2.5)", "[config][classes]") {
  auto edit = [](std::string v_max) {
    return [v_max](std::string& s) {
      replace(s, "kind = \"AIRCRAFT-ARC\"", "kind = \"AIRCRAFT-ARC\"\ntrack_class = \"fast\"");
      replace(s, "[alg.edf.aircraft]", "[track_class.fast]\ninherit = \"aircraft\"\ndwells = 2\nv_max_mps = " + v_max +
                                          "\n\n[alg.edf.fast]");
    };
  };
  // 2500 m/s lies in the aircraft class range (0, 3000]; 5000 m/s passes S1 (the range of other classes, (0, 8000])
  // and leaves the parent's range at S2.
  CHECK_FALSE(run_edit(edit("2500.0")).has("CFG_RANGE"));
  const Run out = run_edit(edit("5000.0"));
  INFO(out.lines());
  REQUIRE(out.count("CFG_RANGE") == 1);
  CHECK(out.first("CFG_RANGE")->stage == cfg::Stage::kS2);
  CHECK(out.first("CFG_RANGE")->path == "track_class.fast.v_max_mps");
  CHECK(out.first("CFG_RANGE")->text == "value outside (0, 3000] of the parent class aircraft");
}

TEST_CASE("<source> of a value no layer set is registry (CH10 10.5.3)", "[config][messages]") {
  // Combination rule 4 with CURVED-SPHERE as the registry default of MDL-GEO-EARTH-v1
  const Run r1 = run_edit([](std::string& s) {
    replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\nMDL-GEO-LOS-v1 = \"NONE\"");
  }, {}, &all_implemented());
  INFO(r1.lines());
  REQUIRE(r1.has("CFG_COMBINATION"));
  CHECK(r1.first("CFG_COMBINATION")->line() ==
        "E-CFG CFG_COMBINATION registry models.MDL-GEO-EARTH-v1 = \"CURVED-SPHERE\": CURVED-SPHERE cannot be combined "
        "with MDL-GEO-LOS-v1:NONE");
  // X23 on evaluation.stat.runs_total_stage2 (its default 1000) when only runs_stage1 is declared
  const Run x23 = run_edit([](std::string& s) { append(s, "\n[evaluation.stat]\nruns_stage1 = 1000\n"); });
  INFO(x23.lines());
  REQUIRE(x23.has("CFG_CROSS_KEY"));
  CHECK(x23.first("CFG_CROSS_KEY")->source.text() == "registry");
  CHECK(x23.first("CFG_CROSS_KEY")->path == "evaluation.stat.runs_total_stage2");
  // a table a --set creates on the way is the --set's: the CFG_PATH of a class table named like the plug-in key k1
  const Run set = run_edit({}, {"alg.qram.k1.gamma=1.0"});
  INFO(set.lines());
  REQUIRE(set.has("CFG_PATH"));
  CHECK(set.first("CFG_PATH")->source.text() == "--set#1");
  // a declared value keeps its file position (runs_stage1 keeps its default 200)
  const Run declared = run_edit([](std::string& s) { append(s, "\n[evaluation.stat]\nruns_total_stage2 = 150\n"); });
  INFO(declared.lines());
  REQUIRE(declared.has("CFG_CROSS_KEY"));
  CHECK(declared.first("CFG_CROSS_KEY")->source.text() == "scenarios/scn_arc_single.toml:45:1");
}

TEST_CASE("meta.presets holds no duplicate name (CH10 10.2.2)", "[config][s1]") {
  const Run r = run_edit([](std::string& s) {
    replace(s, "purpose = \"EXPERIMENT\"",
            "presets = [\"blair96_radar\", \"blair96_geometry\", \"blair96_radar\"]\npurpose = \"EXPERIMENT\"");
  });
  INFO(r.lines());
  REQUIRE(r.count("CFG_RANGE") == 1);
  const cfg::Message* m = r.first("CFG_RANGE");
  CHECK(m->stage == cfg::Stage::kS1);
  CHECK(m->path == "meta.presets");
  CHECK(m->value == "\"blair96_radar\"");
  CHECK(m->text == "preset blair96_radar is named twice (CH10 10.2.2)");
  CHECK(m->source.line == 10);
  CHECK(m->source.column == 49);   // the third element
  CHECK(errors(r) == 1);
}

TEST_CASE("a file without [meta] still gets the other S1 checks (CH10 10.1.5)", "[config][s1]") {
  const Run r = run_edit([](std::string& s) {
    const auto a = s.find("[meta]");
    const auto b = s.find("[run]");
    s.erase(a, b - a);
    append(s, "\n[radar]\npfa_lin = 1e-6\n");
  });
  INFO(r.lines());
  CHECK(r.has("CFG_FILE_KIND"));
  CHECK(r.has("CFG_UNKNOWN_KEY"));
  CHECK(r.first("CFG_UNKNOWN_KEY")->path == "radar.pfa_lin");
}

TEST_CASE("a class table named like a plug-in key is CFG_PATH at S2 in a file too (CH10 10.2.4)", "[config][s1]") {
  // ALG-QRAM-v1 has the plug-in key k1 and the class keys gamma, kt_s, kr_m (the only plug-in in the schema with both;
  // the rule holds whether or not the plug-in is listed).
  const Run r = run_edit([](std::string& s) { append(s, "\n[alg.qram.k1]\ngamma = 1.0\nkt_s = 1.0\nkr_m = 0.0\n"); });
  INFO(r.lines());
  CHECK_FALSE(r.has("CFG_TYPE"));
  REQUIRE(r.count("CFG_PATH") == 1);
  const cfg::Message* m = r.first("CFG_PATH");
  CHECK(m->stage == cfg::Stage::kS2);
  CHECK(m->path == "alg.qram.k1");
  CHECK(m->text == "class name k1 equals the plugin key alg.qram.k1 (CH10 10.2.4)");
  CHECK(m->source.where == "scenarios/scn_arc_single.toml");
  CHECK(m->source.line == 44);
  // the members are still checked as class keys at S1
  const Run bad = run_edit([](std::string& s) { append(s, "\n[alg.qram.k1]\ngamma = \"x\"\n"); });
  CHECK(bad.has("CFG_TYPE"));
}

TEST_CASE("[models] given as one table by --set is judged like the file table (CH10 10.1.6)", "[config][s1]") {
  const Run select = run_edit({}, {"models={ MDL-RAD-WAVEFORM-v1 = \"SELECT\" }"});
  INFO(select.lines());
  REQUIRE(select.count("CFG_MODEL_ID") == 1);
  CHECK(select.first("CFG_MODEL_ID")->stage == cfg::Stage::kS2);
  CHECK_FALSE(select.has("CFG_ENUM"));
  const Run unknown = run_edit({}, {"models={ MDL-FOO-v1 = \"X\" }"});
  INFO(unknown.lines());
  CHECK(unknown.count("CFG_MODEL_ID") == 1);
  CHECK_FALSE(unknown.has("CFG_UNKNOWN_KEY"));
  const Run number = run_edit({}, {"models={ MDL-RAD-WAVEFORM-v1 = 3 }"});
  CHECK(number.count("CFG_TYPE") == 1);
}

TEST_CASE("layers 4 and 5 are read with the program's format version (CH10 10.1.10)", "[config][s1][TST-SCN-008]") {
  // a test schema whose tracker.gate.gamma exists since 1.1: newer than a 1.0 file; --set is judged against the program
  // format (kFormatMinor = 0, so the --set is refused as well)
  std::string text;
  for (const auto& f : sim::core::registry::embedded::schema_files()) {
    if (f.path == "schemas/config.schema.toml") text.assign(reinterpret_cast<const char*>(f.bytes.data()), f.bytes.size());
  }
  REQUIRE_FALSE(text.empty());
  const std::string from = "path = \"tracker.gate.gamma\"";
  const auto at = text.find(from);
  REQUIRE(at != std::string::npos);
  const auto since = text.find("since = \"1.0\"", at);
  REQUIRE(since != std::string::npos);
  text.replace(since, 13, "since = \"1.1\"");
  std::string err;
  const auto newer = cfg::Schema::parse(text, &err);
  INFO(err);
  REQUIRE(newer.has_value());
  Case file;
  file.schema = &*newer;
  file.edit = [](std::string& s) { append(s, "\n[tracker.gate]\ngamma = 16.0\n"); };
  const Run in_file = resolve(file);
  CHECK(in_file.count("CFG_UNKNOWN_KEY") == 1);
  Case set;
  set.schema = &*newer;
  set.set_list = {"tracker.gate.gamma=16.0"};
  const Run by_set = resolve(set);
  CHECK(by_set.count("CFG_UNKNOWN_KEY") == 1);
  // with --allow-unknown-keys the newer key is a warning and is dropped (10.5.2 CFG_UNKNOWN_KEY)
  file.allow_unknown = true;
  const Run warned = resolve(file);
  INFO(warned.lines());
  REQUIRE(warned.count("CFG_UNKNOWN_KEY") == 1);
  CHECK_FALSE(warned.first("CFG_UNKNOWN_KEY")->error());
}

TEST_CASE("the p0 default is 1 - epsilon_p with the internal constant p_clamp (CH07 7.7.5, EQ-07-045)",
          "[config][fill]") {
  const Run r = run_edit([](std::string& s) {
    replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\nMDL-RAD-FA-v1 = \"ON\"");
  });
  INFO(r.lines());
  REQUIRE(r.result.config);
  const TomlValue* v = r.result.config->find("track_mgmt.p0");
  REQUIRE(v != nullptr);
  CHECK(v->as_float() == 1.0 - 1e-12);
  CHECK(v->as_float() == 0.99999999999900002);
  // epsilon_p is no configuration key (CH07 7.8.4)
  const Run key = run_edit([](std::string& s) { append(s, "\n[track_mgmt.exist]\np_clamp = 1e-6\n"); });
  CHECK(key.count("CFG_UNKNOWN_KEY") == 1);
}

TEST_CASE("the group count bound and the ranges of M and r from the options", "[config][rules][ids]") {
  // CH10 10.3.6: at most 2^16 - 2 groups (EQ-10-006)
  auto groups = [](std::size_t n) {
    TomlValue c;
    sim::serial::TomlArray arr(n, TomlValue());
    c.set("target_group", TomlValue::array(std::move(arr)));
    cfg::Merged d;
    cfg::ValidationLog log;
    cfg::assign_explicit_target_ids(c, d, log);
    return log.count("SCN_TARGET_ID");
  };
  CHECK(groups(65534) == 0);
  CHECK(groups(65535) == 1);
  // M and r given by the options keep the ranges of run.master_seed and run.index
  Case seed;
  seed.seed = -1;
  const Run bad_seed = resolve(seed);
  INFO(bad_seed.lines());
  REQUIRE(bad_seed.count("CFG_RANGE") == 1);
  CHECK(bad_seed.first("CFG_RANGE")->path == "run.master_seed");
  Case good;
  good.seed = 0;
  CHECK(errors(resolve(good)) == 0);
}
