// SPDX-License-Identifier: MIT
// tests/unit/registry/test_embedded.cpp: the embedded registry of this build (generated/registry_blob.cpp) and
// schemas (generated/schema_blob.cpp), its lookups, the class values, conditions and staging rules of CH02 2.8, the
// classes and layers of CH00 0.6.3 and 0.7, and the binding and registration self-checks of CH02 2.8.3 and 2.7a.2.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "core/hash/sha256.hpp"
#include "core/registry/bindings.hpp"
#include "core/registry/cond.hpp"
#include "core/registry/embedded.hpp"
#include "core/registry/ids.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/toml_tree.hpp"

namespace reg = sim::core::registry;

namespace {

// Built-in entries only, without ALG-EXT- (CH00 0.6.3).
bool built_in(const reg::Entry& e) { return !reg::is_extension_id(e.id); }

const reg::Registry& registry() {
  static const reg::Registry r = [] {
    reg::LoadError err;
    auto x = reg::load_embedded_registry(&err);
    INFO(err.path << ": " << err.message);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return r;
}

std::string bytes_text(std::span<const std::uint8_t> b) { return std::string(reinterpret_cast<const char*>(b.data()), b.size()); }

// The embedded config schema (CH10 10.1.7) as a TOML tree.
sim::serial::TomlValue config_schema() {
  for (const auto& f : reg::embedded::schema_files()) {
    if (f.path == "schemas/config.schema.toml") {
      auto parsed = sim::serial::parse_toml(bytes_text(f.bytes));
      REQUIRE(parsed.ok());
      return std::move(parsed.root);
    }
  }
  FAIL("no embedded schemas/config.schema.toml");
  return {};
}

const sim::serial::TomlValue* element(const sim::serial::TomlValue& schema, std::string_view path) {
  for (const sim::serial::TomlValue& el : schema.find("element")->as_array()) {
    if (el.find("path")->as_string() == path) return &el;
  }
  return nullptr;
}

// One explicit [[target]] element under element evaluation (CH10 10.1.6a): an unprefixed path is the element's own
// field; every item runs its registry default.
class TargetElement final : public reg::CondContext {
 public:
  explicit TargetElement(std::string_view kind) : kind_(kind) {}

  std::string_view variant_of(std::string_view item_id) const override {
    const reg::Entry* e = registry().find(item_id);
    return e ? std::string_view(e->default_variant) : std::string_view();
  }
  bool plugin_listed(std::string_view) const override { return false; }
  bool has_aircraft() const override { return true; }
  bool has_kind(std::string_view k) const override { return k == kind_; }
  bool has_group() const override { return false; }
  bool key_equals(std::string_view path, std::string_view value) const override {
    return path == "kind" && value == kind_;
  }
  bool declared(std::string_view) const override { return false; }
  std::int64_t explicit_count() const override { return 1; }

 private:
  std::string_view kind_;
};

}  // namespace

TEST_CASE("the embedded registry loads, matches H_reg and holds every built-in entry",
          "[registry][embedded]") {
  const reg::Registry& r = registry();
  CHECK(r.hash_hex() == reg::embedded::registry_hash_hex());
  CHECK(r.hash_hex().size() == 64);
  CHECK(std::count_if(r.entries().begin(), r.entries().end(), built_in) == 93);
  CHECK(reg::embedded::registry_entry_count() == r.entries().size());
  int active = 0, deferred = 0, deprecated = 0;
  for (const reg::Entry& e : r.entries()) {
    if (!built_in(e)) continue;
    switch (e.status) {
      case reg::Status::kActive: ++active; break;
      case reg::Status::kDeferred: ++deferred; break;
      case reg::Status::kDeprecated: ++deprecated; break;
    }
  }
  // Built-in entries only, without ALG-EXT- (CH00 0.6.3).
  CHECK(active == 91);
  CHECK(deferred == 2);
  CHECK(deprecated == 0);
  CHECK(std::is_sorted(r.entries().begin(), r.entries().end(),
                       [](const reg::Entry& a, const reg::Entry& b) { return a.id < b.id; }));
  // the planned items: not selectable, without used_if
  for (std::string_view id : {"ALG-QRAM-v1", "INF-PERF-v1"}) {
    INFO(id);
    REQUIRE(r.find(id) != nullptr);
    CHECK(r.find(id)->status == reg::Status::kDeferred);
    CHECK(r.find(id)->used_if.empty());
    CHECK(r.find(id)->validation_tv.empty());
    CHECK(r.find(id)->validation_tst.empty());
    CHECK(r.find(id)->code.empty());
    CHECK(r.find(id)->equations.empty());
  }
  // these items, variants and keys are not in the registry
  for (std::string_view id : {"MDL-RAD-SEARCH-v1", "MDL-RRM-POWER-v1", "MDL-EVL-HYP-v1", "MDL-EVL-EXPSTAT-v1",
                              "INF-PREREG-v1", "INF-REPRO-v1", "INF-HASH-v1"}) {
    INFO(id);
    CHECK(r.find(id) == nullptr);
  }
}

TEST_CASE("embedded entries follow CH02 2.8.1 and the area-file rule", "[registry][embedded]") {
  const reg::Registry& r = registry();
  const reg::Entry* dwell = r.find("MDL-RAD-DWELL-v1");
  REQUIRE(dwell);
  CHECK(dwell->file == "registry/rad.toml");
  CHECK(dwell->title == "Dwell length, dwell-set size and set interval");   // the CH02 2.8.1 example
  CHECK(dwell->default_variant == "BY-RANGE");
  CHECK(dwell->used_if == "always");
  CHECK(dwell->deviation == std::vector<std::string>{"PRM-604"});
  CHECK(dwell->equations == std::vector<std::string>{"EQ-06-012", "EQ-06-092"});
  CHECK(dwell->code == std::vector<std::string>{"src/core/dwell_rule.hpp", "src/world/radar/dwell.cpp"});
  REQUIRE(dwell->variants.size() == 2);
  for (const reg::Variant& v : dwell->variants) {
    INFO(v.name);
    CHECK(v.implemented);
    CHECK(v.cls == reg::VariantClass::kStandard);
  }
  CHECK(r.find("INF-REGISTRY-v1")->file == "registry/arc.toml");
  CHECK(r.find("INF-RNG-v1")->file == "registry/exe.toml");
  CHECK(r.find("INF-VVSTAT-v1")->file == "registry/vv.toml");
  CHECK(r.find("INF-CONST-v1")->file == "registry/doc.toml");
  for (const reg::Entry& e : r.entries()) {
    INFO(e.id);
    if (!e.default_variant.empty()) CHECK(e.find_variant(e.default_variant) != nullptr);
    if (e.status == reg::Status::kActive) {
      CHECK(reg::parse_cond(e.used_if).has_value());
      if (e.is_alg()) CHECK(e.used_if == "plugin " + e.id);
    } else {
      CHECK(e.used_if.empty());
    }
    if (e.is_alg()) CHECK_FALSE(e.layers.empty());
    CHECK_FALSE(e.title.empty());
    CHECK_FALSE(e.domain.empty());
    for (const reg::Param& p : e.params) {
      INFO(p.key);
      CHECK(p.item.front() == e.id);
      if (p.used_if) CHECK(reg::parse_cond(*p.used_if).has_value());
      if (p.required_if) CHECK(reg::parse_cond(*p.required_if).has_value());
      for (const auto& d : p.default_if) CHECK(reg::parse_cond(d.when).has_value());
    }
  }
  // CH09 9.1.2 table: the layers each built-in ALG item takes (ALG-EDF-v1 takes L1 only; the host NP-EDF is the L2
  // default)
  using Layers = std::vector<std::string>;
  CHECK(r.find("ALG-EDF-v1")->layers == Layers{"L1"});
  CHECK(r.find("ALG-VKB-v1")->layers == Layers{"L1"});
  CHECK(r.find("ALG-WB-v1")->layers == Layers{"L1"});
  for (std::string_view id : {"ALG-WMDD-v1", "ALG-WEDD-v1", "ALG-DM-v1", "ALG-TB-v1", "ALG-HPEDF-v1"}) {
    CHECK(r.find(id)->layers == Layers{"L2"});
  }
  CHECK(r.find("ALG-QRAM-v1")->layers == Layers{"L1", "L2", "L3"});
  CHECK(r.find("ALG-MWMR-v1")->layers == Layers{"L1", "L2"});
  // CH10 10.1.6a used_if table
  CHECK(r.find("MDL-TGT-AIRSEG-v1")->used_if == "class AIRCRAFT");
  CHECK(r.find("MDL-TGT-BLAIR6-v1")->used_if == "kind BLAIR-PRESET");
  CHECK(r.find("MDL-SCN-MIXGEN-v1")->used_if == "group");
  CHECK(r.find("MDL-RAD-FA-v1")->used_if == "always");
}

TEST_CASE("parameter values: J undone by type, per-class values, conditions", "[registry][embedded]") {
  const reg::Registry& r = registry();
  const reg::Param* td = r.find_param("radar.dwell_time_us");
  REQUIRE(td);
  REQUIRE(td->default_value);
  CHECK(td->default_value->is_int());
  CHECK(td->default_value->as_int() == 1000);
  CHECK(td->range == "[1, 1000000]");
  CHECK(td->unit == "us");
  CHECK(td->tag == "P");
  CHECK(td->layer == reg::Layer::kReference);
  CHECK(r.entry_of(*td)->id == "MDL-RAD-DWELL-v1");
  CHECK(td->variants == std::vector<std::string>{"*"});   // the shortest dwell of BY-RANGE and the only one of BLAIR
  struct DwellKeyRow {
    std::string_view key, unit, range;
    std::int64_t value;
  };
  for (const DwellKeyRow& k : {DwellKeyRow{"radar.dwell_step_us", "us", "[1, 1000000]", 500},
                               DwellKeyRow{"radar.dwell_max_us", "us", "[1, 1000000]", 2000},
                               DwellKeyRow{"radar.dwell_margin_m", "m", "[0, 100000]", 5000}}) {
    INFO(k.key);
    const reg::Param* p = r.find_param(k.key);
    REQUIRE(p);
    REQUIRE(p->default_value);
    CHECK((p->default_value->is_int() ? static_cast<double>(p->default_value->as_int()) : p->default_value->as_float()) ==
          static_cast<double>(k.value));
    CHECK(p->unit == k.unit);
    CHECK(p->range == k.range);
    CHECK(p->layer == reg::Layer::kReference);
    CHECK(p->variants == std::vector<std::string>{"BY-RANGE"});
    CHECK(r.entry_of(*p)->id == "MDL-RAD-DWELL-v1");
  }
  CHECK(r.find_param("radar.waveform.id")->range == "8");   // the CH06 key whose fixed value is a range (10.1.7)
  const reg::Param* gain = r.find_param("radar.gain_lin");
  REQUIRE(gain);
  CHECK(gain->default_value->is_float());
  CHECK(gain->default_value->as_float() == 4752.0);
  const reg::Param* kmax = r.find_param("radar.max_dwells_per_look");
  REQUIRE(kmax);
  CHECK(kmax->range == "[1, 5]");
  const reg::Param* tau = r.find_param("radar.waveform.tau_e_s");
  REQUIRE(tau);
  CHECK(tau->default_value->as_array().size() == 8);
  CHECK(tau->default_value->as_array()[0].as_float() == 1.35e-6);
  CHECK(tau->range.empty());   // CH10 10.1.7: a "fixed" array has range "" and len "n-n"
  CHECK(tau->len == "8-8");
  CHECK(r.find_param("meta.title") == nullptr);   // a structure key (schemas/structure.toml), not a registry key

  // class values of the standard class aircraft (CH07 7.3.7); the param's own default and range are the
  // other-class rule
  const reg::Param* alat = r.match_param("track_class.aircraft.a_lat_max_mps2");
  REQUIRE(alat);
  CHECK(alat->key == "track_class.<class>.a_lat_max_mps2");
  CHECK(alat->scope == reg::Scope::kClass);
  CHECK_FALSE(alat->default_value);
  CHECK(alat->range == "(0, 1000]");
  REQUIRE(alat->class_values.size() == 1);
  CHECK(alat->class_values[0].cls == "aircraft");
  CHECK(alat->class_values[0].default_value->as_float() == 68.64655);
  CHECK(alat->class_values[0].range == "(0, 200]");
  const reg::Param* alon = r.find_param("track_class.<class>.a_lon_max_mps2");
  REQUIRE(alon);
  CHECK(alon->class_values[0].default_value->as_float() == 19.6133);
  const reg::Param* vmin = r.find_param("track_class.<class>.v_min_mps");
  CHECK(vmin->class_values[0].default_value->as_float() == 251.0);
  const reg::Param* vmax = r.find_param("track_class.<class>.v_max_mps");
  CHECK(vmax->class_values[0].range == "(0, 3000]");
  CHECK(r.find_param("track_class.<class>.weight") == nullptr);   // a structure key of CH10 10.2.5
  CHECK(r.match_param("track_class.fighter.dwells")->key == "track_class.<class>.dwells");
  CHECK(r.match_param("alg.edf.fighter.period_us")->key == "alg.edf.<class>.period_us");
  REQUIRE(r.match_param("alg.vkb.t_max_us") != nullptr);
  CHECK(r.match_param("alg.vkb.t_max_us")->scope == reg::Scope::kPlugin);
  CHECK(r.match_param("radar.nothing") == nullptr);

  // track_mgmt.p0 optional, no default, its own used_if (CH10 10.1.6a)
  const reg::Param* p0 = r.find_param("track_mgmt.p0");
  REQUIRE(p0);
  CHECK(p0->optional);
  CHECK_FALSE(p0->default_value);
  CHECK(p0->range == "[0.5, 1]");
  REQUIRE(p0->used_if);
  CHECK(p0->used_if->find("variant MDL-RAD-FA-v1 = ON") == 0);
  // The CH10 10.1.6a condition table: per-kind guards on target fields
  const reg::Param* x0 = r.find_param("target.segments.x0_m");
  REQUIRE(x0);
  CHECK(x0->scope == reg::Scope::kTarget);
  CHECK(x0->required_if == "key kind = AIRCRAFT-SEGMENTS or key kind = AIRCRAFT-RANDOM");
  const reg::Param* pa = r.find_param("target.segments.path_angle_deg");
  REQUIRE(pa);
  CHECK(pa->optional);
  REQUIRE(pa->default_if.size() == 1);
  CHECK(pa->default_if[0].value.as_float() == 0.0);
  // the breakpoint and macro lists default to the empty list with the tag of their CH05 5.2.9 rows
  for (std::string_view k : {"target.segments.a_t", "target.segments.a_h", "target.segments.q",
                             "target.segments.macros"}) {
    INFO(k);
    REQUIRE(r.find_param(k));
    CHECK(r.find_param(k)->tag == "A");
  }
  // the Markov maneuver distribution is a registry default of AIRCRAFT-RANDOM targets (CH10 10.6.5, 10.1.6a)
  const reg::Param* straight = r.find_param("target.aircraft.markov.mean_straight_s");
  REQUIRE(straight);
  REQUIRE(straight->default_if.size() == 1);
  CHECK(straight->default_if[0].when == "key kind = AIRCRAFT-RANDOM");
  CHECK(straight->default_if[0].value.as_float() == 30.0);
  // automatic required_if from "none (required if `V`)"
  CHECK(r.find_param("target.rcs.tau_c_s")->required_if == "variant MDL-TGT-RCSCORR-v1 = OU-GRID");
  // target.rcs_mean_m2 (CH05 5.7.1): required on every kind but BLAIR-PRESET, whose fill takes the Blair value
  // (CH10 10.1.7, 10.3.2).
  {
    const reg::Param* mean = r.find_param("target.rcs_mean_m2");
    REQUIRE(mean);
    REQUIRE(mean->required_if);
    const auto c = reg::parse_cond(*mean->required_if);
    REQUIRE(c.has_value());
    struct Case {
      std::string_view kind;
      bool required;
    };
    for (const Case& k : {Case{"AIRCRAFT-SEGMENTS", true}, Case{"AIRCRAFT-RANDOM", true}, Case{"AIRCRAFT-ARC", true},
                          Case{"BLAIR-PRESET", false}}) {
      INFO(k.kind);
      CHECK(reg::evaluate(*c, TargetElement(k.kind)) == k.required);
    }
  }
  // defaults of the reference keys (CH00 0.7)
  struct Def {
    std::string_view key;
    double value;
  };
  for (const Def& d : {Def{"tracker.gate.gamma", 16.0}, Def{"track_mgmt.exist.pg", 0.99}, Def{"site.lat_deg", 0.0},
                       Def{"evaluation.gospa.c_m", 2362.5}}) {
    INFO(d.key);
    const reg::Param* p = r.find_param(d.key);
    REQUIRE(p != nullptr);
    REQUIRE(p->default_value);
    CHECK(p->default_value->as_float() == d.value);
  }
  CHECK(r.find_param("track_mgmt.n_init")->default_value->as_int() == 8);
  CHECK(r.find_param("track_mgmt.init_max_looks")->default_value->as_int() == 12);
  CHECK(r.find_param("track_mgmt.init_dwells")->default_value->as_int() == 1);
  CHECK(r.find_param("track_mgmt.acq_deadline_us")->default_value->as_int() == 100000);
  const reg::Param* mis = r.find_param("evaluation.misassoc_count");
  CHECK(mis->default_value->as_int() == 3);
  CHECK_FALSE(mis->required_if);
  // the hash set X (CH10 10.1.9)
  CHECK_FALSE(r.find_param("logging.level")->hash);
  CHECK_FALSE(r.find_param("run.master_seed")->hash);
  CHECK(r.find_param("radar_control.pfa_lin")->hash);
  // vv.* keys of a key table: no configuration file kind may hold them (CH10 10.1.7)
  const reg::Param* vv = r.find_param("vv.ref.t_lo_s");
  REQUIRE(vv);
  CHECK(vv->files.empty());
  CHECK(r.entry_of(*vv)->id == "INF-VVSTAT-v1");
  // these keys are not registry keys: they are absent or internal constants of the code
  for (std::string_view gone : {"search.detections", "tracker.motion.singer_tau_s", "tracker.imm.pi1", "tracker.gate.pg",
                                "radar_control.power.p_max_w", "radar.search.du_lin", "vv.harness.looks",
                                "evaluation.gospa_c_m", "gui.look_ring_size", "scenario.check_grid_us"}) {
    INFO(gone);
    CHECK(r.find_param(gone) == nullptr);
  }
  // every param key is a registry key and appears once; 226 keys of the built-in entries
  std::vector<std::string_view> keys;
  std::size_t built_in_keys = 0;
  for (const reg::Entry& e : r.entries()) {
    for (const reg::Param& p : e.params) keys.push_back(p.key);
    if (built_in(e)) built_in_keys += e.params.size();
  }
  std::sort(keys.begin(), keys.end());
  CHECK(std::adjacent_find(keys.begin(), keys.end()) == keys.end());
  CHECK(built_in_keys == 226);
}

TEST_CASE("variant classes, parameter layers and value classes (CH00 0.6.3, 0.7; CH02 2.8.1)", "[registry][embedded]") {
  const reg::Registry& r = registry();
  // Variants by class. Built-in entries only, without ALG-EXT- (CH00 0.6.3).
  std::map<reg::VariantClass, int> by_class;
  int variants = 0;
  for (const reg::Entry& e : r.entries()) {
    if (!built_in(e)) continue;
    for (const reg::Variant& v : e.variants) {
      ++by_class[v.cls];
      ++variants;
    }
  }
  CHECK(variants == 143);
  CHECK(by_class[reg::VariantClass::kStandard] == 103);
  CHECK(by_class[reg::VariantClass::kValidation] == 9);
  CHECK(by_class[reg::VariantClass::kExperimental] == 31);
  // the gate (CH07 MDL-TRK-GATE-v1)
  const reg::Entry* gate = r.find("MDL-TRK-GATE-v1");
  REQUIRE(gate);
  CHECK(gate->default_variant == "MODE-UNION");
  CHECK(gate->find_variant("MODE-UNION")->cls == reg::VariantClass::kStandard);
  CHECK(gate->find_variant("COMBINED")->cls == reg::VariantClass::kValidation);
  CHECK(gate->find_variant("COMMON-MAX")->cls == reg::VariantClass::kExperimental);
  CHECK(gate->find_variant("CHI2") == nullptr);
  // marks of chapters
  CHECK(r.find("MDL-RAD-LOOKCOMB-v1")->find_variant("BLAIR-OR")->cls == reg::VariantClass::kValidation);
  // the calibrated monopulse conversion (ADR-9029): the standard default
  const reg::Entry* mono = r.find("MDL-RAD-MONOPULSE-v1");
  REQUIRE(mono);
  REQUIRE(mono->find_variant("BLAIR-CAL") != nullptr);
  CHECK(mono->find_variant("BLAIR-CAL")->cls == reg::VariantClass::kStandard);
  CHECK(mono->find_variant("BLAIR-CAL")->implemented);
  CHECK(mono->default_variant == "BLAIR-CAL");
  REQUIRE(mono->find_variant("BLAIR-SIGNAL") != nullptr);
  CHECK(mono->find_variant("BLAIR-SIGNAL")->cls == reg::VariantClass::kStandard);
  CHECK(r.find("MDL-GEO-EARTH-v1")->find_variant("FLAT")->cls == reg::VariantClass::kValidation);
  CHECK(r.find("MDL-RAD-LINK-v1")->find_variant("EXACT")->cls == reg::VariantClass::kExperimental);
  CHECK(r.find("MDL-TGT-RCSFLUCT-v1")->find_variant("SW1")->cls == reg::VariantClass::kStandard);
  // ALG-MWMR-v1 is the one item whose default variant is experimental
  int experimental_defaults = 0;
  for (const reg::Entry& e : r.entries()) {
    if (!built_in(e)) continue;
    const reg::Variant* d = e.find_variant(e.default_variant);
    if (d && d->cls != reg::VariantClass::kStandard) {
      ++experimental_defaults;
      CHECK(e.id == "ALG-MWMR-v1");
    }
  }
  CHECK(experimental_defaults == 1);
  // parameter layers of the built-in entries (INTERNAL values are constants, not keys)
  std::map<reg::Layer, int> by_layer;
  for (const reg::Entry& e : r.entries()) {
    if (!built_in(e)) continue;
    for (const reg::Param& p : e.params) ++by_layer[p.layer];
  }
  CHECK(by_layer[reg::Layer::kExperiment] == 81);
  CHECK(by_layer[reg::Layer::kScenario] == 14);
  CHECK(by_layer[reg::Layer::kReference] == 128);
  CHECK(by_layer[reg::Layer::kUserPreference] == 3);
  CHECK(by_layer[reg::Layer::kFileFormat] == 0);
  // key class and value classes
  const reg::Param* cost = r.find_param("tracker.assoc.cost");
  REQUIRE(cost);
  CHECK(cost->key_class == reg::VariantClass::kStandard);
  CHECK(cost->class_of_value("MAHAL-LOGDET") == reg::VariantClass::kExperimental);
  CHECK(cost->class_of_value("MAHAL") == reg::VariantClass::kStandard);
  CHECK(r.find_param("tracker.imm.mixing")->class_of_value("ZERO-FILL") == reg::VariantClass::kValidation);
  CHECK(r.find_param("radar.pattern.norm")->class_of_value("UNIT-BORESIGHT") == reg::VariantClass::kValidation);
  const reg::Param* oracle = r.find_param("oracle.enabled");
  REQUIRE(oracle);
  CHECK(oracle->key_class == reg::VariantClass::kExperimental);
  CHECK(oracle->layer == reg::Layer::kExperiment);
  CHECK(oracle->value_classes.empty());
  CHECK(r.find_param("geo.los.dndh_perm")->key_class == reg::VariantClass::kExperimental);
  CHECK(r.find_param("search.dwells_per_frame")->layer == reg::Layer::kExperiment);
  CHECK(r.find_param("logging.level")->layer == reg::Layer::kUserPreference);
  CHECK(reg::class_name(reg::VariantClass::kValidation) == "VALIDATION");
  CHECK(reg::layer_name(reg::Layer::kUserPreference) == "USER-PREFERENCE");
  // CH00 0.7: a REFERENCE key without a default or class value is read only by a validation or experimental variant
  // or is itself experimental; these are the keys of that kind among the built-in entries
  std::vector<std::string> no_value;
  for (const reg::Entry& e : r.entries()) {
    for (const reg::Param& p : e.params) {
      const bool class_default = std::any_of(p.class_values.begin(), p.class_values.end(),
                                             [](const reg::ClassValue& c) { return c.default_value.has_value(); });
      if (p.layer == reg::Layer::kReference && !p.default_value && p.default_if.empty() && !class_default) {
        if (built_in(e)) no_value.push_back(p.key);
        if (p.key_class == reg::VariantClass::kStandard) {
          INFO(p.key);
          REQUIRE_FALSE(p.variants.empty());
          for (const std::string& v : p.variants) CHECK(e.find_variant(v)->cls != reg::VariantClass::kStandard);
        }
      }
    }
  }
  std::sort(no_value.begin(), no_value.end());
  CHECK(no_value == std::vector<std::string>{
                        "cue.beam_spacing_rad", "evaluation.fail.covexit_grace_us", "target.aircraft.singer.sigma_mps2",
                        "target.aircraft.singer.tau_s", "target.aircraft.weave.amp_radps",
                        "target.aircraft.weave.freq_radps", "target.rcs.tau_c_s",
                        "track_mgmt.confirm.p_init", "track_mgmt.p0", "track_mgmt.pd_design",
                        "tracker.imm.single_cv_sigma_mps2"});
}

TEST_CASE("keys of one variant name it in variants (CH00 0.7, CH10 10.1.6a)", "[registry][embedded]") {
  const reg::Registry& r = registry();
  using V = std::vector<std::string>;
  struct Row {
    std::string_view key;
    V variants;
  };
  const Row rows[] = {
      {"search.frame_us", {"SCHEDULED"}},
      {"search.dwells_per_frame", {"SCHEDULED"}},
      {"search.block_us", {"RESERVED"}},
      {"search.block_period_us", {"RESERVED"}},
      {"search.phase_us", {"SCHEDULED", "RESERVED"}},
      {"radar.dwell_step_us", {"BY-RANGE"}},
      {"radar.dwell_max_us", {"BY-RANGE"}},
      {"radar.dwell_margin_m", {"BY-RANGE"}},
      {"geo.los.dndh_perm", {"EFFECTIVE-EARTH"}},
      {"radar.range.snr_k_lin", {"SNR-GAUSS"}},
      {"radar.range.snr_fixed_frac_lin", {"SNR-GAUSS"}},
      {"target.rcs.tau_c_s", {"OU-GRID"}},
      {"target.aircraft.markov.mean_straight_s", {"MARKOV-CT"}},
      {"track_mgmt.confirm.m", {"M-OF-N"}},
      {"track_mgmt.confirm.n", {"M-OF-N"}},
      {"track_mgmt.confirm.p_confirm", {"EXISTENCE"}},
      {"track_mgmt.confirm.p_init", {"EXISTENCE"}},
      {"track_mgmt.p0", {"IMMEDIATE", "M-OF-N"}},
      {"track_mgmt.delete.count_k", {"COUNT-K"}},
      {"track_mgmt.delete.score_dl", {"SCORE"}},
      {"track_mgmt.delete.no_update_s", {"NO-UPDATE"}},
      {"track_mgmt.pd_design", {"DESIGN"}},
      {"track_mgmt.pdest.median_window", {"MEDIAN5"}},
      {"track_mgmt.pdest.median_miss_offset_db", {"MEDIAN5"}},
      {"tracker.imm.single_cv_sigma_mps2", {"CV"}},
      {"tracker.imm.sojourn_ca_s", {"CV-CA", "CV-CT-CA"}},
      {"alg.vkb.analytic.sigma_mps2", {"ANALYTIC"}},
      {"alg.vkb.analytic.theta_s", {"ANALYTIC"}},
      // WEAVE keys: their CH05 5.4.5 meaning cells name the variant
      {"target.aircraft.weave.phase_rad", {"WEAVE"}},
      {"target.aircraft.weave.end_us", {"WEAVE"}},
  };
  for (const Row& row : rows) {
    INFO(row.key);
    const reg::Param* p = r.find_param(row.key);
    REQUIRE(p != nullptr);
    CHECK(p->variants == row.variants);
    for (const std::string& v : p->variants) CHECK(r.entry_of(*p)->find_variant(v) != nullptr);
  }
  CHECK(r.find_param("radar.dwell_time_us")->variants == V{"*"});
  CHECK(r.find_param("tracker.gate.gamma")->variants == V{"*"});
  // read under every variant (CH09 9.6.5: the meaning cell describes the other variant in words; CH05 5.7.1)
  CHECK(r.find_param("alg.vkb.sn0_db")->variants == V{"*"});
  CHECK(r.find_param("target.rcs_mean_m2")->variants == V{"*"});
  // a declared target's value is scenario content (CH05 5.7.3, CH10 10.2.7 layer cells)
  CHECK(r.find_param("target.rcs_mean_m2")->layer == reg::Layer::kScenario);
}

TEST_CASE("template lines, variant sources, run.* file kinds", "[registry][embedded]") {
  const reg::Registry& r = registry();
  using V = std::vector<std::string>;
  // Every ACTIVE entry names its code, validation and numeric methods.
  for (const reg::Entry& e : r.entries()) {
    INFO(e.id);
    if (e.status != reg::Status::kActive) continue;
    CHECK_FALSE(e.code.empty());
    CHECK_FALSE((e.validation_tv.empty() && e.validation_tst.empty()));
    CHECK_FALSE(e.numeric.empty());
  }
  // (a) the CH05 5.8.4 summary section names the items on each line, so each item takes its own part of every
  // line, and a line that names both items whole
  const reg::Entry* fluct = r.find("MDL-TGT-RCSFLUCT-v1");
  CHECK(fluct->validation_tv == V{"TV-TGT-028", "TV-TGT-029"});
  CHECK(fluct->code == V{"src/world/target/rcs_fluct.cpp"});
  CHECK(fluct->citations == V{"swerling1960probability", "blair1996tr, eq. (2.9)–(2.11), p. 2-3, p. 2-4, p. 4-1"});
  CHECK(fluct->approx == "none");   // the approximation line: "none for MDL-TGT-RCSFLUCT-v1"
  REQUIRE(fluct->rng.size() == 2);
  CHECK(fluct->rng[0].purpose == 3);
  CHECK(fluct->rng[0].index == "illumination count");
  const reg::Entry* corr = r.find("MDL-TGT-RCSCORR-v1");
  CHECK(corr->validation_tv == V{"TV-TGT-028", "TV-TGT-030", "TV-TGT-031"});
  CHECK(corr->code == fluct->code);   // "both items: `src/world/target/rcs_fluct.cpp`"
  CHECK(corr->citations == V{"vankeuk1993phased, eq. (6), p. 187, p. 190, p. 193"});
  CHECK(corr->find_variant("INDEPENDENT")->source == "vankeuk1993phased, eq. (6), p. 187, p. 190, p. 193");
  REQUIRE(corr->rng.size() == 2);   // the INDEPENDENT stream of the default variant and the OU-GRID stream
  CHECK(corr->rng[1].index == "correlation grid index n");
  CHECK(corr->domain != "none");
  // (b) source lines that point to another cell or section
  CHECK(r.find("INF-CONST-v1")->citations ==
        V{"bipm-si-2019, sec. 2.2, tab. 1", "nist-sp811, app. B.8", "nima2000wgs84, tab. 3.1"});
  CHECK(r.find("INF-NUM-v1")->citations ==
        V{"higham2005scaling", "brent1973algorithms", "vermeille2002direct", "munkres1957algorithms", "dormand1980family"});
  CHECK(r.find("INF-SERIAL-v1")->citations ==
        V{"ietf-rfc4180", "ietf-rfc8259", "ietf-rfc8785, sec. 3.2.2.2", "iso14882-2020", "cppref-to-chars"});
  CHECK(r.find("INF-MANIFEST-v1")->citations == V{"json-schema-2020-12", "ietf-rfc8785", "nist-fips180-4"});
  const V air = r.find("MDL-TGT-AIRRAND-v1")->citations;
  CHECK(std::find(air.begin(), air.end(), "singer1970estimating") != air.end());
  CHECK(std::find(air.begin(), air.end(), "nrl-tcl") != air.end());
  // (c) numeric methods off a labelled line
  CHECK(r.find("MDL-TRK-PDEST-v1")->numeric == V{"N4", "N5", "N6", "EQ-07-049", "EQ-07-050"});
  CHECK(r.find("MDL-PLN-PD-v1")->numeric == V{"N4", "N5"});
  // CH14 INF-VVSTAT-v1 "- Numerical method: [A] (ADR-1403). ...": the labelled line names no method of INF-NUM-v1
  CHECK(r.find("INF-VVSTAT-v1")->numeric == V{"NONE"});
  // (d)
  CHECK(r.find("ALG-WEDD-v1")->domain == r.find("ALG-WMDD-v1")->domain);
  CHECK(r.find("MDL-TGT-CUE-v1")->title == "Cue generation");
  CHECK(r.find("MDL-RAD-DOPPLER-v1")->approx != "none");   // curated: the chapter has no approximation line
  // CH10 MDL-SCN-MINSEP-v1 "- Approximation and error [D]: judged at grid times only. ...": the tag between label and
  // colon
  CHECK(r.find("MDL-SCN-MINSEP-v1")->approx != "none");
  // A variant whose source cell (CH02 2.8.1 citations row) gives a tag but no bib citation has no bib source;
  // a variant whose source cell gives no tag takes the weakest tag of the item's evidence line
  struct Src {
    std::string_view id, variant, source, tag;
  };
  // (the evidence-type line carries its tag, CH02 2.8.1: GATE's "DESIGN [A] (ADR-0704). Parts: statistic DERIVED [D],
  // ..." gives COMBINED A; MODE-UNION states "[A] (ADR-0704)" in its parenthesis)
  const Src srcs[] = {
      {"MDL-GEO-LOS-v1", "SPHERICAL", "", "D"},
      {"MDL-RAD-DWELLTIMING-v1", "SEQUENTIAL", "", "A"},
      {"MDL-RAD-MULTITGT-v1", "SUPERPOSE-ALL", "", "A"},
      {"MDL-RAD-MULTITGT-v1", "OWN-ECHO", "", "A"},
      {"MDL-RAD-FA-v1", "OFF", "", "A"},
      {"MDL-RRM-TIMELINE-v1", "WORK-CONSERVING", "", "A"},
      {"MDL-RAD-SCANLOSS-v1", "BLAIR", "", "P"},
      {"MDL-TRK-GATE-v1", "COMBINED", "", "A"},
      {"MDL-TRK-GATE-v1", "MODE-UNION", "", "A"},
      {"MDL-RAD-DWELL-v1", "BLAIR", "blair1996tr, p. 2-1, p. 5-1, p. 6-1", "P"},
      {"MDL-RAD-DWELL-v1", "BY-RANGE", "", "A"},
      // variant tables under other headers and behind a section number of the Variants line (CH02 2.8.1 source cell)
      {"MDL-RAD-MONOPULSE-v1", "BLAIR-SIGNAL", "blair1996tr, eq. (2.24)–(2.51)", "P"},
      {"MDL-TRK-MEAS-v1", "SPHERICAL-EKF", "blair1996tr, eq. (2.49)–(2.50)", "D"},
      {"MDL-RRM-RELOOK-v1", "NOMINAL", "", "A"},
      {"ALG-WMDD-v1", "PERIODIC", "", "A"},
      {"ALG-WEDD-v1", "PERIODIC", "", "A"},
      // variants whose parts the evidence-type line assigns per variant state their own citation and tag in the
      // Variants line parenthesis (CH05 5.7.1, CH07 7.7.4); the others take the line's weakest tag
      {"MDL-TGT-RCSMEAN-v1", "DECLARED", "blair1996tr, sec. 4, p. 7-1", "P"},
      {"MDL-TRK-CONFIRM-v1", "IMMEDIATE", "blair1996tr, p. 5-1", "A"},
      {"MDL-TRK-CONFIRM-v1", "M-OF-N", "mw-trackhistorylogic", "D"},
      {"MDL-TRK-CONFIRM-v1", "EXISTENCE", "mw-trackerjpda", "A"},
      // a [B] citation of the evidence line is attribution only (CH00 0.10); a default that does not rest on it
      // states its own evidence in the Variants line (CH05 5.4, 5.8.1, CH11 11.9, CH03 3.10), the others keep the
      // line's weakest tag (SW0 - SW4; RCSCORR's line "DESIGN [A] (ADR-0032). Parts: ... [P], ... [D]")
      {"MDL-TGT-AIRRAND-v1", "MARKOV-CT", "", "A"},
      {"MDL-TGT-AIRRAND-v1", "SINGER-LAT", "singer1970estimating", "B"},
      {"MDL-TGT-AIRRAND-v1", "WEAVE", "nrl-tcl", "A"},
      {"MDL-TGT-RCSFLUCT-v1", "SW3", "blair1996tr, eq. (2.9)–(2.11), p. 2-3, p. 2-4", "P"},
      {"MDL-TGT-RCSFLUCT-v1", "SW1", "", "B"},
      {"MDL-TGT-RCSCORR-v1", "INDEPENDENT", "vankeuk1993phased, eq. (6), p. 187, p. 190, p. 193", "A"},
      {"MDL-TGT-RCSCORR-v1", "OU-GRID", "", "A"},
      {"MDL-EVL-GOSPA-v1", "STANDARD", "", "A"},
      {"INF-NUM-v1", "STANDARD", "", "A"},
      // the default takes the item's first citation and the weakest tag of "DESIGN [A] (ADR-0704, ADR-0707,
      // ADR-0005). Parts: ... DERIVED [D], ... SOURCE [P], ... DESIGN [A]" (CH07 7.8)
      {"MDL-TRK-EXIST-v1", "IPDA", "mw-trackerjpda", "A"},
      // the same for "DESIGN [A] (ADR-0098). Parts: SOURCE [P] + DERIVED [D] (...) + DESIGN [A] (...)" (CH09 9.7)
      {"ALG-WB-v1", "IMM-TRACE", "watson1994tracking, sec. 4, sec. 7.2, eq. (4.1)–(4.11), p. 162, p. 164", "A"},
      // SHA-256 carries tag B in the registry.
      {"INF-HASH-v2", "SHA256-RECORDS", "nist-fips180-4", "B"},
  };
  for (const Src& s : srcs) {
    INFO(s.id << ":" << s.variant);
    const reg::Variant* v = r.find(s.id)->find_variant(s.variant);
    REQUIRE(v != nullptr);
    CHECK(v->source == s.source);
    CHECK(v->tag == s.tag);
  }
  CHECK(r.find("MDL-TRK-MEAS-v1")->find_variant("SPHERICAL-EKF")->tags == V{"D", "P"});
  CHECK(r.find("MDL-TRK-CONFIRM-v1")->find_variant("M-OF-N")->tags == V{"P", "D"});
  CHECK(r.find("MDL-TRK-CONFIRM-v1")->find_variant("EXISTENCE")->tags == V{"P", "A"});
  CHECK(r.find("MDL-TGT-AIRRAND-v1")->find_variant("WEAVE")->tags == V{"P", "A"});
  CHECK(r.find("MDL-EVL-GOSPA-v1")->find_variant("STANDARD")->tags == V{"D", "A"});
  // ADR IDs of variant source cells and of ID ranges reach the entry's adr (CH02 2.8.1, CH00 0.6.1a)
  const auto has_adr = [&](std::string_view id, std::string_view adr) {
    const V& a = r.find(id)->adr;
    return std::find(a.begin(), a.end(), adr) != a.end();
  };
  CHECK(has_adr("ALG-WMDD-v1", "ADR-0094"));
  CHECK(has_adr("MDL-RAD-MONOPULSE-v1", "ADR-0063"));
  CHECK(has_adr("MDL-RRM-POINTING-v1", "ADR-0043"));
  // the ADRs of the DESIGN part that the evidence-type heads cite (CH07 7.7.1, 7.10)
  CHECK(r.find("MDL-TRK-INIT-v1")->adr == V{"ADR-0033", "ADR-0802", "ADR-0705", "ADR-0703"});
  CHECK(r.find("MDL-TRK-DELETE-v1")->adr == V{"ADR-0005", "ADR-0039"});
  // (CH04 4.1, CH07 7.2, 7.8: the head ADRs, then those of the parameter-table source cells)
  CHECK(r.find("MDL-GEO-FRAMES-v1")->adr == V{"ADR-0401", "ADR-0402", "ADR-0048"});
  CHECK(r.find("MDL-TRK-EXIST-v1")->adr == V{"ADR-0704", "ADR-0707", "ADR-0005"});
  // (CH09 9.7: the head ADR, then the ADR of the source cell of the decision WCET key rows of 9.1.6)
  CHECK(r.find("ALG-WB-v1")->adr == V{"ADR-0098", "ADR-0031"});
  CHECK(r.find("MDL-TRK-MEAS-v1")->adr == V{"ADR-0023"});
  CHECK(r.find("INF-GUI-v1")->adr == V{"ADR-0131", "ADR-0132", "ADR-0133", "ADR-0134", "ADR-0135", "ADR-0136",
                                       "ADR-0137", "ADR-0138"});
  // CH00 0.10: the evidence-type line starts with the farthest kind of the default variant's parts, the parts follow
  // "Parts:" (DISPATCH: the DESIGN part is only a tie rule; BLAIR6: the RECON-FIG reconstruction values; FRAMES: the
  // site defaults and the axis and sign conventions; EXIST: the P_G default and the single lambda; MEAS: the
  // FIRST-DWELL rule; WB: which measurement gives R_q, CH09 9.7.2)
  CHECK(r.find("ALG-WMDD-v1")->basis == reg::Basis::kDesign);
  CHECK(r.find("ALG-WB-v1")->basis == reg::Basis::kDesign);
  CHECK(r.find("MDL-RRM-DISPATCH-v1")->basis == reg::Basis::kSource);
  CHECK(r.find("MDL-TGT-BLAIR6-v1")->basis == reg::Basis::kDesign);
  for (std::string_view id : {"MDL-GEO-FRAMES-v1", "MDL-TRK-EXIST-v1", "MDL-TRK-MEAS-v1"}) {
    INFO(id);
    CHECK(r.find(id)->basis == reg::Basis::kDesign);
  }
  // An ACTIVE entry whose basis is not SOURCE cites an ADR or a PRM.
  // Otherwise each run that uses the entry is marked UNDOCUMENTED_BASIS.
  for (const reg::Entry& e : r.entries()) {
    INFO(e.id);
    if (e.status != reg::Status::kActive || e.basis == reg::Basis::kSource) continue;
    CHECK_FALSE((e.adr.empty() && e.deviation.empty()));
  }
  CHECK(r.find("MDL-PLN-PD-v1")->adr == V{"ADR-0062", "ADR-9006"});
  CHECK(r.find("MDL-PLN-SNR-v1")->adr == V{"ADR-0024", "ADR-0703", "ADR-0088"});
  CHECK(r.find("MDL-TRK-COVEXIT-v1")->adr == V{"ADR-0021", "ADR-0702"});
  CHECK(r.find("MDL-RAD-FA-v1")->adr == V{"ADR-0017"});
  CHECK(r.find("MDL-RAD-MULTITGT-v1")->adr == V{"ADR-0027"});
  // CH10 10.2.1 row [run]: presets and layers 4, 5 hold end_us only
  for (std::string_view key : {"run.master_seed", "run.index"}) {
    INFO(key);
    REQUIRE(r.find_param(key) != nullptr);
    CHECK(r.find_param(key)->files == std::vector<reg::FileKind>{reg::FileKind::kScenario});
  }
}

TEST_CASE("staged variants", "[registry][embedded]") {
  const reg::Registry& r = registry();
  CHECK(r.find("MDL-GEO-EARTH-v1")->find_variant("FLAT")->implemented);
  CHECK(r.find("MDL-GEO-LOS-v1")->find_variant("NONE")->implemented);
  CHECK(r.find("MDL-RAD-LOOKCOMB-v1")->find_variant("BLAIR-OR")->implemented);
  // tools/registry/staging.toml against what the units of the tree built, and the variants that have no binding
  struct Staged {
    std::string_view id, variant;
    bool implemented;
  };
  const Staged staged[] = {
      {"MDL-GEO-LOS-v1", "EFFECTIVE-EARTH", true},     {"MDL-TGT-BLAIR6-v1", "RECON-TEXT", true},
      {"MDL-TGT-RCSCORR-v1", "OU-GRID", true},
      {"MDL-TGT-AIRRAND-v1", "WEAVE", true},           {"MDL-RAD-RANGE-v1", "SNR-GAUSS", true},
      {"MDL-RAD-FA-v1", "ON", true},                   {"MDL-TRK-ASSOC-v1", "IPDA-PDA", true},
      {"MDL-TRK-IMM-v1", "CV-CT-CA", true},            {"MDL-RRM-POINTING-v1", "REQUEST-TIME", true},
      {"MDL-SCN-MIXGEN-v1", "BLAIR-SPEC", true},       {"MDL-SCN-MINSEP-v1", "TWO-WAY", true},
      {"ALG-DM-v1", "INVERSE-DEADLINE", true},         {"ALG-HPEDF-v1", "CONTINUOUS", true},
      {"ALG-MWMR-v1", "DOC", true},                    {"ALG-TB-v1", "CAYIR2018", true},
      {"ALG-VKB-v1", "COVARIANCE", true},              {"ALG-VKB-v1", "ANALYTIC", true},
      {"ALG-WB-v1", "IMM-TRACE", true},                {"ALG-WEDD-v1", "PERIODIC", true},
      {"ALG-WMDD-v1", "PERIODIC", true},               {"INF-RNG-v1", "SPLITMIX64", true},
      {"MDL-RRM-TIMELINE-v1", "PLANNED", false},       {"ALG-QRAM-v1", "SINGLE-FACE", false},
      {"INF-PERF-v1", "STANDARD", false},              {"MDL-EVL-LOST-v1", "ANGULAR", false},
      {"MDL-EVL-SAMPLE-v1", "POST-UPDATE", false},     {"MDL-TRK-GATE-v1", "MODE-UNION", true},
      {"MDL-TRK-GATE-v1", "COMBINED", true},           {"MDL-TRK-GATE-v1", "COMMON-MAX", true},
      {"MDL-VV-HARNESS-v1", "TRUTH-POINT", false},
  };
  for (const Staged& s : staged) {
    INFO(s.id << ":" << s.variant);
    REQUIRE(r.find(s.id) != nullptr);
    REQUIRE(r.find(s.id)->find_variant(s.variant) != nullptr);
    CHECK(r.find(s.id)->find_variant(s.variant)->implemented == s.implemented);
  }
}

TEST_CASE("every item that every run uses has its default variant bound", "[registry][embedded]") {
  const reg::Registry& r = registry();
  for (const reg::Entry& e : r.entries()) {
    INFO(e.id);
    if (e.status == reg::Status::kActive && e.used_if == "always" && e.result_impact != reg::ResultImpact::kOracle) {
      CHECK(e.find_variant(e.default_variant)->implemented);
    }
  }
}

TEST_CASE("the embedded registry follows tools/registry/staging.toml", "[registry][embedded]") {
  namespace fs = std::filesystem;
  const reg::Registry& r = registry();
  std::ifstream in(fs::path(PILOT_STAGING_U8), std::ios::binary);
  REQUIRE(in);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const sim::serial::TomlParseResult parsed = sim::serial::parse_toml(text);
  REQUIRE(parsed.ok());
  const sim::serial::TomlValue* bound = parsed.root.find("bound");
  REQUIRE(bound != nullptr);
  REQUIRE(bound->is_table());
  auto listed = [bound](std::string_view id, std::string_view variant) {
    const sim::serial::TomlValue* names = bound->find(id);
    if (names == nullptr) return false;
    return std::any_of(names->as_array().begin(), names->as_array().end(),
                       [variant](const sim::serial::TomlValue& n) { return n.as_string() == variant; });
  };
  // Every listed (ID, variant) is a variant of an ACTIVE built-in entry that is staged at all: an MDL or ALG item, or an
  // INF item with more than one variant. The list knows no extension entry of a user's copy.
  auto staged_kind = [](const reg::Entry& e) {
    return built_in(e) && e.status == reg::Status::kActive &&
           (e.is_mdl() || e.is_alg() || (e.is_inf() && e.variants.size() > 1));
  };
  for (const sim::serial::TomlMember& m : bound->as_table()) {
    INFO(m.key);
    const reg::Entry* e = r.find(m.key);
    REQUIRE(e != nullptr);
    CHECK(staged_kind(*e));
    REQUIRE(m.value.is_array());
    for (const sim::serial::TomlValue& n : m.value.as_array()) CHECK(e->find_variant(n.as_string()) != nullptr);
  }
  // implemented = listed, for every variant of a staged entry; the variants of other entries are not staged.
  int implemented = 0;
  for (const reg::Entry& e : r.entries()) {
    for (const reg::Variant& v : e.variants) {
      INFO(e.id << ":" << v.name);
      if (staged_kind(e)) {
        CHECK(v.implemented == listed(e.id, v.name));
      } else {
        CHECK_FALSE(listed(e.id, v.name));
      }
      implemented += v.implemented && built_in(e) ? 1 : 0;
    }
  }
  CHECK(implemented == 135);   // of the 143 variants of the built-in entries
}

TEST_CASE("binding bijection self-check (CH02 2.8.3)", "[registry][bindings]") {
  const reg::Registry& r = registry();
  const std::vector<reg::BindingKey> need = reg::required_bindings(r);
  REQUIRE_FALSE(need.empty());
  CHECK(std::is_sorted(need.begin(), need.end(), reg::binding_less));
  for (const reg::BindingKey& k : need) {
    const reg::Entry* e = r.find(k.id);
    CHECK((e->is_mdl() || (e->is_inf() && e->variants.size() > 1)));
    CHECK_FALSE(e->is_alg());
  }
  // a single-variant INF item is used without a binding (INF-RNG-v1 has one variant)
  CHECK(std::find(need.begin(), need.end(), reg::BindingKey{"INF-RNG-v1", "SPLITMIX64"}) == need.end());
  CHECK(std::find(need.begin(), need.end(), reg::BindingKey{"INF-TIME-v1", "INT64-US"}) == need.end());
  CHECK(reg::check_bindings(r, need).empty());

  struct TableBinding {
    std::string_view id;
    std::string_view variant;
    int bind;   // stands for the BindFn of sim::app::Binding
  };
  std::vector<TableBinding> table;
  for (const auto& k : need) table.push_back(TableBinding{k.id, k.variant, 0});
  CHECK(reg::check_binding_table<TableBinding>(r, table).empty());

  auto missing = need;
  missing.erase(missing.begin());
  CHECK(reg::check_bindings(r, missing).size() == 1);
  auto twice = need;
  twice.insert(twice.begin(), need.front());
  CHECK_FALSE(reg::check_bindings(r, twice).empty());
  auto unsorted = need;
  std::swap(unsorted[0], unsorted[1]);
  CHECK_FALSE(reg::check_bindings(r, unsorted).empty());
  // a binding for an unimplemented variant (implemented = false)
  auto not_built = need;
  not_built.push_back(reg::BindingKey{"MDL-EVL-LOST-v1", "ANGULAR"});
  std::sort(not_built.begin(), not_built.end(), reg::binding_less);
  const auto nb = reg::check_bindings(r, not_built);
  REQUIRE(nb.size() == 1);
  CHECK(nb[0].find("implemented = false") != std::string::npos);
  // a binding of a variant the registry does not have (a retired row of staging.toml)
  auto unknown = need;
  unknown.push_back(reg::BindingKey{"MDL-TRK-GATE-v1", "CHI2"});
  std::sort(unknown.begin(), unknown.end(), reg::binding_less);
  const auto uk = reg::check_bindings(r, unknown);
  REQUIRE(uk.size() == 1);
  CHECK(uk[0].find("no such variant") != std::string::npos);
  auto single_inf = need;
  single_inf.push_back(reg::BindingKey{"INF-HASH-v2", "SHA256-RECORDS"});
  std::sort(single_inf.begin(), single_inf.end(), reg::binding_less);
  CHECK(reg::check_bindings(r, single_inf).size() == 1);
  auto alg = need;
  alg.push_back(reg::BindingKey{"ALG-EDF-v1", "STATIC"});
  std::sort(alg.begin(), alg.end(), reg::binding_less);
  CHECK(reg::check_bindings(r, alg).size() == 1);
}

TEST_CASE("registration table registry checks (CH02 2.7a.2 condition 1)", "[registry][bindings]") {
  const reg::Registry& r = registry();
  const std::string_view ok[] = {"ALG-EDF-v1", "ALG-WMDD-v1"};
  CHECK(reg::check_registered_plugins(r, ok).empty());
  const std::string_view unsorted[] = {"ALG-WMDD-v1", "ALG-EDF-v1"};
  CHECK(reg::check_registered_plugins(r, unsorted).size() == 1);
  const std::string_view unknown[] = {"ALG-EDF-v1", "ALG-EXT-NEW-v1"};
  CHECK(reg::check_registered_plugins(r, unknown).size() == 1);
  const std::string_view deferred[] = {"ALG-QRAM-v1"};
  CHECK(reg::check_registered_plugins(r, deferred).size() == 1);
  const std::string_view withdrawn[] = {"ALG-ELASTIC-v0"};
  CHECK(reg::check_registered_plugins(r, withdrawn).size() == 1);
}

TEST_CASE("embedded config schema: models elements, layers and classes (CH10 10.1.7)", "[registry][embedded]") {
  const sim::serial::TomlValue schema = config_schema();
  // one models.<item_id> element per ACTIVE item with two or more variants
  CHECK(element(schema, "models.INF-CONST-v1") == nullptr);
  CHECK(element(schema, "models.INF-RNG-v1") == nullptr);
  CHECK(element(schema, "models.ALG-QRAM-v1") == nullptr);   // DEFERRED
  const sim::serial::TomlValue* gate = element(schema, "models.MDL-TRK-GATE-v1");
  REQUIRE(gate != nullptr);
  CHECK(gate->find("type")->as_string() == "enum{MODE-UNION, COMBINED, COMMON-MAX}");
  CHECK(gate->find("default")->as_string() == "MODE-UNION");
  CHECK(gate->find("layer")->as_string() == "REFERENCE");
  CHECK(gate->find_path("class.COMBINED")->as_string() == "VALIDATION");
  CHECK(gate->find_path("class.COMMON-MAX")->as_string() == "EXPERIMENTAL");
  CHECK(gate->find_path("class.MODE-UNION") == nullptr);
  // CH10 10.1.7 layer of a models element: EXPERIMENT for an ALG item and for an item with two or more standard
  // variants, REFERENCE for an ORACLE item (never in U) and for an item with one standard variant
  CHECK(element(schema, "models.MDL-RRM-SEARCH-v1")->find("layer")->as_string() == "EXPERIMENT");
  CHECK(element(schema, "models.MDL-RRM-SEARCH-v1")->find("class") == nullptr);
  CHECK(element(schema, "models.ALG-VKB-v1")->find("layer")->as_string() == "EXPERIMENT");
  CHECK(element(schema, "models.MDL-VV-HARNESS-v1")->find("layer")->as_string() == "REFERENCE");
  CHECK(element(schema, "models.MDL-RRM-DECOVH-v1")->find("layer")->as_string() == "REFERENCE");
  // a bare "none" class key may stay undeclared (CH10 10.1.4, 10.1.7)
  CHECK(element(schema, "track_class.*.inherit")->find("optional")->as_bool());
  // campaign rows "(excluded from the hash)" (CH10 10.8.1, 10.8.6) and a string length (10.1.7 "axis.name 64")
  CHECK_FALSE(element(schema, "axis.name")->find("hash")->as_bool());
  CHECK_FALSE(element(schema, "arm.label")->find("hash")->as_bool());
  CHECK(element(schema, "axis.name")->find("len")->as_string() == "0-64");
  CHECK(element(schema, "target.id")->find("range")->as_string() == "[0, 4294967294]");   // 4294967295 is kNoTarget
  int models = 0;
  for (const sim::serial::TomlValue& el : schema.find("element")->as_array()) {
    INFO(el.find("path")->as_string());
    CHECK(el.find("layer") != nullptr);
    if (el.find("scope")->as_string() == "MODELS") {
      const auto& items = el.find("item")->as_array();
      REQUIRE(items.size() == 1);
      if (!reg::is_extension_id(items.front().as_string())) ++models;
    }
  }
  CHECK(models == 33);
  // a structure key with a value class and a string length (CH10 10.1.7 len of "at most N characters")
  const sim::serial::TomlValue* kind = element(schema, "target.kind");
  REQUIRE(kind != nullptr);
  CHECK(kind->find_path("class.AIRCRAFT-RANDOM")->as_string() == "EXPERIMENTAL");
  CHECK(element(schema, "meta.title")->find("len")->as_string() == "0-200");
  CHECK(element(schema, "scenario.min_elev_deg")->find("default")->as_float() == 0.5);   // a REFERENCE structure key
  CHECK(element(schema, "meta.title")->find("files")->as_array().size() == 3);
}

TEST_CASE("embedded schemas (CH02 2.10.2)", "[registry][embedded]") {
  namespace fs = std::filesystem;
  const fs::path root(PILOT_REPO_ROOT_U8);
  const auto files = reg::embedded::schema_files();
  std::vector<std::string> paths;
  for (const auto& f : files) paths.emplace_back(f.path);
  // Every top-level *.toml and *.json file of schemas/ (CH02 2.10.2), in byte order: the one generated file
  // (config.schema.toml, written by tools/registry/gen.py), the three owner files (structure.toml and the two
  // manifest schemas) and those other units add (the CH12 column tables).
  std::vector<std::string> disk_paths;
  for (const auto& e : fs::directory_iterator(root / "schemas")) {
    const fs::path p = e.path();
    if (!e.is_regular_file() || (p.extension() != ".toml" && p.extension() != ".json")) continue;
    const std::u8string name = p.filename().u8string();
    disk_paths.push_back("schemas/" + std::string(name.begin(), name.end()));
  }
  std::sort(disk_paths.begin(), disk_paths.end());
  CHECK(paths == disk_paths);
  for (std::string_view generated : {"schemas/campaign_manifest.schema.json", "schemas/config.schema.toml",
                                     "schemas/manifest.schema.json", "schemas/structure.toml"}) {
    CHECK(std::find(paths.begin(), paths.end(), generated) != paths.end());
  }
  for (const auto& f : files) {
    INFO(f.path);
    std::ifstream in(root / fs::path(std::string(f.path)), std::ios::binary);
    REQUIRE(in);
    const std::string disk((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(bytes_text(f.bytes) == disk);
  }
}
