// SPDX-License-Identifier: MIT
// tests/harness/bindings/scn_common.cpp. See scn_common.hpp.
#include "bindings/scn_common.hpp"

#include <memory>

#include <pharos/plugin_api.hpp>

#include "core/registry/embedded.hpp"
#include "world/scenario/resolver.hpp"

namespace sim::test::tv {

namespace {

namespace cfg = sim::core::config;
namespace fs = std::filesystem;

std::unique_ptr<sim::plugin::IPlugin> no_plugin() { return nullptr; }

sim::plugin::MayChangeMask edf_requires(const sim::plugin::ParamSet& ps) {
  sim::plugin::MayChangeMask m = 0;
  for (std::string_view cls : ps.class_names()) {
    if (!ps.has("k", cls)) continue;
    for (const std::int64_t k : ps.get_int_array("k", cls))
      if (k != ps.class_dwells(cls)) m |= static_cast<sim::plugin::MayChangeMask>(sim::plugin::MayChange::K);
  }
  return m;
}

constexpr sim::plugin::ApiVersion kApi{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};
constexpr sim::plugin::detail::Registration kEdf = {"ALG-EDF-v1", kApi, &no_plugin, &edf_requires,
                                                    &sim::plugin::detail::validate_none};
const sim::plugin::detail::Registration* const kPlugins[] = {&kEdf};

// The S3 options of a run: the embedded schema (X of 10.1.9, member defaults), the tables of C for the load and, in
// the test-hooks build, the case's observer of the generator's candidates.
world::scenario::ScenarioResolverOptions s3_options(const ResolveCase& rc, bool keep_grids) {
  world::scenario::ScenarioResolverOptions o;
  o.version = "tv";
  o.set_list_used = !rc.set.empty();
  o.schema = &embedded_schema();
  o.keep_grids = keep_grids;
#if defined(PHAROS_TEST_HOOKS)
  o.candidates = rc.candidates;
#endif
  return o;
}

const serial::TomlValue& field(const serial::TomlValue& t, std::string_view path) {
  const serial::TomlValue* v = t.find_path(path);
  if (v == nullptr) throw TvError("the resolved tree has no " + std::string(path));
  return *v;
}

}  // namespace

const cfg::Schema& embedded_schema() {
  static const std::optional<cfg::Schema> s = [] {
    std::string err;
    std::optional<cfg::Schema> x = cfg::Schema::load_embedded(&err);
    if (!x) throw TvError("embedded configuration schema: " + err);
    return x;
  }();
  return *s;
}

const sim::core::registry::Registry& embedded_registry() {
  static const std::optional<sim::core::registry::Registry> r = [] {
    sim::core::registry::LoadError err;
    std::optional<sim::core::registry::Registry> x = sim::core::registry::load_embedded_registry(&err);
    if (!x) throw TvError("embedded registry: " + err.path + ": " + err.message);
    return x;
  }();
  return *r;
}

void OverlayFiles::put(const fs::path& p, std::string bytes) { files_[p.lexically_normal()] = std::move(bytes); }

std::optional<std::string> OverlayFiles::read(const fs::path& p) const {
  const auto it = files_.find(p.lexically_normal());
  if (it != files_.end()) return it->second;
  return cfg::DiskFileSource().read(p);
}

const sim::plugin::detail::Registration& edf_stand_in() { return kEdf; }

cfg::RegistrationTable edf_registration() { return kPlugins; }

cfg::ResolveResult resolve_case(const CaseContext& cx, const ResolveCase& rc) {
  const fs::path root = cx.tv.repo_root;
  const fs::path scenario = root / "scenarios" / fs::path(rc.scenario_file + ".toml");
  OverlayFiles files;
  if (rc.scenario) files.put(scenario, *rc.scenario);
  for (const auto& [name, bytes] : rc.presets) files.put(root / "presets" / fs::path(name + ".toml"), bytes);
  cfg::ResolveOptions o;
  o.deploy_root = root;
  o.set_list = rc.set;
  o.campaign_cell = rc.cell;
  o.plugins = rc.plugins;
  return cfg::resolve_config(cfg::ScenarioInput{scenario, std::nullopt}, o, embedded_schema(),
                             rc.registry != nullptr ? *rc.registry : embedded_registry(), files);
}

ScenarioRun resolve_scenario(const CaseContext& cx, const ResolveCase& rc, bool keep_grids) {
  ScenarioRun r;
  r.config = resolve_case(cx, rc);
  r.log = r.config.log;
  if (r.config.config) {
    const cfg::ResolvedConfig& c = *r.config.config;
    const world::scenario::ScenarioResolver resolver(s3_options(rc, keep_grids));
    r.s = resolver.resolve(c, c.master_seed, static_cast<std::uint32_t>(c.run_index), r.log);
  }
  return r;
}

const world::scenario::ResolvedScenario& accepted(const ScenarioRun& r) {
  if (r.s && r.s->ok) return *r.s;
  std::string lines;
  for (const cfg::Message& m : r.log.messages()) lines += m.line() + "; ";
  throw TvError("the scenario did not resolve: " + lines);
}

std::string stage_token(cfg::Stage s) {
  switch (s) {
    case cfg::Stage::kS0: return "S0";
    case cfg::Stage::kS1: return "S1";
    case cfg::Stage::kS2: return "S2";
    case cfg::Stage::kS3: return "S3";
    case cfg::Stage::kCampaign: return "CAMPAIGN";
  }
  return "?";
}

std::int64_t int_field(const serial::TomlValue& t, std::string_view path) {
  const serial::TomlValue& v = field(t, path);
  if (!v.is_int()) throw TvError(std::string(path) + " is not an integer");
  return v.as_int();
}

double real_field(const serial::TomlValue& t, std::string_view path) {
  const serial::TomlValue& v = field(t, path);
  if (!v.is_float()) throw TvError(std::string(path) + " is not a real");
  return v.as_float();
}

const std::string& string_field(const serial::TomlValue& t, std::string_view path) {
  const serial::TomlValue& v = field(t, path);
  if (!v.is_string()) throw TvError(std::string(path) + " is not a string");
  return v.as_string();
}

}  // namespace sim::test::tv
