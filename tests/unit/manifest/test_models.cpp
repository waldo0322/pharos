// SPDX-License-Identifier: MIT
// tests/unit/manifest/test_models.cpp: models[] and plugins[] assembly (CH12 12.7.2) from the embedded registry and a
// resolved SCN-BLAIR-T1 configuration (class, experimental and validation values, reference_changed), applicable
// PRMs (TV-DOC-116), the registry constants, validation[] records, the flags taken from the
// resolved configuration and the resolved-configuration group; the whole manifest of that run passes the schema.
#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/plugin_api.hpp>

#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/registry/embedded.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/toml_tree.hpp"
#include "log/manifest.hpp"
#include "log/manifest_models.hpp"
#include "manifest_test_util.hpp"

namespace {

using sim::serial::Value;
namespace lg = sim::log;
namespace cfg = sim::core::config;
namespace reg = sim::core::registry;

std::unique_ptr<sim::plugin::IPlugin> no_object() { return nullptr; }
sim::plugin::MayChangeMask nothing(const sim::plugin::ParamSet&) { return 0; }
const sim::plugin::detail::Registration kEdf{"ALG-EDF-v1", {SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR}, &no_object,
                                             &nothing, &sim::plugin::detail::validate_none};
const sim::plugin::detail::Registration* const kTable[] = {&kEdf};

const cfg::Schema& schema() {
  static const cfg::Schema s = [] {
    std::string err;
    std::optional<cfg::Schema> x = cfg::Schema::load_embedded(&err);
    if (!x) throw std::runtime_error(err);
    return std::move(*x);
  }();
  return s;
}

const reg::Registry& registry() {
  static const reg::Registry r = [] {
    reg::LoadError err;
    std::optional<reg::Registry> x = reg::load_embedded_registry(&err);
    if (!x) throw std::runtime_error(err.message);
    return std::move(*x);
  }();
  return r;
}

cfg::ResolveResult resolve_blair_t1() {
  const mt::fs::path root(PILOT_REPO_ROOT_U8);
  cfg::ResolveOptions o;
  o.deploy_root = root;
  o.plugins = kTable;
  o.run_index = 7;
  const cfg::DiskFileSource disk;
  return cfg::resolve_config(cfg::ScenarioInput{root / "scenarios" / "scn_blair_t1.toml", std::nullopt}, o, schema(),
                             registry(), disk);
}

}  // namespace

TEST_CASE("models[]: one element per item of U from the registry and the resolved configuration", "[manifest][models]") {
  const cfg::ResolveResult res = resolve_blair_t1();
  std::string lines;
  for (const cfg::Message& m : res.log.messages()) lines += m.line() + "\n";
  INFO(lines);
  REQUIRE(res.config.has_value());
  const cfg::ResolvedConfig& rc = *res.config;
  const lg::ResolvedInputs g = lg::resolved_inputs(rc, schema(), registry(), "1.0.0");

  REQUIRE(g.models.size() == rc.used_items.size());
  for (std::size_t i = 0; i < g.models.size(); ++i) {
    const lg::ModelRecord& m = g.models[i];
    INFO(m.id);
    CHECK(m.id == rc.used_items[i]);   // ID byte order
    CHECK(m.variant == rc.variant_of(m.id));
    const reg::Entry* e = registry().find(m.id);
    REQUIRE(e != nullptr);
    CHECK(m.title == e->title);
    CHECK(m.version == e->version);
    CHECK(m.deviations_run.empty());   // the registry has no deviations.toml yet
    for (const std::string& k : m.card_params) CHECK(m.params.find(k) != nullptr);
    for (const std::string& k : m.params_changed) CHECK(m.params.find(k) != nullptr);
    CHECK(std::is_sorted(m.card_params.begin(), m.card_params.end()));
    // models[].class is the registry class of the run variant (CH12 12.7.2); the value lists are sorted "<key>=<VALUE>"
    // strings of keys in params, and reference_changed is part of params_changed.
    const reg::Variant* v = e->find_variant(m.variant);
    CHECK(m.cls == reg::class_name(v != nullptr ? v->cls : reg::VariantClass::kStandard));
    for (const std::vector<std::string>* list : {&m.experimental_values, &m.validation_values}) {
      CHECK(std::is_sorted(list->begin(), list->end()));
      for (const std::string& x : *list) {
        const std::size_t eq = x.find('=');
        REQUIRE(eq != std::string::npos);
        CHECK(m.params.find(x.substr(0, eq)) != nullptr);
      }
    }
    for (const std::string& k : m.reference_changed) {
      CHECK(std::find(m.params_changed.begin(), m.params_changed.end(), k) != m.params_changed.end());
    }
  }
  // ALG-EDF-v1: the class keys of the run's classes (std_control: T = 1 s, k = 1); the band rule is an internal
  // constant and no key (CH09).
  const auto edf = std::find_if(g.models.begin(), g.models.end(), [](const auto& m) { return m.id == "ALG-EDF-v1"; });
  REQUIRE(edf != g.models.end());
  CHECK(edf->variant == "STATIC");
  CHECK(edf->cls == "STANDARD");
  REQUIRE_FALSE(rc.classes.empty());
  CHECK(edf->params.find("alg.edf." + rc.classes[0] + ".period_us") != nullptr);
  // MDL-RAD-LOOKCOMB-v1 runs BLAIR-OR, set by the blair96_radar preset (not the registry default); the validation
  // presets select three validation variants.
  const auto comb =
      std::find_if(g.models.begin(), g.models.end(), [](const auto& m) { return m.id == "MDL-RAD-LOOKCOMB-v1"; });
  REQUIRE(comb != g.models.end());
  CHECK(comb->variant == "BLAIR-OR");
  CHECK(comb->cls == "VALIDATION");
  const auto mono =
      std::find_if(g.models.begin(), g.models.end(), [](const auto& m) { return m.id == "MDL-RAD-MONOPULSE-v1"; });
  REQUIRE(mono != g.models.end());
  CHECK(mono->variant == "BLAIR-CAL");
  CHECK(std::find(mono->adr.begin(), mono->adr.end(), "ADR-9029") != mono->adr.end());
  for (const char* id : {"MDL-GEO-EARTH-v1", "MDL-GEO-LOS-v1"}) {
    INFO(id);
    const auto geo = std::find_if(g.models.begin(), g.models.end(), [&](const auto& m) { return m.id == id; });
    REQUIRE(geo != g.models.end());
    CHECK(geo->cls == "VALIDATION");
  }

  // The resolved group: config.hash is the JCS hash of config.resolved; h_res differs from it; H_cfg as resolved.
  CHECK(g.hash == sim::serial::jcs_sha256_hex(g.config));
  CHECK(g.hash_cell == rc.config_hash);
  CHECK(g.hash_result_keys != g.hash);
  CHECK(g.t_end_us == 165'000'000);
  CHECK(g.tracker_modes == lg::tracker_modes_of(rc.variant_of("MDL-TRK-IMM-v1")));
  CHECK_FALSE(g.tracker_modes.empty());

  // h_res is the same at another log level and differs for another seed (REQ-LOG-020).
  cfg::ResolveOptions o;
  const mt::fs::path root(PILOT_REPO_ROOT_U8);
  o.deploy_root = root;
  o.plugins = kTable;
  o.run_index = 7;
  o.set_list = {"logging.level=\"L3\""};
  const cfg::DiskFileSource disk;
  const cfg::ResolveResult l3 = cfg::resolve_config(
      cfg::ScenarioInput{root / "scenarios" / "scn_blair_t1.toml", std::nullopt}, o, schema(), registry(), disk);
  REQUIRE(l3.config.has_value());
  const lg::ResolvedInputs g3 = lg::resolved_inputs(*l3.config, schema(), registry(), "1.0.0");
  CHECK(g3.hash != g.hash);
  CHECK(g3.hash_result_keys == g.hash_result_keys);
  CHECK(g3.hash_cell == g.hash_cell);

  // The whole manifest of the run passes the schema.
  mt::Tv006Request t;
  t.inputs->resolved = g;
  lg::set_config_flags(t.inputs->flags, rc);
  t.inputs->validation = lg::validation_records(res.log.messages());
  t.inputs->registry = lg::embedded_registry_info(registry());
  const lg::ManifestResult r = lg::write_manifest(t.request(), mt::manifest_schema());
  INFO(r.bytes.substr(0, 2000));
  CHECK(r.schema_ok);
  const Value m = mt::parse(r.bytes);
  CHECK(m.find("models")->as_array().size() == rc.used_items.size());
  CHECK(m.find("registry")->find("hash")->as_string() == reg::embedded::registry_hash_hex());
  CHECK(m.find("registry")->find("n_entries")->as_int() ==
        static_cast<std::int64_t>(reg::embedded::registry_entry_count()));
  // Algorithm 12.3: the validation variants give no reason in this scenario of meta.purpose VALIDATION, and
  // VALIDATION_VARIANT in a scenario of another purpose.
  const auto has_validation = [](const Value& x) {
    const std::vector<std::string> reasons = lg::exploratory_reasons(x);
    return std::find(reasons.begin(), reasons.end(), "VALIDATION_VARIANT") != reasons.end();
  };
  CHECK_FALSE(has_validation(m));
  Value other = m;
  Value* meta = other.find("config")->find("resolved")->find("meta");
  REQUIRE(meta != nullptr);
  meta->set("purpose", Value::string("EXPERIMENT"));
  CHECK(has_validation(other));
}

TEST_CASE("models[]: the published standard alternative BLAIR-SIGNAL selected by models.MDL-RAD-MONOPULSE-v1",
          "[manifest][models]") {
  cfg::ResolveOptions o;
  const mt::fs::path root(PILOT_REPO_ROOT_U8);
  o.deploy_root = root;
  o.plugins = kTable;
  o.run_index = 7;
  o.set_list = {"models.MDL-RAD-MONOPULSE-v1=\"BLAIR-SIGNAL\""};
  const cfg::DiskFileSource disk;
  const cfg::ResolveResult res = cfg::resolve_config(
      cfg::ScenarioInput{root / "scenarios" / "scn_blair_t1.toml", std::nullopt}, o, schema(), registry(), disk);
  std::string lines;
  for (const cfg::Message& m : res.log.messages()) lines += m.line() + "\n";
  INFO(lines);
  REQUIRE(res.config.has_value());
  const cfg::ResolvedConfig& rc = *res.config;
  CHECK(rc.variant_of("MDL-RAD-MONOPULSE-v1") == "BLAIR-SIGNAL");
  const lg::ResolvedInputs g = lg::resolved_inputs(rc, schema(), registry(), "1.0.0");
  const auto mono =
      std::find_if(g.models.begin(), g.models.end(), [](const auto& m) { return m.id == "MDL-RAD-MONOPULSE-v1"; });
  REQUIRE(mono != g.models.end());
  CHECK(mono->variant == "BLAIR-SIGNAL");
  CHECK(mono->cls == "STANDARD");
  // The standard selection adds no exploratory reason (Algorithm 12.3).
  mt::Tv006Request t;
  t.inputs->resolved = g;
  lg::set_config_flags(t.inputs->flags, rc);
  t.inputs->validation = lg::validation_records(res.log.messages());
  t.inputs->registry = lg::embedded_registry_info(registry());
  const lg::ManifestResult r = lg::write_manifest(t.request(), mt::manifest_schema());
  CHECK(r.schema_ok);
  const Value m = mt::parse(r.bytes);
  bool found = false;
  for (const Value& e : m.find("models")->as_array()) {
    if (e.find("id")->as_string() != "MDL-RAD-MONOPULSE-v1") continue;
    found = true;
    CHECK(e.find("variant")->as_string() == "BLAIR-SIGNAL");
    CHECK(e.find("class")->as_string() == "STANDARD");
  }
  CHECK(found);
  const std::vector<std::string> reasons = lg::exploratory_reasons(m);
  CHECK(std::find(reasons.begin(), reasons.end(), "EXPERIMENTAL_VARIANT") == reasons.end());
}

TEST_CASE("flags from the resolved configuration: key paths of the experimental and reference marks (CH12 12.7.1)",
          "[manifest][models]") {
  CHECK(lg::key_path_of("oracle.enabled") == "oracle.enabled");
  CHECK(lg::key_path_of("target[r1].kind=AIRCRAFT-RANDOM") == "target.kind=AIRCRAFT-RANDOM");
  CHECK(lg::key_path_of("target_group[g1].rcs_set_m2") == "target_group.rcs_set_m2");
  CHECK(lg::key_path_of("target[3].cue.range_m") == "target.cue.range_m");
  CHECK(lg::key_path_of("radar.mode=A[1]") == "radar.mode=A[1]");   // the value after '=' is copied as it is
  CHECK(lg::key_path_of("SCN_BLAIRGEO") == "SCN_BLAIRGEO");

  const cfg::ResolveResult res = resolve_blair_t1();
  REQUIRE(res.config.has_value());
  cfg::ResolvedConfig rc = *res.config;
  rc.exploratory = {};
  lg::Flags f;
  f.experimental_marks = {"stale"};
  f.reference_marks = {"stale"};
  lg::set_config_flags(f, rc);
  CHECK_FALSE(f.oracle);
  CHECK_FALSE(f.plugin_lenient);
  CHECK(f.experimental_marks.empty());
  CHECK(f.reference_marks.empty());

  // Repeated element fields give one mark. Registry parameters stay in models[].reference_changed.
  rc.exploratory.experimental_marks = {"SCN_BLAIRGEO", "target[r1].kind=AIRCRAFT-RANDOM",
                                       "target[r2].kind=AIRCRAFT-RANDOM"};
  rc.exploratory.causes = {{cfg::ExploratoryReason::kExperimentalVariant, "target[r1].kind=AIRCRAFT-RANDOM"},
                           {cfg::ExploratoryReason::kReferenceChanged, "radar.omega0_db"},
                           {cfg::ExploratoryReason::kReferenceChanged, "target_group[g2].rcs_set_m2"},
                           {cfg::ExploratoryReason::kReferenceChanged, "target_group[g1].rcs_set_m2"},
                           {cfg::ExploratoryReason::kValidationVariant, "target[r1].rcs=BLAIR"}};
  lg::set_config_flags(f, rc);
  CHECK(f.experimental_marks == std::vector<std::string>{"SCN_BLAIRGEO", "target.kind=AIRCRAFT-RANDOM"});
  CHECK(f.reference_marks == std::vector<std::string>{"target_group.rcs_set_m2"});
}

TEST_CASE("class and scenario reference values reach the manifest", "[manifest][models]") {
  const mt::fs::path root(PILOT_REPO_ROOT_U8);
  const auto check = [&](std::vector<std::string> sets, const std::string& key, const std::string& reason) {
    CAPTURE(key, reason);
    cfg::ResolveOptions o;
    o.deploy_root = root;
    o.plugins = kTable;
    o.set_list = std::move(sets);
    const cfg::ResolveResult res = cfg::resolve_config({root / "scenarios" / "scn_arc_single.toml", std::nullopt},
                                                       o, schema(), registry(), cfg::DiskFileSource());
    std::string lines;
    for (const cfg::Message& m : res.log.messages()) lines += m.line() + "\n";
    INFO(lines);
    REQUIRE(res.config);
    const auto& rc = *res.config;
    mt::Tv006Request t;
    t.inputs->resolved = lg::resolved_inputs(rc, schema(), registry(), "1.0.0");
    lg::set_config_flags(t.inputs->flags, rc);
    t.inputs->validation = lg::validation_records(res.log.messages());
    t.inputs->registry = lg::embedded_registry_info(registry());
    const auto written = lg::write_manifest(t.request(), mt::manifest_schema());
    REQUIRE(written.schema_ok);
    const Value m = mt::parse(written.bytes);
    const auto reasons = lg::exploratory_reasons(m);
    CHECK(m.find("flags")->find("exploratory")->as_bool() == !reason.empty());
    if (reason.empty()) CHECK(reasons.empty());
    else CHECK(reasons == std::vector<std::string>{reason});
    const auto contains = [&](const Value& record, const char* field) {
      for (const Value& x : record.find(field)->as_array())
        if (x.as_string() == key) return true;
      return false;
    };
    if (key.starts_with("scenario.")) {
      CHECK(contains(*m.find("flags"), reason == "REFERENCE_CHANGED" ? "reference_marks" : "experimental_marks"));
    } else {
      bool found = false;
      for (const Value& model : m.find("models")->as_array()) {
        if (model.find("params")->find(key) == nullptr) continue;
        found = true;
        CHECK(contains(model, "params_changed") == !reason.empty());
        CHECK(contains(model, "reference_changed") == !reason.empty());
      }
      CHECK(found);
      CHECK_FALSE(contains(*m.find("flags"), "reference_marks"));
    }
  };
  const std::string key = "track_class.fast.a_lat_max_mps2";
  std::vector<std::string> settings = {"target[t1].track_class=\"fast\"", "alg.edf.fast.band_edges_m=[0.0]",
                                        "alg.edf.fast.period_us=[1000000]", "alg.edf.fast.k=[2]", "track_class.fast.dwells=2",
                                        "track_class.fast.inherit=\"aircraft\"", key + "=50.0"};
  check(settings, key, "REFERENCE_CHANGED");
  settings.pop_back();
  settings.pop_back();
  settings.insert(settings.end(), {"track_class.fast.v_min_mps=251.0", "track_class.fast.v_max_mps=457.0",
                                   "track_class.fast.a_lon_max_mps2=19.6133", "track_class.fast.cv_sigma_frac=0.02",
                                   "track_class.fast.man_sigma_frac=0.5", "track_class.fast.omega_tau_s=2.0", key + "=50.0"});
  check(settings, key, "REFERENCE_CHANGED");
  settings.back() = key + "=68.64655";
  check(settings, key, "");
  check({"scenario.min_elev_deg=1.0"}, "scenario.min_elev_deg", "REFERENCE_CHANGED");
  check({"scenario.minsep.range_bins=3"}, "scenario.minsep.range_bins", "REFERENCE_CHANGED");
  check({"scenario.minsep.mode=\"OFF\""}, "scenario.minsep.mode=OFF", "EXPERIMENTAL_VARIANT");
}

TEST_CASE("Applicable PRMs: variant, key in / not_in, inactive keys, document-level PRMs", "[manifest][models]") {
  // The TV-LOG-006 sample's PRM records give its deviations_run lists.
  const Value d = mt::tv006_deviations();
  const std::vector<std::pair<std::string, std::string>> used = {{"MDL-RAD-LINK-v1", "PUBLISHED"},
                                                                 {"MDL-RAD-LOOKCOMB-v1", "BLAIR-OR"},
                                                                 {"MDL-RRM-PFA-v1", "DECLARED"},
                                                                 {"ALG-EDF-v1", "STATIC"}};
  const auto run = lg::run_prm(d, used, Value::object());
  REQUIRE(run.size() == 3);
  CHECK(run[0] == std::pair<std::string, std::vector<std::string>>{"MDL-RAD-LINK-v1", {"PRM-601", "PRM-602"}});
  CHECK(run[1] == std::pair<std::string, std::vector<std::string>>{"MDL-RAD-LOOKCOMB-v1", {"PRM-516"}});
  CHECK(run[2] == std::pair<std::string, std::vector<std::string>>{"MDL-RRM-PFA-v1", {"PRM-619"}});
  CHECK(lg::document_prms(d) == std::vector<std::string>{"PRM-001", "PRM-013"});
  // NCI selects PRM-622.
  const auto nci = lg::run_prm(d, std::vector<std::pair<std::string, std::string>>{{"MDL-RAD-LOOKCOMB-v1", "NCI"}},
                               Value::object());
  REQUIRE(nci.size() == 1);
  CHECK(nci[0].second == std::vector<std::string>{"PRM-516", "PRM-622"});

  // key conditions: PRM-606 style (models.<id> in [...]) and a parameter key with not_in.
  Value doc = mt::parse(R"({"prm": [
    {"id": "PRM-606", "status": "ACTIVE", "models": ["MDL-RRM-TIMELINE-v1"],
     "applies_when": [{"model": "MDL-RRM-TIMELINE-v1", "key": "models.MDL-RAD-DWELLTIMING-v1", "in": ["SEQUENTIAL"]}]},
    {"id": "PRM-700", "status": "ACTIVE", "models": ["MDL-RRM-TIMELINE-v1"],
     "applies_when": [{"model": "MDL-RRM-TIMELINE-v1", "key": "radar.max_dwells_per_look", "not_in": ["6"]}]},
    {"id": "PRM-701", "status": "WITHDRAWN", "models": ["MDL-RRM-TIMELINE-v1"]},
    {"id": "PRM-002", "status": "ACTIVE", "models": []}]})");
  const std::vector<std::pair<std::string, std::string>> u = {{"MDL-RRM-TIMELINE-v1", "PLANNED"}};
  Value c = mt::parse(R"({"models": {"MDL-RAD-DWELLTIMING-v1": "SEQUENTIAL"}, "radar": {"max_dwells_per_look": "4"}})");
  auto a = lg::run_prm(doc, u, c);
  REQUIRE(a.size() == 1);
  CHECK(a[0].second == std::vector<std::string>{"PRM-606", "PRM-700"});
  c.find("radar")->set("max_dwells_per_look", Value::string("6"));
  c.find("models")->set("MDL-RAD-DWELLTIMING-v1", Value::string("PARALLEL"));
  CHECK(lg::run_prm(doc, u, c).empty());
  // A key C does not hold never holds.
  CHECK(lg::run_prm(doc, u, Value::object()).empty());
  CHECK(lg::document_prms(doc) == std::vector<std::string>{"PRM-002"});
}

TEST_CASE("TV-DOC-116: applicable PRMs for runs A and B", "[manifest][TV-DOC-116]") {
  // Read the PRM records through J as the registry reads registry/deviations.toml.
  // The integer in not_in = [0] becomes the string "0", like the configuration value.
  const auto j_of_toml = [](std::string_view text) {
    sim::serial::TomlParseResult r = sim::serial::parse_toml(text);
    REQUIRE(r.ok());
    return sim::serial::to_json(r.root);
  };
  const Value d = j_of_toml(R"toml(
[meta]
format_version = "1.0"
kind = "DEVIATIONS"

[[prm]]
id = "PRM-802"
status = "ACTIVE"
models = ["MDL-RRM-TIMELINE-v1"]
  [[prm.applies_when]]
  model = "MDL-RRM-TIMELINE-v1"
  key = "radar.beam_switch_us"
  not_in = [0]

[[prm]]
id = "PRM-603"
status = "ACTIVE"
models = ["MDL-RAD-WAVEFORM-v1"]

[[prm]]
id = "PRM-606"
status = "ACTIVE"
models = ["MDL-RAD-DWELLTIMING-v1", "MDL-RRM-TIMELINE-v1"]
  [[prm.applies_when]]
  model = "MDL-RAD-DWELLTIMING-v1"
  variant = ["SEQUENTIAL"]
  [[prm.applies_when]]
  model = "MDL-RRM-TIMELINE-v1"
  key = "models.MDL-RAD-DWELLTIMING-v1"
  in = ["SEQUENTIAL"]

[[prm]]
id = "PRM-609"
status = "ACTIVE"
models = ["MDL-RAD-PATTERN-v1"]
  [[prm.applies_when]]
  model = "MDL-RAD-PATTERN-v1"
  variant = ["BLAIR-PI"]

[[prm]]
id = "PRM-611"
status = "ACTIVE"
models = ["MDL-RAD-PATTERN-v1", "MDL-EVL-LOST-v1"]
  [[prm.applies_when]]
  model = "MDL-RAD-PATTERN-v1"
  [[prm.applies_when]]
  model = "MDL-EVL-LOST-v1"
  key = "evaluation.lost.bw_source"
  in = ["MODEL"]

[[prm]]
id = "PRM-622"
status = "ACTIVE"
models = ["MDL-RAD-LOOKCOMB-v1"]
  [[prm.applies_when]]
  model = "MDL-RAD-LOOKCOMB-v1"
  variant = ["NCI"]

[[prm]]
id = "PRM-623"
status = "MERGED"
merged_into = "PRM-516"
models = ["MDL-RAD-LOOKCOMB-v1"]

[[prm]]
id = "PRM-001"
status = "ACTIVE"
models = []
)toml");
  // The vector compares the list of each item and its order, not the order of the items.
  using PrmMap = std::map<std::string, std::vector<std::string>>;
  const auto as_map = [](const std::vector<std::pair<std::string, std::vector<std::string>>>& v) {
    return PrmMap(v.begin(), v.end());
  };

  // Run A.
  const std::vector<std::pair<std::string, std::string>> used_a = {
      {"MDL-RAD-WAVEFORM-v1", "BLAIR8"},        {"MDL-RAD-DWELL-v1", "BLAIR"},
      {"MDL-RAD-DWELLTIMING-v1", "SEQUENTIAL"}, {"MDL-RAD-PATTERN-v1", "BLAIR-PI"},
      {"MDL-RAD-LOOKCOMB-v1", "NCI"},           {"MDL-EVL-LOST-v1", "AXIS"},
      {"MDL-RRM-TIMELINE-v1", "WORK-CONSERVING"}};
  const Value c_a = j_of_toml(R"toml(
[radar]
max_dwells_per_look = 5
beam_switch_us = 0
[evaluation.lost]
bw_source = "MODEL"
[models]
"MDL-RAD-WAVEFORM-v1" = "BLAIR8"
"MDL-RAD-DWELL-v1" = "BLAIR"
"MDL-RAD-DWELLTIMING-v1" = "SEQUENTIAL"
"MDL-RAD-PATTERN-v1" = "BLAIR-PI"
"MDL-RAD-LOOKCOMB-v1" = "NCI"
"MDL-EVL-LOST-v1" = "AXIS"
"MDL-RRM-TIMELINE-v1" = "WORK-CONSERVING"
)toml");
  CHECK(as_map(lg::run_prm(d, used_a, c_a)) == PrmMap{{"MDL-EVL-LOST-v1", {"PRM-611"}},
                                                      {"MDL-RAD-DWELLTIMING-v1", {"PRM-606"}},
                                                      {"MDL-RAD-LOOKCOMB-v1", {"PRM-622"}},
                                                      {"MDL-RAD-PATTERN-v1", {"PRM-609", "PRM-611"}},
                                                      {"MDL-RAD-WAVEFORM-v1", {"PRM-603"}},
                                                      {"MDL-RRM-TIMELINE-v1", {"PRM-606"}}});

  // Run B: run A without MDL-RAD-DWELLTIMING-v1 (a test input), MDL-RAD-LOOKCOMB-v1:BLAIR-OR, two settings changed.
  // The MDL-RRM-TIMELINE-v1 condition on models.MDL-RAD-DWELLTIMING-v1 fails because C has no such key.
  std::vector<std::pair<std::string, std::string>> used_b = used_a;
  used_b.erase(used_b.begin() + 2);
  used_b[3].second = "BLAIR-OR";
  const Value c_b = j_of_toml(R"toml(
[radar]
max_dwells_per_look = 5
beam_switch_us = 500
[evaluation.lost]
bw_source = "TEXT"
[models]
"MDL-RAD-WAVEFORM-v1" = "BLAIR8"
"MDL-RAD-DWELL-v1" = "BLAIR"
"MDL-RAD-PATTERN-v1" = "BLAIR-PI"
"MDL-RAD-LOOKCOMB-v1" = "BLAIR-OR"
"MDL-EVL-LOST-v1" = "AXIS"
"MDL-RRM-TIMELINE-v1" = "WORK-CONSERVING"
)toml");
  REQUIRE(used_b[3].first == "MDL-RAD-LOOKCOMB-v1");
  CHECK(as_map(lg::run_prm(d, used_b, c_b)) == PrmMap{{"MDL-RAD-PATTERN-v1", {"PRM-609", "PRM-611"}},
                                                      {"MDL-RAD-WAVEFORM-v1", {"PRM-603"}},
                                                      {"MDL-RRM-TIMELINE-v1", {"PRM-802"}}});
  // The document-level premise (registry.deviations_doc).
  CHECK(lg::document_prms(d) == std::vector<std::string>{"PRM-001"});
}

TEST_CASE("plugins[], validation[] and tracker modes", "[manifest][models]") {
  const sim::plugin::DecisionKindDecl kinds[] = {{"PICK", 50}};
  const sim::plugin::CounterDecl counters[] = {{"n_pick", true}, {"load", false}};
  sim::plugin::PluginMeta meta{};
  meta.alg_id = "ALG-WMDD-v1";
  meta.variant = "STANDARD";
  meta.short_name = "WMDD";
  meta.layers = static_cast<sim::plugin::LayerMask>(sim::plugin::Layer::L2);
  meta.api_required = {1, 1};
  meta.l2_mode = sim::plugin::L2Mode::SELECT;
  meta.requires_may_change = static_cast<sim::plugin::MayChangeMask>(sim::plugin::MayChange::K) |
                             static_cast<sim::plugin::MayChangeMask>(sim::plugin::MayChange::REJECT);
  meta.decision_kinds = kinds;
  meta.counters = counters;
  meta.uses_rng = true;
  const lg::PluginRecord p = lg::plugin_record(1, meta, {}, {});
  CHECK(p.layers == std::vector<std::string>{"L2"});
  CHECK(p.l2_mode == std::optional<std::string>("SELECT"));
  CHECK(p.requires_may_change == std::vector<std::string>{"K", "REJECT"});
  CHECK(p.api_required == "1.1");
  REQUIRE(p.decision_kinds.size() == 1);
  CHECK(p.decision_kinds[0].source == "DESIGN");   // CH08 8.13.2 default
  CHECK(p.decision_kinds[0].basis.empty());
  CHECK(p.counters.size() == 2);
  CHECK_FALSE(p.admission_release_rule.has_value());

  cfg::ValidationLog log;
  log.warning(cfg::Stage::kS2, "CFG_LAMBDA", cfg::Source::registry(), "track_mgmt.exist.lambda_per_s", "0.01",
              "false deletion bound 0.15 over 300 s");
  const auto v = lg::validation_records(log.messages());
  REQUIRE(v.size() == 1);
  CHECK(v[0].severity == "WARNING");
  CHECK(v[0].rule == "CFG_LAMBDA");
  CHECK(v[0].key == std::optional<std::string>("track_mgmt.exist.lambda_per_s"));
  CHECK(v[0].message == log.messages()[0].line());
  CHECK(v[0].code == log.messages()[0].severity);

  CHECK(lg::tracker_modes_of("CV-CT-CA") == std::vector<std::string>{"CV", "CT", "CA"});
  CHECK(lg::tracker_modes_of("CV") == std::vector<std::string>{"CV"});
}
