// SPDX-License-Identifier: MIT
// tests/unit/config/test_plugins.cpp: TV-SCN-017 (layer rules of policy.plugins, CH10 10.2.4, CH08 8.6.2), the S2
// part of CH02 Algorithm 2.6 (S2_CALL, rule 11, validate_of messages), the plug-in order of policy.plugins, and the
// ParamSet / ResolvedConfigView contracts of CH02 2.7.2 with class_dwells.
#include <catch2/catch_test_macros.hpp>

#include <xmmintrin.h>

#include <stdexcept>
#include <string>
#include <vector>

#include "core/config/plugin_views.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;
using sim::plugin::MayChangeMask;
using sim::plugin::ParamSet;
using sim::plugin::detail::Registration;
using sim::serial::Value;

std::unique_ptr<sim::plugin::IPlugin> no_object() { return nullptr; }
MayChangeMask none(const ParamSet&) { return 0; }

// The test executable's registry: the embedded registry, whose layers are used as they are (ALG-EDF-v1
// takes L1 only, CH09 9.1.2), plus what the test registration table adds. The built-in ALG items the table registers
// as stand-ins are marked implemented, and three test plug-ins taking L1, L2 and L3 (CH08 TV-RRM-027) get entries.
// The embedded registry marks ALG-QRAM-v1 DEFERRED. This fixture makes it ACTIVE for TV-SCN-017 case 5.
const reg::Registry& plugin_registry() {
  static const reg::Registry r = fixture_registry([](Value& files) {
    for (std::string_view id : {"ALG-WMDD-v1", "ALG-DM-v1", "ALG-WB-v1", "ALG-QRAM-v1", "ALG-MWMR-v1"}) {
      Value* e = find_entry(files, id);
      REQUIRE(e);
      for (Value& v : e->find("variant")->as_array()) v.set("implemented", Value::boolean(true));
    }
    Value* qram = find_entry(files, "ALG-QRAM-v1");
    qram->set("status", Value::string("ACTIVE"));
    qram->set("used_if", Value::string("plugin ALG-QRAM-v1"));
    const Value wb = *find_entry(files, "ALG-WB-v1");
    for (auto& f : files.as_object()) {
      if (f.name != "registry/alg.toml") continue;
      for (int n = 1; n <= 3; ++n) {
        Value e = wb;
        const std::string id = "ALG-EXT-TL" + std::to_string(n) + "-v1";
        e.set("id", Value::string(id));
        e.set("title", Value::string("Test plug-in taking L" + std::to_string(n)));
        e.set("used_if", Value::string("plugin " + id));
        e.set("layers", Value::array({Value::string("L" + std::to_string(n))}));
        e.set("default_variant", Value::string("TEST"));
        Value v = e.find("variant")->as_array().front();
        v.set("name", Value::string("TEST"));
        v.set("implemented", Value::boolean(true));
        e.set("variant", Value::array({v}));
        e.erase("param");
        f.value.find("entry")->push_back(std::move(e));
      }
    }
  });
  return r;
}

Case plugin_case(std::string list, std::string extra = {}) {
  Case c;
  c.registry = &plugin_registry();
  c.edit = [extra](std::string& s) {
    s += "\n[radar_control]\npolicy_may_change = [\"K\", \"SHED\", \"REJECT\"]\n" + extra;
  };
  c.set_list = {"policy.plugins=" + list};
  return c;
}

std::size_t errors(const Run& r) {
  std::size_t n = 0;
  for (const cfg::Message& m : r.result.log.messages()) n += m.error() ? 1 : 0;
  return n;
}

}  // namespace

TEST_CASE("TV-SCN-017: layer rules of policy.plugins", "[config][plugins][TV-SCN-017]") {
  struct Row {
    std::string list;
    std::string extra;
    std::size_t plugin_errors;
    std::string text;
  };
  const Row rows[] = {
      {R"(["ALG-EDF-v1", "ALG-EXT-TL3-v1"])", "", 0, ""},
      {R"(["ALG-EDF-v1", "ALG-WMDD-v1", "ALG-EXT-TL3-v1"])", "", 0, ""},
      {R"(["ALG-MWMR-v1", "ALG-EXT-TL3-v1"])", "", 0, ""},
      {R"(["ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1", "ALG-EXT-TL3-v1"])", "", 0, ""},
      {R"(["ALG-QRAM-v1", "ALG-EXT-TL3-v1"])", "\n[alg.qram.aircraft]\ngamma = 1.0\nkt_s = 1.0\nkr_m = 0.0\n", 1,
       "layer L3 is taken by ALG-QRAM-v1 and ALG-EXT-TL3-v1. Keep one of these two IDs in policy.plugins."},
      {R"(["ALG-EXT-TL3-v1"])", "", 1, "no plugin takes layer L1. Add one L1 owner, for example ALG-EDF-v1."},
      {R"(["ALG-EDF-v1", "ALG-WB-v1"])", "", 1, "layer L1 is taken by ALG-EDF-v1 and ALG-WB-v1. Keep one of these two IDs in policy.plugins."},
      {R"(["ALG-EDF-v1", "ALG-WMDD-v1", "ALG-DM-v1"])", "", 1, "layer L2 is taken by ALG-WMDD-v1 and ALG-DM-v1. Keep one of these two IDs in policy.plugins."},
  };
  int n = 0;
  for (const Row& row : rows) {
    INFO("case " << ++n << ": " << row.list);
    const Run r = resolve(plugin_case(row.list, row.extra));
    INFO(r.lines());
    CHECK(r.count("CFG_PLUGIN") == row.plugin_errors);
    CHECK(errors(r) == row.plugin_errors);
    if (!row.text.empty()) {
      REQUIRE(r.has("CFG_PLUGIN"));
      CHECK(r.first("CFG_PLUGIN")->text == row.text);
      CHECK(r.first("CFG_PLUGIN")->path == "policy.plugins");
      CHECK(r.first("CFG_PLUGIN")->value == row.list);
    }
    // Cases without ALG-EDF-v1 also drop the base file's alg.edf.aircraft table (10.2.4).
    const bool edf = row.list.find("ALG-EDF-v1") != std::string::npos;
    CHECK(r.count("CFG_INACTIVE_KEY") == (edf ? 0u : 3u));
  }
}

TEST_CASE("TV-SCN-017 on the embedded registry alone (layers of CH09 9.1.2)", "[config][plugins][TV-SCN-017]") {
  const reg::Entry* edf = registry().find("ALG-EDF-v1");
  REQUIRE(edf);
  CHECK(edf->layers == std::vector<std::string>{"L1"});
  // Case 2 without the test plug-in: EDF and an L2 item share no layer; both have code, so nothing is said.
  Case c;
  c.edit = [](std::string& s) { s += "\n[radar_control]\npolicy_may_change = [\"K\", \"SHED\", \"REJECT\"]\n"; };
  c.set_list = {R"(policy.plugins=["ALG-EDF-v1", "ALG-WMDD-v1"])"};
  const Run r = resolve(c);
  INFO(r.lines());
  CHECK(r.count("CFG_PLUGIN") == 0);
  CHECK(r.count("CFG_MODEL_ID") == 0);
  CHECK(errors(r) == 0);
  // Case 7 at M1: ALG-EDF-v1 with the L1 test plug-in.
  const Run l1 = resolve(plugin_case(R"(["ALG-EDF-v1", "ALG-EXT-TL1-v1"])"));
  INFO(l1.lines());
  REQUIRE(l1.count("CFG_PLUGIN") == 1);
  CHECK(l1.first("CFG_PLUGIN")->text == "layer L1 is taken by ALG-EDF-v1 and ALG-EXT-TL1-v1. Keep one of these two IDs in policy.plugins.");
  CHECK(errors(l1) == 1);
}

TEST_CASE("the CH10 10.5.3 plug-in message example", "[config][plugins][TV-SCN-017]") {
  Case c;
  c.registry = &plugin_registry();
  c.edit = [](std::string& s) { replace(s, "[[target]]", "[policy]\nplugins = [\"ALG-EDF-v1\", \"ALG-WB-v1\"]\n\n[[target]]"); };
  const Run r = resolve(c);
  REQUIRE(r.has("CFG_PLUGIN"));
  CHECK(r.first("CFG_PLUGIN")->line() ==
        "E-CFG CFG_PLUGIN scenarios/scn_arc_single.toml:28:1 policy.plugins = [\"ALG-EDF-v1\", \"ALG-WB-v1\"]: "
        "layer L1 is taken by ALG-EDF-v1 and ALG-WB-v1. Keep one of these two IDs in policy.plugins.");
}

TEST_CASE("registration and API version checks of policy.plugins", "[config][plugins]") {
  {
    Case c;
    c.plugins = {};
    const Run r = resolve(c);
    CHECK(r.count("CFG_PLUGIN") == 1);
    CHECK(r.first("CFG_PLUGIN")->text == "ALG-EDF-v1: not registered. Check --list plugins. If this is a local policy, register it and rebuild.");
  }
  {
    // The missing plug-in may be the L1 owner, so its registration is the only finding. An empty list has no owner.
    const Run typo = resolve(plugin_case(R"(["ALG-EDF-v2", "ALG-EXT-TL3-v1"])"));
    INFO(typo.lines());
    REQUIRE(typo.count("CFG_PLUGIN") == 1);
    CHECK(typo.first("CFG_PLUGIN")->text.starts_with("ALG-EDF-v2: not registered. "));
    const Run empty = resolve(plugin_case("[]"));
    INFO(empty.lines());
    REQUIRE(empty.count("CFG_PLUGIN") == 1);
    CHECK(empty.first("CFG_PLUGIN")->text == "no plugin takes layer L1. Add one L1 owner, for example ALG-EDF-v1.");
  }
  {
    static const Registration newer{"ALG-EDF-v1", {SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR + 1}, &no_object, &none,
                                    &sim::plugin::detail::validate_none};
    static const Registration* const table[] = {&newer};
    Case c;
    c.plugins = table;
    const Run r = resolve(c);
    REQUIRE(r.has("CFG_PLUGIN"));
    CHECK(r.first("CFG_PLUGIN")->text == "ALG-EDF-v1: requires plugin API 1.2, host is 1.1");
  }
  {
    // A policy built for an earlier minor version of the host's API.
    static const Registration earlier{"ALG-EDF-v1", {SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR - 1}, &no_object, &none,
                                      &sim::plugin::detail::validate_none};
    static const Registration* const table[] = {&earlier};
    Case c;
    c.plugins = table;
    const Run r = resolve(c);
    INFO(r.lines());
    CHECK(errors(r) == 0);
  }
}

namespace {

MayChangeMask throws(const ParamSet&) { throw std::runtime_error("k = 7,\n5 is the maximum"); }
MayChangeMask throws_without_text(const ParamSet&) { throw 7; }
MayChangeMask changes_mxcsr(const ParamSet&) {
  _mm_setcsr(_mm_getcsr() ^ 0x6000u);  // rounding control bits
  return 0;
}
MayChangeMask changes_mxcsr_and_throws(const ParamSet& p) {
  (void)changes_mxcsr(p);
  throw std::runtime_error("bad table");
}
MayChangeMask changes_mxcsr_and_throws_int(const ParamSet& p) {
  (void)changes_mxcsr(p);
  throw 7;
}
MayChangeMask reads_undeclared(const ParamSet& p) {
  (void)p.get_int(std::string("no_such") + "_key");   // the key is a temporary string
  return static_cast<MayChangeMask>(p.get_int("second_key"));
}
MayChangeMask reads_undeclared_of_class(const ParamSet& p) {
  return static_cast<MayChangeMask>(p.get_int("no_such_key", "aircraft"));
}
MayChangeMask reads_unknown_class(const ParamSet& p) { return static_cast<MayChangeMask>(p.class_dwells("no_class")); }
MayChangeMask reads_long_key(const ParamSet& p) {
  return static_cast<MayChangeMask>(p.get_int("\xC3\xA9" + std::string(200, 'k')));
}
sim::plugin::PluginCheck bad_message(const ParamSet&, const sim::plugin::ResolvedConfigView&) {
  return {{std::string("non-ASCII \xC3\xA9")}, {}};
}
sim::plugin::PluginCheck long_message(const ParamSet&, const sim::plugin::ResolvedConfigView&) {
  return {{std::string(200, 'e'), std::string(201, 'e')}, {}};
}
sim::plugin::PluginCheck messages(const ParamSet&, const sim::plugin::ResolvedConfigView& v) {
  sim::plugin::PluginCheck c;
  c.warnings = {"w1", "w2"};
  if (v.get_int("radar.max_dwells_per_look") == 5) c.errors = {"e1"};
  return c;
}
sim::plugin::PluginCheck reads_unreadable(const ParamSet&, const sim::plugin::ResolvedConfigView& v) {
  (void)v.get_int("run.end_us");
  return {};
}
sim::plugin::PluginCheck reads_optional(const ParamSet&, const sim::plugin::ResolvedConfigView& v) {
  (void)v.get_int("policy.admission_defer_max_us");   // readable, without a default
  return {};
}
sim::plugin::PluginCheck reads_view_first(const ParamSet& p, const sim::plugin::ResolvedConfigView& v) {
  (void)v.get_int("run.end_us");
  (void)p.get_int("no_such_key");
  return {};
}
sim::plugin::PluginCheck reads_params_first(const ParamSet& p, const sim::plugin::ResolvedConfigView& v) {
  (void)p.get_int("no_such_key");
  (void)v.get_int("run.end_us");
  return {};
}

Run with_edf(const Registration& r) {
  static const Registration* table[1];
  table[0] = &r;
  Case c;
  c.plugins = table;
  return resolve(c);
}

}  // namespace

TEST_CASE("S2_CALL turns exceptions, MXCSR changes and access violations into CFG_PLUGIN", "[config][plugins]") {
  const auto v0 = &sim::plugin::detail::validate_none;
  // The control bits. The flags of earlier calculations in the other bits are not part of the rule.
  constexpr unsigned kControl = 0xFFC0u;
  const unsigned before = _mm_getcsr() & kControl;
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &throws, v0}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: requires_may_change_of threw: k = 7,?5 is the maximum");
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &throws_without_text, v0}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: requires_may_change_of threw");
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &changes_mxcsr, v0}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: requires_may_change_of changed MXCSR");
  CHECK((_mm_getcsr() & kControl) == before);  // restored
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &reads_undeclared, v0}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: requires_may_change_of access: no_such_key is absent, not readable or has another type");
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &reads_undeclared_of_class, v0}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: requires_may_change_of access: aircraft.no_such_key is absent, not readable or has another type");
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &reads_unknown_class, v0}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: requires_may_change_of access: track_class.no_class.dwells is absent, not readable or has another "
        "type");
  // The two bytes of U+00E9 become '?', and the key is cut to 120 characters that end with "...".
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &reads_long_key, v0}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: requires_may_change_of access: ??" + std::string(115, 'k') +
            "... is absent, not readable or has another type");
  const Run r = with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &none, &reads_unreadable});
  CHECK(r.first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: validate_of access: run.end_us is absent, not readable or has another type");
  CHECK(r.first("CFG_PLUGIN")->path == "alg.edf");
  // The scenario leaves this setting out.
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &none, &reads_optional}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: validate_of access: policy.admission_defer_max_us is absent, not readable or has another type");
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &none, &reads_view_first}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: validate_of access: run.end_us is absent, not readable or has another type");
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &none, &reads_params_first}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: validate_of access: no_such_key is absent, not readable or has another type");
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &none, &bad_message}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: validate_of message has a character outside printable ASCII");
  CHECK(with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &none, &long_message}).first("CFG_PLUGIN")->text ==
        "ALG-EDF-v1: validate_of message is longer than 200 bytes");
  const Run m = with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &none, &messages});
  INFO(m.lines());
  REQUIRE(m.result.log.messages().size() == 3);
  // Equal sort keys keep the generation order of CH10 10.5.3: the warnings, then the errors.
  CHECK(m.result.log.messages()[0].line() == "W-PLGRULE CFG_PLUGIN_RULE registry alg.edf = -: ALG-EDF-v1: w1");
  CHECK(m.result.log.messages()[1].text == "ALG-EDF-v1: w2");
  CHECK(m.result.log.messages()[2].line() == "E-CFG CFG_PLUGIN_RULE registry alg.edf = -: ALG-EDF-v1: e1");
}

TEST_CASE("S2_CALL restores MXCSR after an exception of any type", "[config][plugins]") {
  const auto v0 = &sim::plugin::detail::validate_none;
  const unsigned before = _mm_getcsr();
  const Run a = with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &changes_mxcsr_and_throws, v0});
  const unsigned after_exception = _mm_getcsr();
  _mm_setcsr(before);
  const Run b = with_edf({"ALG-EDF-v1", {1, 0}, &no_object, &changes_mxcsr_and_throws_int, v0});
  const unsigned after_int = _mm_getcsr();
  _mm_setcsr(before);
  // The control bits. The flags of earlier calculations in the other bits are not part of the rule.
  CHECK((after_exception & 0xFFC0u) == (before & 0xFFC0u));
  CHECK((after_int & 0xFFC0u) == (before & 0xFFC0u));
  CHECK(a.first("CFG_PLUGIN")->text == "ALG-EDF-v1: requires_may_change_of threw: bad table");
  CHECK(b.first("CFG_PLUGIN")->text == "ALG-EDF-v1: requires_may_change_of threw");
}

TEST_CASE("rule 11: requires_may_change_of outside radar_control.policy_may_change", "[config][plugins]") {
  Case c;
  c.edit = [](std::string& s) {
    replace(s, "dwells = 2 ", "dwells = 1 ");
    s += "\n[radar_control]\npolicy_may_change = []\n";
  };
  const Run r = resolve(c);
  INFO(r.lines());
  REQUIRE(r.count("CFG_COMBINATION") == 1);
  CHECK(r.first("CFG_COMBINATION")->path == "radar_control.policy_may_change");
  // The CH10 10.5.2 rule 11 text with the missing tokens in enumeration order.
  CHECK(r.first("CFG_COMBINATION")->text == "ALG-EDF-v1 requires K, which radar_control.policy_may_change does not allow");
  c.edit = [](std::string& s) {
    replace(s, "dwells = 2 ", "dwells = 1 ");
    s += "\n[radar_control]\npolicy_may_change = [\"K\"]\n";
  };
  const Run ok = resolve(c);
  INFO(ok.lines());
  CHECK(ok.result.log.messages().empty());
}

TEST_CASE("policy.plugins is written in plug-in order (CH10 10.2.4)", "[config][plugins]") {
  Case a = plugin_case(R"(["ALG-WMDD-v1", "ALG-EDF-v1"])");
  Case b = plugin_case(R"(["ALG-EDF-v1", "ALG-WMDD-v1"])");
  const Run ra = resolve(a), rb = resolve(b);
  INFO(ra.lines());
  REQUIRE(ra.result.config);
  REQUIRE(rb.result.config);
  CHECK(ra.result.config->plugins == std::vector<std::string>{"ALG-EDF-v1", "ALG-WMDD-v1"});
  CHECK(ra.result.config->config_hash == rb.result.config->config_hash);
}

TEST_CASE("ParamSet of C: plug-in keys, class keys, class_dwells and access violations", "[config][plugins]") {
  const Run r = resolve(Case{});
  REQUIRE(r.result.config);
  const auto& c = *r.result.config;
  const cfg::ConfigParamSet p(c.tree, schema(), "edf", c.classes);
  CHECK_FALSE(p.has("band_eval"));  // an internal constant of ALG-EDF-v1, no plug-in key (CH09 9.2)
  CHECK_FALSE(p.violated());
  CHECK(p.has("k", "aircraft"));
  CHECK_FALSE(p.has("k"));
  const auto k = p.get_int_array("k", "aircraft");
  REQUIRE(k.size() == 1);
  CHECK(k[0] == 2);
  CHECK(p.get_float_array("band_edges_m", "aircraft")[0] == 0.0);
  CHECK(p.class_dwells("aircraft") == 2);
  CHECK_FALSE(p.violated());
  REQUIRE(p.class_names().size() == 1);
  CHECK(p.class_names()[0] == "aircraft");
  CHECK(p.get_int("k", "aircraft") == 0);  // another type
  CHECK(p.violated());
  p.clear();
  CHECK(p.class_dwells("fighter") == 0);  // a class outside class_names()
  CHECK(p.violated());
  p.clear();
  CHECK(p.get_int_array("k").empty());  // has() is false
  CHECK(p.violated());
}

TEST_CASE("ResolvedConfigView of C: readable sections only (CH02 2.7.2)", "[config][plugins]") {
  const Run r = resolve(Case{});
  REQUIRE(r.result.config);
  const auto& c = *r.result.config;
  const cfg::ConfigView v(c.tree, schema(), c.classes);
  CHECK(v.has("radar.max_dwells_per_look"));
  CHECK(v.get_int("radar.max_dwells_per_look") == 5);
  CHECK(v.has("track_class.aircraft.dwells"));
  CHECK(v.has("alg.edf.aircraft.period_us"));
  CHECK(v.has("models.MDL-RAD-LOOKCOMB-v1"));
  CHECK(v.get_string("models.MDL-RAD-LOOKCOMB-v1") == "NCI");
  CHECK_FALSE(v.has("models.MDL-SCN-ARC-v1"));
  CHECK_FALSE(v.has("models.INF-CONFIG-v1"));
  CHECK_FALSE(v.has("policy.name"));
  CHECK_FALSE(v.has("run.end_us"));
  CHECK_FALSE(v.has("evaluation.misassoc_count"));
  CHECK_FALSE(v.has("radar"));  // a table
  const auto plugins = v.get_string_array("policy.plugins");
  REQUIRE(plugins.size() == 1);
  CHECK(plugins[0] == "ALG-EDF-v1");
  CHECK_FALSE(v.violated());
  CHECK(v.get_int("run.end_us") == 0);
  CHECK(v.violated());
  CHECK(cfg::ConfigView::readable("site.lat_deg"));
  CHECK_FALSE(cfg::ConfigView::readable("target_model.aircraft.rise_us"));
}
