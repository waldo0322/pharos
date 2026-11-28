// SPDX-License-Identifier: MIT
// tests/harness/bindings/bind_scn.cpp. Bindings of the CH10 test vectors that the configuration unit answers:
// TV-SCN-001 (H_cfg with the exclusion set of the embedded configuration schema), TV-SCN-002 (number text of serial
// and std::to_chars), TV-SCN-003 (the five resolution layers), TV-SCN-012 (stages S0 - S3 of the configuration and
// scenario resolvers on edits of SCN-ARC-SINGLE), TV-SCN-016 (single-waveform rule and default look combination),
// TV-SCN-017 (layer rules of policy.plugins with the test plug-ins) and TV-SCN-018 (exploratory flags of the standard
// ladder files). Keys: the docstring of tools/python/ch10/tv_emit.py.
#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "bindings/bindings.hpp"
#include "bindings/scn_common.hpp"
#include "core/config/exploratory.hpp"
#include "core/config/hash.hpp"
#include "core/config/layers.hpp"
#include "core/config/messages.hpp"
#include "core/config/path.hpp"
#include "core/config/plugin_views.hpp"
#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "core/serial/number.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::test::tv {

namespace {

namespace cfg = sim::core::config;
namespace fs = std::filesystem;

serial::TomlValue parse_or_throw(const std::string& text) {
  serial::TomlParseResult r = serial::parse_toml(text);
  if (!r.ok()) throw TvError("TOML input: " + std::string(r.issues.front().rule) + " " + r.issues.front().detail);
  return std::move(r.root);
}

std::string text_of(const serial::NumberText& t) {
  if (!t.ok) throw TvError("number formatting refused a finite input");
  return std::string(t.buf, t.len);
}

void scn_001(const CaseContext& cx, Actuals& out) {
  const serial::TomlValue tree = parse_or_throw(cx.in.str("toml"));
  const std::vector<std::string> x = cfg::hash_exclusions(embedded_schema());   // X of CH10 10.1.9
  out.str("jcs", cfg::canonical_json(tree, x));
  out.str("h_cfg", cfg::config_hash(tree, x));
}

void scn_002(const CaseContext& cx, Actuals& out) {
  if (cx.in.str("op") == "int") {
    std::string j;
    const serial::WriteResult w = serial::write_jcs(serial::to_json(serial::TomlValue::integer(cx.in.i64("n"))), j);
    if (!w.ok()) throw TvError("JCS refused an integer");
    out.str("jcs", j);
    return;
  }
  const double x = cx.in.f64("x");
  out.str("jcs", text_of(serial::format_jcs_number(x)));
  std::array<char, 64> buf{};
  const std::to_chars_result r = std::to_chars(buf.data(), buf.data() + buf.size(), x);   // CH10 10.1.8 rule 4
  if (r.ec != std::errc()) throw TvError("std::to_chars failed");
  out.str("to_chars", std::string(buf.data(), r.ptr));
  const std::string toml = text_of(serial::format_toml_float(x));
  out.str("toml", toml);
  const serial::TomlValue again = parse_or_throw("x = " + toml + "\n");
  const serial::TomlValue* v = again.find("x");
  const double want = x == 0.0 ? 0.0 : x;   // -0.0 is written as 0.0 (10.1.8)
  out.boolean("toml_roundtrip", v != nullptr && v->is_float() && std::bit_cast<std::uint64_t>(v->as_float()) ==
                                                                        std::bit_cast<std::uint64_t>(want));
}

// The other built-in policies the TV-SCN-017 rows list and the test plug-ins require nothing at S2.
sim::plugin::MayChangeMask nothing_required(const sim::plugin::ParamSet&) { return 0; }

std::unique_ptr<sim::plugin::IPlugin> no_plugin() { return nullptr; }

using sim::plugin::detail::Registration;
constexpr sim::plugin::ApiVersion kApi{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};

constexpr Registration kOthers[] = {
    {"ALG-WMDD-v1", kApi, &no_plugin, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-DM-v1", kApi, &no_plugin, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-WB-v1", kApi, &no_plugin, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-MWMR-v1", kApi, &no_plugin, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-EXT-TL1-v1", kApi, &no_plugin, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-EXT-TL2-v1", kApi, &no_plugin, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-EXT-TL3-v1", kApi, &no_plugin, &nothing_required, &sim::plugin::detail::validate_none},
};
const Registration* const kTestPlugins[] = {&edf_stand_in(), &kOthers[0], &kOthers[1], &kOthers[2],
                                            &kOthers[3], &kOthers[4], &kOthers[5], &kOthers[6]};

sim::serial::Value* find_entry(sim::serial::Value& files, std::string_view id) {
  for (sim::serial::Member& f : files.as_object()) {
    sim::serial::Value* entries = f.value.find("entry");
    if (entries == nullptr || !entries->is_array()) continue;
    for (sim::serial::Value& e : entries->as_array()) {
      const sim::serial::Value* x = e.find("id");
      if (x != nullptr && x->is_string() && x->as_string() == id) return &e;
    }
  }
  throw TvError("embedded registry: no entry " + std::string(id));
}

// The registry of the TV-SCN-017 test program (CH14 14.1.2): the embedded registry plus one entry per test plug-in,
// each taking one layer (CH08 TV-RRM-027), with the fields of ALG-WB-v1 and one implemented variant TEST.
const sim::core::registry::Registry& test_plugin_registry() {
  static const std::optional<sim::core::registry::Registry> r = [] {
    const std::span<const std::uint8_t> bytes = sim::core::registry::embedded::registry_jcs();
    sim::serial::JsonParseResult parsed =
        sim::serial::parse_json(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    if (!parsed.ok) throw TvError("embedded registry JSON: " + parsed.error.message);
    sim::serial::Value& files = parsed.value;
    const sim::serial::Value wb = *find_entry(files, "ALG-WB-v1");
    for (sim::serial::Member& f : files.as_object()) {
      if (f.name != "registry/alg.toml") continue;
      for (int n = 1; n <= 3; ++n) {
        sim::serial::Value e = wb;
        const std::string id = "ALG-EXT-TL" + std::to_string(n) + "-v1";
        e.set("id", sim::serial::Value::string(id));
        e.set("title", sim::serial::Value::string("Test plug-in taking L" + std::to_string(n)));
        e.set("used_if", sim::serial::Value::string("plugin " + id));
        e.set("layers", sim::serial::Value::array({sim::serial::Value::string("L" + std::to_string(n))}));
        e.set("default_variant", sim::serial::Value::string("TEST"));
        sim::serial::Value v = e.find("variant")->as_array().front();
        v.set("name", sim::serial::Value::string("TEST"));
        v.set("implemented", sim::serial::Value::boolean(true));
        e.set("variant", sim::serial::Value::array({v}));
        e.erase("param");
        f.value.find("entry")->push_back(std::move(e));
      }
    }
    std::string out;
    if (!sim::serial::write_jcs(files, out).ok()) throw TvError("test registry: JCS refused");
    sim::core::registry::LoadError err;
    std::optional<sim::core::registry::Registry> x =
        sim::core::registry::Registry::from_jcs(out, sim::hash::to_hex(sim::hash::sha256(out)), &err);
    if (!x) throw TvError("test registry: " + err.path + ": " + err.message);
    return x;
  }();
  return *r;
}

// The rule tokens of all messages in byte order, and the stage and class of each.
void messages_of(const cfg::ValidationLog& log, Actuals& out, bool with_stages, bool with_classes) {
  std::vector<std::tuple<std::string, std::string, std::string>> msgs;
  for (const cfg::Message& m : log.messages()) msgs.emplace_back(m.rule, stage_token(m.stage), m.severity);
  std::sort(msgs.begin(), msgs.end());
  std::vector<std::string> rules, stages, classes;
  for (const auto& [rule, stage, severity] : msgs) {
    rules.push_back(rule);
    stages.push_back(stage);
    classes.push_back(severity);
  }
  out.strs("rules", rules);
  if (with_stages) out.strs("stages", stages);
  if (with_classes) out.strs("classes", classes);
}

const serial::TomlValue& probe_of(const cfg::ResolveResult& r, const std::string& path) {
  if (!r.config) throw TvError("the configuration did not resolve, so " + path + " cannot be read");
  const serial::TomlValue* v = r.config->find(path);
  if (v == nullptr) throw TvError("the resolved configuration has no " + path);
  return *v;
}

// Campaign cell values written as --set arguments (path=value, CH10 10.1.3).
cfg::CampaignCell cell_of(const std::vector<std::string>& values) {
  cfg::CampaignCell c;
  for (const std::string& v : values) {
    cfg::ParsedSet p = cfg::parse_set(v);
    if (!p.has_equals || !p.issues.empty()) throw TvError("cell value " + v + " is no path=value");
    c.values.push_back(std::move(p.assignment));
  }
  return c;
}

void scn_003(const CaseContext& cx, Actuals& out) {
  ResolveCase rc;
  rc.scenario = cx.in.str("scenario");
  for (const serial::TomlMember& m : cx.in.raw("presets").as_table()) {
    if (!m.value.is_string()) throw TvError("presets." + m.key + " is not a string");
    rc.presets.emplace_back(m.key, m.value.as_string());
  }
  rc.cell = cell_of(cx.in.strs("cell"));
  rc.set = cx.in.strs("set");
  const cfg::ResolveResult r = resolve_case(cx, rc);
  out.set("pfa_lin", probe_of(r, "radar_control.pfa_lin"));
  out.set("weight", probe_of(r, "track_class.aircraft.weight"));
  out.set("dwells", probe_of(r, "track_class.aircraft.dwells"));
  out.set("band_edges_m", probe_of(r, "alg.edf.aircraft.band_edges_m"));
  out.set("period_us", probe_of(r, "alg.edf.aircraft.period_us"));
  out.set("k", probe_of(r, "alg.edf.aircraft.k"));
}

ResolveCase arc_single_case(const CaseContext& cx) {
  const fs::path root = cx.tv.repo_root;
  ResolveCase rc;
  rc.scenario = cx.in.str("scenario");
  for (const serial::TomlMember& m : cx.in.raw("presets_append").as_table()) {
    if (!m.value.is_string()) throw TvError("presets_append." + m.key + " is not a string");
    rc.presets.emplace_back(m.key, cx.tv.repo_file("presets/" + m.key + ".toml") + m.value.as_string());
  }
  rc.set = cx.in.strs("set");
  return rc;
}

// Every stage of CH10 Algorithm 10.1: S3 follows when S0 - S2 found no E-CFG.
void scn_012(const CaseContext& cx, Actuals& out) {
  const ScenarioRun r = resolve_scenario(cx, arc_single_case(cx));
  messages_of(r.log, out, cx.in.boolean("stages"), cx.in.boolean("classes"));
  const std::string& probe = cx.in.str("probe");
  if (!probe.empty()) out.set("probe_value", probe_of(r.config, probe));
}

void scn_016(const CaseContext& cx, Actuals& out) {
  const cfg::ResolveResult r = resolve_case(cx, arc_single_case(cx));
  messages_of(r.log, out, true, false);
  const std::vector<std::string> probes = cx.in.strs("probes");
  if (probes.empty()) return;
  serial::TomlArray values;
  for (const std::string& p : probes) values.push_back(probe_of(r, p));
  out.set("probe_values", serial::TomlValue::array(std::move(values)));
}

void scn_017(const CaseContext& cx, Actuals& out) {
  ResolveCase rc;
  rc.scenario = cx.in.str("scenario");
  rc.set = cx.in.strs("set");
  rc.registry = &test_plugin_registry();
  rc.plugins = kTestPlugins;
  messages_of(resolve_case(cx, rc).log, out, true, false);
}

void scn_018(const CaseContext& cx, Actuals& out) {
  ResolveCase rc;
  rc.scenario_file = cx.in.str("scenario_file");
  const std::vector<std::string> cell = cx.in.strs("cell");
  if (!cell.empty()) rc.cell = cell_of(cell);
  rc.set = cx.in.strs("set");
  const cfg::ResolveResult r = resolve_case(cx, rc);
  if (!r.config) {
    std::string lines;
    for (const cfg::Message& m : r.log.messages()) lines += m.line() + "; ";
    throw TvError("the configuration did not resolve: " + lines);
  }
  out.boolean("exploratory", r.config->exploratory.exploratory());
  std::vector<std::string> reasons;
  for (const cfg::ExploratoryReason x : r.config->exploratory.reasons()) reasons.emplace_back(cfg::reason_token(x));
  out.strs("reasons", reasons);
}

constexpr std::array<Binding, 7> kScn = {{
    {"TV-SCN-001", Runner::kEngine, scn_001},
    {"TV-SCN-002", Runner::kEngine, scn_002},
    {"TV-SCN-003", Runner::kEngine, scn_003},
    {"TV-SCN-012", Runner::kEngine, scn_012},
    {"TV-SCN-016", Runner::kEngine, scn_016},
    {"TV-SCN-017", Runner::kTests, scn_017},
    {"TV-SCN-018", Runner::kEngine, scn_018},
}};

}  // namespace

std::span<const Binding> scn_bindings() { return kScn; }

}  // namespace sim::test::tv
