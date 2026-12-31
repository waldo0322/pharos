// SPDX-License-Identifier: MIT
// tests/unit/config/test_files.cpp: the standard files of CH10 10.7 (presets/, scenarios/scn_blair_t1 - t6,
// scn_arc_single, scn_load_base, scn_load_w2, scn_overload_demo) resolve with the embedded registry and the shared
// static period tables of CH15 15.3.4 (TV-EXP-015); the canonical writer of 10.1.8 (REQ-SCN-006); re-reading
// config.resolved.toml gives the same C, H_cfg and bytes (TST-SCN-007 (a), TST-ARC-016); re-reading a FULL file
// keeps its [models] in U, except those of a policy that the run no longer selects (10.1.8); BLAIR-PRESET fill
// (10.3.2) and the turn-list defaults (10.3.4); an unused class declared by a preset leaves H_cfg unchanged (10.2.4,
// 10.2.5).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "core/config/hash.hpp"
#include "core/config/writer.hpp"
#include "core/hash/sha256.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;
using sim::serial::TomlValue;

const fs::path kRunFolder = fs::path("out") / "config_test_run";

std::string config_text(const cfg::ResolvedConfig& c) {
  return cfg::write_canonical(cfg::config_file_tree(c.tree, kVersion), kVersion);
}

// Resolves bytes stored as <tree>/out/config_test_run/<name> (a run folder: no presets next to it).
Run resolve_bytes(const std::string& bytes, std::string_view name = "config.resolved.toml", cfg::ResolveOptions o = {},
                  const reg::Registry& items = registry()) {
  MemoryFiles files;
  const fs::path p = repo_root() / kRunFolder / fs::path(std::string(name));
  files.put(p, bytes);
  o.deploy_root = repo_root();
  o.plugins = test_plugins();
  return Run{cfg::resolve_config({p, std::nullopt}, o, schema(), items, files)};
}

// Turns the config.resolved.toml of SCN-BLAIR-T1 into its FULL form: AIRCRAFT-SEGMENTS with origin.kind (the S3
// writer of sim_world makes it; the motion values here only need to pass S1 and S2).
void expand_blair_target(std::string& text) {
  replace(text, "resolution = \"CONFIG\"", "resolution = \"FULL\"");
  replace(text, "kind = \"BLAIR-PRESET\"", "kind = \"AIRCRAFT-SEGMENTS\"\norigin.kind = \"BLAIR-PRESET\"\n"
          "segments.alt_m = 1260.0\nsegments.course_deg = 153.35\nsegments.speed_mps = 290.0\n"
          "segments.x0_m = -29460.0\nsegments.y0_m = 72940.0");
  replace(text, "preset = \"T1\"\n", "");
}

const TomlValue& target0(const cfg::ResolvedConfig& c) { return c.tree.find("target")->as_array().front(); }

// An empty folder under the system temporary folder; removed at the end.
struct TempFolder {
  fs::path path;
  explicit TempFolder(std::string_view prefix) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path = fs::temp_directory_path() / (std::string(prefix) + std::to_string(stamp));
    fs::create_directories(path);
  }
  ~TempFolder() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
  TempFolder(const TempFolder&) = delete;
  TempFolder& operator=(const TempFolder&) = delete;
};

void write_file(const fs::path& p, std::string_view bytes) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  REQUIRE(out.good());
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  REQUIRE(out.good());
}

// Resolves a scenario file on disk, with the tree as deploy root.
Run resolve_file(const fs::path& scenario) {
  cfg::ResolveOptions o;
  o.deploy_root = repo_root();
  o.plugins = test_plugins();
  return Run{cfg::resolve_config({scenario, std::nullopt}, o, schema(), registry(), cfg::DiskFileSource())};
}

// Shared static period tables of CH15 TV-EXP-015: default band edges, the periods of tables ladder and blair6.
const std::vector<double> kTableEdges = {0.0, 20000.0, 40000.0, 60000.0, 80000.0, 100000.0, 120000.0};
const std::vector<std::int64_t> kLadderPeriods = {1000000, 1000000, 1000000, 990000, 970000, 880000, 760000};
const std::vector<std::int64_t> kBlair6Periods = {1000000, 1000000, 1000000, 980000, 910000, 730000, 530000};

std::vector<double> floats_at(const cfg::ResolvedConfig& c, const std::string& path) {
  std::vector<double> out;
  const TomlValue* v = c.find(path);
  REQUIRE(v != nullptr);
  for (const TomlValue& x : v->as_array()) out.push_back(x.as_float());
  return out;
}

std::vector<std::int64_t> ints_at(const cfg::ResolvedConfig& c, const std::string& path) {
  std::vector<std::int64_t> out;
  const TomlValue* v = c.find(path);
  REQUIRE(v != nullptr);
  for (const TomlValue& x : v->as_array()) out.push_back(x.as_int());
  return out;
}

// alg.edf.<cls> of C equals a shared table with k in every band (CH15 15.3.4 EQ-15-040, TV-EXP-015).
void check_shared_table(const cfg::ResolvedConfig& c, const std::string& cls, const std::vector<std::int64_t>& periods,
                        std::int64_t k) {
  INFO("alg.edf." << cls);
  CHECK(floats_at(c, "alg.edf." + cls + ".band_edges_m") == kTableEdges);
  CHECK(ints_at(c, "alg.edf." + cls + ".period_us") == periods);
  CHECK(ints_at(c, "alg.edf." + cls + ".k") == std::vector<std::int64_t>(kTableEdges.size(), k));
}

}  // namespace

TEST_CASE("SCN-BLAIR-T1 - T6 resolve with the Blair presets and table defaults", "[config][files]") {
  const double rcs[] = {4.0, 2.0, 1.5, 1.7, 1.2, 1.9};
  const std::int64_t life[] = {165000000, 150000000, 145000000, 185000000, 182000000, 188000000};
  for (int n = 1; n <= 6; ++n) {
    Case c;
    c.scenario = "scn_blair_t" + std::to_string(n);
    const Run r = resolve(c);
    INFO(c.scenario << "\n" << r.lines());
    CHECK(r.result.log.messages().empty());
    REQUIRE(r.result.config);
    const auto& cfgc = *r.result.config;
    CHECK(cfgc.find("meta.id")->as_string() == "SCN-BLAIR-T" + std::to_string(n));
    CHECK(cfgc.find("run.end_us")->as_int() == life[n - 1]);
    CHECK(cfgc.variant_of("MDL-GEO-EARTH-v1") == "FLAT");
    CHECK(cfgc.variant_of("MDL-GEO-LOS-v1") == "NONE");
    CHECK(cfgc.variant_of("MDL-RAD-DWELL-v1") == "BLAIR");
    CHECK(cfgc.variant_of("MDL-RAD-LOOKCOMB-v1") == "BLAIR-OR");
    CHECK(cfgc.variant_of("MDL-RRM-SEARCH-v1") == "NONE");
    CHECK(cfgc.variant_of("MDL-TGT-BLAIR6-v1") == "RECON-FIG");
    CHECK(cfgc.variant_of("MDL-SCN-ARC-v1").empty());  // not used
    const TomlValue& t = target0(cfgc);
    CHECK(t.find("preset")->as_string() == "T" + std::to_string(n));
    CHECK(t.find("rcs_mean_m2")->as_float() == rcs[n - 1]);
    CHECK(t.find("life_us")->as_int() == life[n - 1]);
    CHECK(t.find("id")->as_int() == 0);
    CHECK(t.find("track_class")->as_string() == "aircraft");
    CHECK(t.find("cue_range_rule")->as_string() == "DECLARED");
    CHECK(t.find("spawn_outside_ok")->as_bool() == false);
    CHECK(t.find("segments") == nullptr);  // no motion fields on a preset target (10.1.6a)
    CHECK(cfgc.classes == std::vector<std::string>{"aircraft"});
    CHECK(cfgc.plugins == std::vector<std::string>{"ALG-EDF-v1"});
    CHECK(cfgc.master_seed == 1996);
    CHECK(cfgc.run_index == 0);
    CHECK(cfgc.find("site.height_m")->as_float() == 0.0);
    CHECK(cfgc.find("track_mgmt.n_init")->as_int() == 8);  // registry default (CH10 10.6.2)
    check_shared_table(cfgc, "aircraft", kBlair6Periods, 1);  // table blair6 (CH10 10.6.2, CH15 TV-EXP-015)
    CHECK(cfgc.find("meta.purpose")->as_string() == "VALIDATION");
    CHECK_FALSE(cfgc.exploratory.exploratory());  // validation variants in a VALIDATION scenario (CH10 10.6.3)
    // manifest config.files: the scenario, then the presets in meta.presets order (10.1.2, 10.7.5)
    REQUIRE(cfgc.files.size() == 4);
    CHECK(cfgc.files[0].rel_path == "scenarios/scn_blair_t" + std::to_string(n) + ".toml");
    CHECK(cfgc.files[1].rel_path == "presets/blair96_geometry.toml");
    CHECK(cfgc.files[2].rel_path == "presets/blair96_radar.toml");
    CHECK(cfgc.files[2].sha256 == sim::hash::to_hex(sim::hash::sha256(read_text(repo_root() / "presets" / "blair96_radar.toml"))));
    CHECK(cfgc.files[3].rel_path == "presets/std_edf_cal_blair6.toml");
    CHECK(cfgc.files[3].sha256 ==
          sim::hash::to_hex(sim::hash::sha256(read_text(repo_root() / "presets" / "std_edf_cal_blair6.toml"))));
  }
}

TEST_CASE("SCN-LOAD-BASE, SCN-LOAD-W2-BASE and SCN-OVERLOAD-DEMO take table ladder from preset std_edf_cal_ladder",
          "[config][files]") {
  // CH10 10.6.2, 10.6.6, 10.6.6a, 10.6.7; CH15 15.3.4 freezing and use, rule 4: both classes of SCN-LOAD-W2-BASE
  // carry the aircraft values of table ladder.
  for (std::string_view name : {"scn_load_base", "scn_load_w2", "scn_overload_demo"}) {
    Case c;
    c.scenario = std::string(name);
    const Run r = resolve(c);
    INFO(name << "\n" << r.lines());
    CHECK(r.result.log.messages().empty());
    REQUIRE(r.result.config);
    const auto& cfgc = *r.result.config;
    REQUIRE(cfgc.files.size() == 2);
    CHECK(cfgc.files[1].rel_path == "presets/std_edf_cal_ladder.toml");
    CHECK(cfgc.find("track_class.aircraft.dwells")->as_int() == 2);
    check_shared_table(cfgc, "aircraft", kLadderPeriods, 2);
    if (name == "scn_load_w2") {
      CHECK(cfgc.classes == std::vector<std::string>{"aircraft", "aircraft_w10"});
      CHECK(cfgc.find("track_class.aircraft_w10.dwells")->as_int() == 2);
      check_shared_table(cfgc, "aircraft_w10", kLadderPeriods, 2);
    } else {
      CHECK(cfgc.classes == std::vector<std::string>{"aircraft"});
    }
  }
  // SCN-ARC-SINGLE selects no preset and keeps its single-band placeholder table (CH10 10.6.2, 10.6.4).
  const Run arc = resolve(Case{});
  REQUIRE(arc.result.config);
  CHECK(arc.result.config->files.size() == 1);
  CHECK(floats_at(*arc.result.config, "alg.edf.aircraft.band_edges_m") == std::vector<double>{0.0});
  CHECK(ints_at(*arc.result.config, "alg.edf.aircraft.period_us") == std::vector<std::int64_t>{1000000});
  CHECK(ints_at(*arc.result.config, "alg.edf.aircraft.k") == std::vector<std::int64_t>{2});
}

TEST_CASE("SCN-ARC-SINGLE resolves with the turn-list defaults in C", "[config][files]") {
  const Run r = resolve(Case{});
  INFO(r.lines());
  REQUIRE(r.result.config);
  const auto& c = *r.result.config;
  const TomlValue& t = target0(c);
  CHECK(t.find_path("arc.slant_range_m")->as_float() == 90000.0);
  const auto& turns = t.find_path("arc.turns")->as_array();
  REQUIRE(turns.size() == 2);
  CHECK(turns[1].find("side")->as_string() == "AWAY");
  CHECK(turns[0].find("angle_deg")->as_float() == 360.0);
  CHECK(t.find("preset") == nullptr);
  CHECK(c.variant_of("MDL-SCN-ARC-v1") == "STANDARD");
  CHECK(c.variant_of("MDL-GEO-EARTH-v1") == "CURVED-SPHERE");
  // 10.3.4: an omitted turn field gets its default, so both spellings hash alike.
  Case omitted;
  omitted.edit = [](std::string& s) {
    replace(s, "{ t_on_us = 40_000_000, n_g = 3.0, angle_deg = 360.0, side = \"TOWARD\" }", "{ t_on_us = 40_000_000, n_g = 3.0 }");
  };
  const Run r2 = resolve(omitted);
  REQUIRE(r2.result.config);
  CHECK(r2.result.config->config_hash == c.config_hash);
}

TEST_CASE("BLAIR-PRESET life_us is at most the table length (CH10 10.3.2)", "[config][files]") {
  Case c;
  c.scenario = "scn_blair_t1";
  c.edit = [](std::string& s) { s += "life_us = 166_000_000\n"; };
  const Run r = resolve(c);
  CHECK(r.count("CFG_RANGE") == 1);
  CHECK(r.first("CFG_RANGE")->stage == cfg::Stage::kS2);
  c.edit = [](std::string& s) { s += "life_us = 100_000_000\n"; };
  const Run ok = resolve(c);
  REQUIRE(ok.result.config);
  CHECK(target0(*ok.result.config).find("life_us")->as_int() == 100000000);
}

TEST_CASE("the canonical writer (CH10 10.1.8, REQ-SCN-006)", "[config][files][writer][TST-SCN-006]") {
  const Run r = resolve(Case{});
  REQUIRE(r.result.config);
  const std::string text = config_text(*r.result.config);
  CHECK(text.rfind("# resolved by PHAROS (resolved-file version 0.0.0-pilot); do not edit\n\n[meta]\n", 0) == 0);
  CHECK(text.find("\r") == std::string::npos);
  CHECK(text.find("\n\n\n") == std::string::npos);
  CHECK(text.find("[alg]") == std::string::npos);        // no direct values: no header
  CHECK(text.find("[track_class]") == std::string::npos);
  CHECK(text.find("\n[track_class.aircraft]\n") != std::string::npos);
  CHECK(text.find("\n[[target]]\n") != std::string::npos);
  CHECK(text.find("\narc.turns = [{ angle_deg = 360.0, n_g = 3.0, side = \"TOWARD\", t_on_us = 40000000 }, "
                  "{ angle_deg = 360.0, n_g = 5.0, side = \"AWAY\", t_on_us = 110000000 }]\n") != std::string::npos);
  CHECK(text.find("\nresolution = \"CONFIG\"\n") != std::string::npos);
  CHECK(text.find("\ngenerator = \"0.0.0-pilot\"\n") != std::string::npos);
  // Section order of 10.2.1.
  std::size_t last = 0;
  for (std::string_view h : {"\n[meta]\n", "\n[run]\n", "\n[site]\n", "\n[models]\n", "\n[target_model",
                             "\n[radar]\n", "\n[radar_control]\n", "\n[search]\n", "\n[cue]\n", "\n[tracker",
                             "\n[track_mgmt]\n", "\n[track_class.", "\n[scenario]\n", "\n[policy]\n",
                             "\n[plugins]\n", "\n[alg.", "\n[evaluation]\n", "\n[oracle]\n", "\n[logging]\n",
                             "\n[[target]]\n"}) {
    INFO(h);
    const auto at = text.find(h);
    REQUIRE(at != std::string::npos);
    CHECK(at >= last);
    last = at;
  }
  // Same tree, same bytes.
  CHECK(config_text(*resolve(Case{}).result.config) == text);
}

TEST_CASE("re-reading config.resolved.toml gives the same C, hashes and bytes (TST-SCN-007 (a))", "[config][files][TST-SCN-007]") {
  for (std::string_view name : {"scn_arc_single", "scn_blair_t1", "scn_blair_t6", "scn_load_w2"}) {
    INFO(name);
    Case c;
    c.scenario = std::string(name);
    const Run first = resolve(c);
    REQUIRE(first.result.config);
    const std::string text = config_text(*first.result.config);
    const Run again = resolve_bytes(text);
    INFO(again.lines());
    CHECK(again.result.log.messages().empty());
    REQUIRE(again.result.config);
    CHECK(again.result.config->resolution == cfg::Resolution::kConfig);
    CHECK(again.result.config->config_hash == first.result.config->config_hash);
    CHECK(again.result.config->master_seed == first.result.config->master_seed);
    CHECK(again.result.config->exploratory.reasons() == first.result.config->exploratory.reasons());
    CHECK(config_text(*again.result.config) == text);
    // h_cfg of the file tree (manifest config.hash) is stable as well.
    CHECK(cfg::full_config_hash(cfg::config_file_tree(again.result.config->tree, kVersion)) ==
          cfg::full_config_hash(cfg::config_file_tree(first.result.config->tree, kVersion)));
    CHECK(again.result.config->files.size() == 1);  // presets are not called again (10.1.8)
  }
}

TEST_CASE("a resolved file without a dwell rule keeps one length for all dwells (CH10 10.1.6)", "[config][files]") {
  // The bytes of a program that knew no other rule: no selection in [models] and no key of BY-RANGE in [radar].
  const Run first = resolve(Case{});
  REQUIRE(first.result.config);
  const std::string text = config_text(*first.result.config);
  std::string old = text;
  replace(old, "MDL-RAD-DWELL-v1 = \"BY-RANGE\"\n", "");
  replace(old, "dwell_margin_m = 5000.0\ndwell_max_us = 2000\ndwell_step_us = 500\n", "");
  const auto with_sets = [](const std::string& bytes, std::vector<std::string> sets) {
    MemoryFiles files;
    const fs::path p = repo_root() / kRunFolder / "config.resolved.toml";
    files.put(p, bytes);
    cfg::ResolveOptions o;
    o.deploy_root = repo_root();
    o.plugins = test_plugins();
    o.set_list = std::move(sets);
    return Run{cfg::resolve_config({p, std::nullopt}, o, schema(), registry(), files)};
  };
  const Run again = resolve_bytes(old);
  INFO(again.lines());
  CHECK(again.result.log.messages().empty());
  REQUIRE(again.result.config);
  CHECK(again.result.config->variant_of("MDL-RAD-DWELL-v1") == "BLAIR");
  CHECK(again.result.config->find("radar.dwell_max_us") == nullptr);
  // The rule is written, so the next reading gives the same C.
  const std::string written = config_text(*again.result.config);
  CHECK(written.find("\nMDL-RAD-DWELL-v1 = \"BLAIR\"\n") != std::string::npos);
  const Run third = resolve_bytes(written);
  REQUIRE(third.result.config);
  CHECK(config_text(*third.result.config) == written);
  // A selection of another layer wins, and a file that names the rule keeps it.
  const Run chosen = with_sets(old, {"models.MDL-RAD-DWELL-v1=\"BY-RANGE\""});
  INFO(chosen.lines());
  REQUIRE(chosen.result.config);
  CHECK(chosen.result.config->variant_of("MDL-RAD-DWELL-v1") == "BY-RANGE");
  CHECK(chosen.result.config->config_hash == first.result.config->config_hash);
  const Run named = resolve_bytes(text);
  REQUIRE(named.result.config);
  CHECK(named.result.config->variant_of("MDL-RAD-DWELL-v1") == "BY-RANGE");
  // A dwell above the longest one of BY-RANGE stays what the file says.
  std::string longer = old;
  replace(longer, "dwell_time_us = 1000\n", "dwell_time_us = 2500\n");
  const Run l = resolve_bytes(longer);
  INFO(l.lines());
  CHECK(l.result.log.messages().empty());
  REQUIRE(l.result.config);
  CHECK(l.result.config->find("radar.dwell_time_us")->as_int() == 2500);
}

TEST_CASE("empty campaign metadata and quoted test keys survive a resolved round trip", "[config][files]") {
  Case c;
  SECTION("an empty metadata table contributes no bytes") {
    c.edit = [](std::string& s) { s += "\n[meta.campaign]\n"; };
  }
  SECTION("each quoted name is one key") {
    c.edit = [](std::string& s) {
      replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"TEST\"");
      s += "\n[test]\n\"a.b\" = 1\n[test.\"a.b.c\"]\n\"d.e\" = 2\n";
    };
    c.set_list = {"test.other=3"};
  }
  const Run first = resolve(c);
  INFO(first.lines());
  REQUIRE(first.result.config);
  const auto& config = *first.result.config;
  const std::string text = config_text(config);
  if (c.set_list.empty()) {
    const Run base = resolve(Case{});
    REQUIRE(base.result.config);
    CHECK(config.config_hash == base.result.config->config_hash);
    CHECK(config.find("meta.campaign") == nullptr);
  } else {
    CHECK(text.find("\n\"a.b\" = 1\n") != std::string::npos);
    CHECK(text.find("\n[test.\"a.b.c\"]\n\"d.e\" = 2\n") != std::string::npos);
    CHECK(text.find("\nother = 3\n") != std::string::npos);
  }
  const Run again = resolve_bytes(text);
  INFO(again.lines());
  REQUIRE(again.result.config);
  CHECK(again.result.config->config_hash == config.config_hash);
  CHECK(config_text(*again.result.config) == text);
}

TEST_CASE("test must be a table in files and assignments", "[config][files]") {
  Case c;
  c.edit = [](std::string& s) { replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"TEST\""); };
  SECTION("file") {
    c.edit = [](std::string& s) {
      replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"TEST\"");
      s.insert(0, "test = 5\n");
    };
  }
  SECTION("--set") { c.set_list = {"test=5"}; }
  SECTION("campaign") { c.cell = cfg::CampaignCell{0, {{"test", TomlValue::integer(5)}}}; }
  const Run r = resolve(c);
  INFO(r.lines());
  CHECK_FALSE(r.result.config);
  REQUIRE(r.count("CFG_TYPE") == 1);
  CHECK(r.first("CFG_TYPE")->severity == "E-CFG");
  CHECK(r.first("CFG_TYPE")->stage == cfg::Stage::kS1);
  CHECK(r.first("CFG_TYPE")->path == "test");
}

TEST_CASE("a run with W-CFGINACTIVE and W-LAMBDA re-reads to the same C (REQ-ARC-030)", "[config][files]") {
  Case c;
  c.edit = [](std::string& s) {
    replace(s, "end_us = 180_000_000", "end_us = 60_000_000");
    s += "\n[alg.hpedf]\nk_permille = 700\n";
  };
  const Run first = resolve(c);
  INFO(first.lines());
  REQUIRE(first.result.config);
  CHECK(first.count("CFG_INACTIVE_KEY") == 1);
  CHECK(first.count("CFG_LAMBDA") == 1);
  CHECK(first.first("CFG_LAMBDA")->severity == "W-LAMBDA");
  const std::string text = config_text(*first.result.config);
  const Run again = resolve_bytes(text);
  INFO(again.lines());
  REQUIRE(again.result.config);
  CHECK(again.result.config->config_hash == first.result.config->config_hash);
  CHECK(config_text(*again.result.config) == text);
  // W-LAMBDA depends on the run length only (CH07 7.8.3), so the re-read warns again; nothing else.
  CHECK(again.result.log.messages().size() == 1);
  CHECK(again.count("CFG_LAMBDA") == 1);
}

TEST_CASE("a preset that declares an unused aircraft tracking class leaves H_cfg unchanged (CH10 10.2.4, 10.2.5)",
          "[config][files]") {
  // SCN-ARC-SINGLE and a preset of its own in a temporary folder; presets/<name>.toml next to the scenario is read
  // (10.1.2). No target references aircraft_w3, so its declared keys (10.2.5) and its alg.edf table (10.2.4) are
  // removed with W-CFGINACTIVE, and C and H_cfg equal those of the scenario without the preset (10.1.4).
  const TempFolder dir("pharos_config_preset_");
  fs::create_directories(dir.path / "presets");
  write_file(dir.path / "presets" / "test_unused_class.toml",
             "[meta]\nkind = \"PRESET\"\nformat_version = \"1.0\"\ntitle = \"An aircraft tracking class no target uses\"\n\n"
             "[track_class.aircraft_w3]\ninherit = \"aircraft\"\nweight = 3.0\n\n"
             "[alg.edf.aircraft_w3]\nband_edges_m = [0.0]\nperiod_us = [500_000]\nk = [2]\n");
  const fs::path scenario = dir.path / "scn_arc_single.toml";
  const std::string bytes = read_text(scenario_path("scn_arc_single"));
  write_file(scenario, bytes);
  const Run base = resolve_file(scenario);
  INFO(base.lines());
  REQUIRE(base.result.config);
  CHECK(base.result.log.messages().empty());
  std::string with = bytes;
  replace(with, "purpose = \"EXPERIMENT\"", "presets = [\"test_unused_class\"]\npurpose = \"EXPERIMENT\"");
  write_file(scenario, with);
  const Run r = resolve_file(scenario);
  INFO(r.lines());
  REQUIRE(r.result.config);
  const auto& c = *r.result.config;
  REQUIRE(c.files.size() == 2);  // the scenario and the preset (10.1.2)
  CHECK(c.files[1].rel_path.find("test_unused_class.toml") != std::string::npos);
  // 10.2.5 removes the keys of an unused class after the inheritance expansion, which consumes inherit (a resolved
  // file omits it, 10.1.8 rule 5): weight is left of track_class.aircraft_w3, and alg.edf.aircraft_w3 has three keys.
  std::vector<std::string> paths;
  for (const cfg::Message& m : r.result.log.messages()) {
    CHECK(m.rule == "CFG_INACTIVE_KEY");
    CHECK(m.severity == "W-CFGINACTIVE");
    paths.push_back(m.path);
  }
  std::sort(paths.begin(), paths.end());
  CHECK(paths == std::vector<std::string>{"alg.edf.aircraft_w3.band_edges_m", "alg.edf.aircraft_w3.k",
                                          "alg.edf.aircraft_w3.period_us", "track_class.aircraft_w3.weight"});
  CHECK(c.find("track_class.aircraft_w3") == nullptr);
  CHECK(c.find("alg.edf.aircraft_w3") == nullptr);
  CHECK(c.classes == std::vector<std::string>{"aircraft"});
  CHECK(c.config_hash == base.result.config->config_hash);
}

TEST_CASE("a class that no file declares is left to S3 (SCN_TRACK_CLASS)", "[config][files]") {
  Case c;
  c.edit = [](std::string& s) { replace(s, "kind = \"AIRCRAFT-ARC\"", "kind = \"AIRCRAFT-ARC\"\ntrack_class = \"ghost\""); };
  const Run r = resolve(c);
  INFO(r.lines());
  REQUIRE(r.result.config);
  CHECK(r.result.config->classes.empty());
  CHECK(r.result.config->find("track_class") == nullptr);
  CHECK(r.count("CFG_INACTIVE_KEY") == 4);  // track_class.aircraft.dwells and the three keys of alg.edf.aircraft
}

TEST_CASE("a resolved file needs meta.generator; origin and derived only in resolved files", "[config][files]") {
  const Run first = resolve(Case{});
  REQUIRE(first.result.config);
  std::string text = config_text(*first.result.config);
  std::string no_gen = text;
  replace(no_gen, "generator = \"0.0.0-pilot\"\n", "");
  CHECK(resolve_bytes(no_gen).count("CFG_RANGE") == 1);
  Case user;
  user.edit = [](std::string& s) { s += "origin.kind = \"AIRCRAFT-ARC\"\n"; };
  CHECK(resolve(user).count("CFG_SECTION_NOT_ALLOWED") == 1);
}

TEST_CASE("quoted and dotted names in a target of a resolved file stay distinct", "[config][files]") {
  const Run first = resolve(Case{});
  REQUIRE(first.result.config);
  const std::string plain = config_text(*first.result.config);   // the last section holds the only target
  const std::string text = plain + "origin.\"a.b\" = 1\norigin.a.b = 2\n";
  const Run again = resolve_bytes(text);
  INFO(again.lines());
  REQUIRE(again.result.config);
  CHECK(again.result.config->config_hash == first.result.config->config_hash);   // origin.* is not hashed
  const std::string written = config_text(*again.result.config);
  CHECK(written.find("\norigin.\"a.b\" = 1\norigin.a.b = 2\n") != std::string::npos);
  CHECK(written.size() == text.size());
  const Run third = resolve_bytes(written);
  INFO(third.lines());
  REQUIRE(third.result.config);
  CHECK(config_text(*third.result.config) == written);
}

TEST_CASE("re-reading a FULL file keeps its [models] in U", "[config][files]") {
  Case c;
  c.scenario = "scn_blair_t1";
  const Run first = resolve(c);
  REQUIRE(first.result.config);
  std::string text = config_text(*first.result.config);
  expand_blair_target(text);
  const Run full = resolve_bytes(text, "scenario.resolved.toml");
  INFO(full.lines());
  CHECK(full.count("CFG_INACTIVE_KEY") == 0);
  REQUIRE(full.result.config);
  CHECK(full.result.config->variant_of("MDL-TGT-BLAIR6-v1") == "RECON-FIG");
  CHECK(full.result.config->resolution == cfg::Resolution::kFull);
  CHECK(target0(*full.result.config).find_path("origin.kind")->as_string() == "BLAIR-PRESET");
  // Naming the sole variant of an item that the run does not use changes nothing.
  std::string named = text;
  replace(named, "[models]\n", "[models]\nALG-MWMR-v1 = \"DOC\"\n");
  const Run same = resolve_bytes(named, "scenario.resolved.toml");
  INFO(same.lines());
  REQUIRE(same.result.config);
  CHECK(same.result.config->config_hash == full.result.config->config_hash);
  CHECK(same.result.config->used_items == full.result.config->used_items);
  // Without a dwell rule it has one length for all dwells, like a CONFIG file.
  std::string old = text;
  replace(old, "MDL-RAD-DWELL-v1 = \"BLAIR\"\n", "");
  const Run one = resolve_bytes(old, "scenario.resolved.toml");
  INFO(one.lines());
  CHECK(one.count("CFG_INACTIVE_KEY") == 0);
  REQUIRE(one.result.config);
  CHECK(one.result.config->variant_of("MDL-RAD-DWELL-v1") == "BLAIR");
  // A FULL file holds no target groups (10.1.8).
  std::string grouped = text + "\n[[target_group]]\nname = \"g\"\nkind = \"AIRCRAFT\"\ncount = 0\n";
  CHECK(resolve_bytes(grouped, "scenario.resolved.toml").count("CFG_SECTION_NOT_ALLOWED") == 1);
}

TEST_CASE("a policy change on a file with expanded targets drops what only the old policy used", "[config][files]") {
  // The static policy on the targets of a run of ALG-VKB-v1. The expected configuration is the static run on the same
  // targets from the start. used_if (when given) is the condition of MDL-RRM-DECOVH-v1, for models that a policy uses.
  struct Item {
    const char* used_if;
    bool dropped;  // MDL-RRM-DECOVH-v1 leaves the run with the policy
  };
  const std::vector<cfg::Assignment> fixed = {
      {"policy.plugins", TomlValue::array({TomlValue::string("ALG-EDF-v1")})},
      {"alg.edf.aircraft.band_edges_m", TomlValue::array({TomlValue::real(0.0)})},
      {"alg.edf.aircraft.period_us", TomlValue::array({TomlValue::integer(1000000)})},
      {"alg.edf.aircraft.k", TomlValue::array({TomlValue::integer(1)})}};
  const std::vector<std::string> fixed_set = {"policy.plugins=['ALG-EDF-v1']", "alg.edf.aircraft.band_edges_m=[0.0]",
                                              "alg.edf.aircraft.period_us=[1000000]", "alg.edf.aircraft.k=[1]"};
  for (const Item& item : {Item{nullptr, false}, Item{"plugin ALG-VKB-v1", true},
                           Item{"kind BLAIR-PRESET and plugin ALG-VKB-v1", true},
                           Item{"key target.preset = T1 and plugin ALG-VKB-v1", true},
                           Item{"kind BLAIR-PRESET or plugin ALG-VKB-v1", false}}) {
    INFO("used_if = " << (item.used_if != nullptr ? item.used_if : "as registered"));
    const reg::Registry items = fixture_registry([&](sim::serial::Value& files) {
      if (item.used_if != nullptr) {
        find_entry(files, "MDL-RRM-DECOVH-v1")->set("used_if", sim::serial::Value::string(item.used_if));
      }
    });
    // The FULL file of a run of SCN-BLAIR-T1 with these settings, and the hash of that run.
    std::string source;
    auto full_file = [&](const std::vector<std::string>& sets) {
      Case c;
      c.scenario = "scn_blair_t1";
      c.set_list = sets;
      c.registry = &items;
      const Run r = resolve(c);
      INFO(r.lines());
      REQUIRE(r.result.config);
      source = r.result.config->config_hash;
      std::string text = config_text(*r.result.config);
      expand_blair_target(text);
      replace(text, "resolved_from = \"\"", "resolved_from = \"" + source + "\"");
      return text;
    };
    const Run expected = resolve_bytes(full_file(fixed_set), "scenario.resolved.toml", {}, items);
    INFO(expected.lines());
    REQUIRE(expected.result.config);
    CHECK_FALSE(expected.result.config->exploratory.exploratory());

    const std::string adaptive = full_file({"policy.plugins=['ALG-VKB-v1']", "models.ALG-VKB-v1='ANALYTIC'",
                                            "alg.vkb.analytic.sigma_mps2=10.0", "alg.vkb.analytic.theta_s=60.0"});
    const Run second = resolve_bytes(adaptive, "scenario.resolved.toml", {}, items);
    INFO(second.lines());
    REQUIRE(second.result.config);
    CHECK(second.result.log.messages().empty());
    CHECK(second.result.config->variant_of("ALG-VKB-v1") == "ANALYTIC");
    CHECK(second.result.config->variant_of("MDL-RRM-DECOVH-v1") == "ZERO");
    CHECK(second.result.config->variant_of("MDL-TGT-BLAIR6-v1") == "RECON-FIG");

    std::vector<std::string> dropped = {"alg.vkb.analytic.sigma_mps2", "alg.vkb.analytic.theta_s", "alg.vkb.sn0_db",
                                        "alg.vkb.snr_control", "alg.vkb.t_max_us", "alg.vkb.t_min_us", "alg.vkb.v0",
                                        "alg.vkb.wcet_basis", "alg.vkb.wcet_source", "models.ALG-VKB-v1"};
    if (item.dropped) dropped.push_back("models.MDL-RRM-DECOVH-v1");
    const std::string second_config = config_text(*second.result.config);
    CHECK(second_config.find("resolution = \"CONFIG\"\nresolved_from = \"" + source + "\"") != std::string::npos);
    for (const auto& [name, text] : {std::pair<const char*, std::string>{"scenario.resolved.toml", adaptive},
                                     std::pair<const char*, std::string>{"config.resolved.toml", second_config}}) {
      for (const bool campaign : {false, true}) {
        cfg::ResolveOptions o;
        if (campaign) {
          o.campaign_cell = cfg::CampaignCell{0, fixed};
        } else {
          o.set_list = fixed_set;
        }
        const Run changed = resolve_bytes(text, name, o, items);
        INFO(name << (campaign ? ", campaign\n" : ", --set\n") << changed.lines());
        REQUIRE(changed.result.config);
        const cfg::ResolvedConfig& c = *changed.result.config;
        CHECK(c.used_items == expected.result.config->used_items);
        CHECK(c.config_hash == expected.result.config->config_hash);
        CHECK(c.variant_of("MDL-TGT-BLAIR6-v1") == "RECON-FIG");
        CHECK_FALSE(c.exploratory.exploratory());
        std::vector<std::string> paths;
        for (const cfg::Message& m : changed.result.log.messages()) {
          CHECK(m.rule == "CFG_INACTIVE_KEY");
          paths.push_back(m.path);
        }
        std::sort(paths.begin(), paths.end());
        CHECK(paths == dropped);
      }
    }
  }
}

TEST_CASE("a model for a target kind or a policy stays when the policy of an expanded file changes", "[config][files]") {
  // MDL-RRM-DECOVH-v1 with one term on the targets and one on the policy. The run has an arc target and ALG-VKB-v1, so
  // only the term on the policy holds. Its expanded file does not tell which of the two terms held.
  const reg::Registry items = fixture_registry([](sim::serial::Value& files) {
    find_entry(files, "MDL-RRM-DECOVH-v1")
        ->set("used_if", sim::serial::Value::string("kind BLAIR-PRESET or plugin ALG-VKB-v1"));
  });
  Case c;
  c.set_list = {"policy.plugins=['ALG-VKB-v1']", "models.ALG-VKB-v1='ANALYTIC'", "alg.vkb.analytic.sigma_mps2=10.0",
                "alg.vkb.analytic.theta_s=60.0"};
  c.registry = &items;
  const Run first = resolve(c);
  INFO(first.lines());
  REQUIRE(first.result.config);
  REQUIRE(first.result.config->variant_of("MDL-RRM-DECOVH-v1") == "ZERO");
  const std::string before = config_text(*first.result.config);
  std::string after = before;
  replace(after, "resolution = \"CONFIG\"", "resolution = \"FULL\"");
  replace(after, "resolved_from = \"\"", "resolved_from = \"" + first.result.config->config_hash + "\"");
  cfg::ResolveOptions edf;
  edf.set_list = {"policy.plugins=['ALG-EDF-v1']", "alg.edf.aircraft.band_edges_m=[0.0]",
                  "alg.edf.aircraft.period_us=[1000000]", "alg.edf.aircraft.k=[2]"};
  const auto used = [&](const std::string& text, const char* name) {
    const Run changed = resolve_bytes(text, name, edf, items);
    INFO(changed.lines());
    REQUIRE(changed.result.config);
    const auto& ids = changed.result.config->used_items;
    CHECK(std::find(ids.begin(), ids.end(), "ALG-VKB-v1") == ids.end());
    return std::find(ids.begin(), ids.end(), "MDL-RRM-DECOVH-v1") != ids.end();
  };
  CHECK_FALSE(used(before, "config.resolved.toml"));
  CHECK(used(after, "scenario.resolved.toml"));
}

TEST_CASE("unsaved bytes report <unsaved> positions (CH10 10.1.5)", "[config][files]") {
  MemoryFiles files;
  std::string bytes = read_text(scenario_path("scn_arc_single"));
  replace(bytes, "dwells = 2 ", "dwells = 2.5 ");
  cfg::ResolveOptions o;
  o.deploy_root = repo_root();
  o.plugins = test_plugins();
  const auto res = cfg::resolve_config({scenario_path("scn_arc_single"), bytes}, o, schema(), registry(), files);
  REQUIRE(res.log.messages().size() == 1);
  CHECK(res.log.messages()[0].source.text() == "<unsaved>:20:1");
}
