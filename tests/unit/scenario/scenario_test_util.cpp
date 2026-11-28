// SPDX-License-Identifier: MIT
// tests/unit/scenario/scenario_test_util.cpp: see scenario_test_util.hpp.
#include "unit/scenario/scenario_test_util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>
#include <map>

#include <pharos/plugin_api.hpp>

#include "core/config/plugin_views.hpp"
#include "core/registry/embedded.hpp"
#include "core/serial/toml_tree.hpp"

namespace scntest {
namespace {

using sim::plugin::MayChangeMask;
using sim::plugin::ParamSet;
using sim::plugin::detail::Registration;

std::unique_ptr<sim::plugin::IPlugin> no_object() { return nullptr; }

// ALG-EDF-v1 stand-in for S2 (CH09 9.1.3): K when a band k differs from the declared dwells of its class.
MayChangeMask edf_requires(const ParamSet& ps) {
  const auto* cps = dynamic_cast<const cfg::ConfigParamSet*>(&ps);
  MayChangeMask m = 0;
  for (std::string_view cls : ps.class_names()) {
    if (!ps.has("k", cls)) continue;
    const std::int64_t dwells = cps != nullptr ? cps->class_dwells(cls) : 0;
    for (std::int64_t k : ps.get_int_array("k", cls))
      if (k != dwells) m |= static_cast<MayChangeMask>(sim::plugin::MayChange::K);
  }
  return m;
}

constexpr sim::plugin::ApiVersion kApi{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};
const Registration kRegs[] = {{"ALG-EDF-v1", kApi, &no_object, &edf_requires, &sim::plugin::detail::validate_none}};
const Registration* const kRegTable[] = {&kRegs[0]};

}  // namespace

const cfg::Schema& schema() {
  static const cfg::Schema s = [] {
    std::string err;
    auto x = cfg::Schema::load_embedded(&err);
    INFO(err);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return s;
}

const reg::Registry& embedded_registry() {
  static const reg::Registry r = [] {
    reg::LoadError err;
    auto x = reg::load_embedded_registry(&err);
    INFO(err.path << ": " << err.message);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return r;
}

fs::path repo_root() { return fs::path(PILOT_REPO_ROOT_U8); }

std::string read_text(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  REQUIRE(in.good());
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

fs::path scenario_path(std::string_view name) { return repo_root() / "scenarios" / fs::path(std::string(name) + ".toml"); }

void replace(std::string& s, std::string_view from, std::string_view to) {
  const auto at = s.find(from);
  INFO("missing: " << from);
  REQUIRE(at != std::string::npos);
  s.replace(at, from.size(), to);
}

namespace {

class MemoryFiles final : public cfg::FileSource {
 public:
  void put(const fs::path& p, std::string bytes) { files_[p.lexically_normal()] = std::move(bytes); }
  std::optional<std::string> read(const fs::path& p) const override {
    const auto it = files_.find(p.lexically_normal());
    if (it != files_.end()) return it->second;
    return cfg::DiskFileSource().read(p);
  }

 private:
  std::map<fs::path, std::string> files_;
};

Result run(const Case& c, const fs::path& sp, std::string bytes) {
  MemoryFiles files;
  files.put(sp, std::move(bytes));
  cfg::ResolveOptions o;
  o.deploy_root = repo_root();
  o.set_list = c.set_list;
  o.master_seed = c.seed;
  o.run_index = c.run;
  o.plugins = kRegTable;
  Result r;
  r.config = cfg::resolve_config(cfg::ScenarioInput{sp, std::nullopt}, o, schema(),
                                 c.registry != nullptr ? *c.registry : embedded_registry(), files);
  r.log = r.config.log;
  if (r.config.config) {
    scn::ScenarioResolverOptions so;
    so.version = std::string(kVersion);
    so.set_list_used = !c.set_list.empty();
    so.schema = &schema();
    so.keep_grids = c.keep_grids;
    so.base_edf = c.base_edf;
    const scn::ScenarioResolver resolver(so);
    const cfg::ResolvedConfig& rc = *r.config.config;
    r.s = resolver.resolve(rc, rc.master_seed, static_cast<std::uint32_t>(rc.run_index), r.log, c.cancel);
  }
  return r;
}

}  // namespace

Result resolve(const Case& c) {
  const fs::path sp = scenario_path(c.scenario);
  std::string bytes;
  if (c.bytes) {
    bytes = *c.bytes;
  } else {
    bytes = read_text(sp);
    if (c.edit) c.edit(bytes);
  }
  return run(c, sp, std::move(bytes));
}

Result reresolve(const Result& first, const Case& c) {
  REQUIRE(first.s.has_value());
  const fs::path sp = repo_root() / "out" / "scenario.resolved.toml";
  Case again = c;
  again.set_list.clear();
  again.seed.reset();
  again.run.reset();
  return run(again, sp, scn::full_file_text(*first.s, kVersion));
}

Result resolve_bytes(std::string bytes, bool keep_grids, std::vector<std::string> set_list) {
  Case c;
  c.scenario = "scn_vv_unit";
  c.bytes = std::move(bytes);
  c.keep_grids = keep_grids;
  c.set_list = std::move(set_list);
  return resolve(c);
}

void add_presets(std::string& s, std::string_view presets) {
  if (presets.empty()) return;
  replace(s, "purpose = \"EXPERIMENT\"\n", "purpose = \"EXPERIMENT\"\npresets = " + std::string(presets) + "\n");
}

void arc_pd_level(std::string& s, bool keep_range) {
  replace(s, "cue_range_rule = \"DECLARED\"  # the registry default is PD-LEVEL\ncue_range_m = 200_000.0\n",
          std::string("cue_range_rule = \"PD-LEVEL\"\ncue_pd = 0.9\n") + (keep_range ? "cue_range_m = 200_000.0\n" : ""));
}

std::string arc_base(std::string_view presets, std::string_view models, std::string_view scenario) {
  std::string s = read_text(scenario_path("scn_arc_single"));
  s = s.substr(0, s.find("[[target]]"));
  add_presets(s, presets);
  if (!models.empty()) replace(s, "[models]\n", std::string("[models]\n") + std::string(models));
  s += "[scenario]\nmin_elev_deg = 0.5\n" + std::string(scenario) + "\n";
  return s;
}

GroupText::GroupText()
    : kv_{{"name", "\"ac\""},
          {"kind", "\"AIRCRAFT\""},
          {"count", "4"},
          {"spawn_us", "[0, 60_000_000]"},
          {"slant_range_m", "[20_000.0, 100_000.0]"},
          {"bearing_max_deg", "60.0"},
          {"alt_m", "[790.0, 4570.0]"},
          {"speed_mps", "[251.0, 457.0]"},
          {"course_spread_deg", "45.0"},
          {"rcs_mean_m2", "1.0"},
          {"maneuver", "\"NONE\""},
          {"cue_range_rule", "\"DECLARED\""},
          {"cue_range_m", "200_000.0"}} {}

GroupText& GroupText::set(std::string_view key, std::string_view value) {
  for (auto& [k, v] : kv_) {
    if (k == key) {
      v = std::string(value);
      return *this;
    }
  }
  kv_.emplace_back(std::string(key), std::string(value));
  return *this;
}

GroupText& GroupText::drop(std::string_view key) {
  std::erase_if(kv_, [key](const auto& p) { return p.first == key; });
  return *this;
}

std::string GroupText::text() const {
  std::string s = "[[target_group]]\n";
  for (const auto& [k, v] : kv_) s += k + " = " + v + "\n";
  return s + "\n";
}

GroupText point_group(std::int64_t count) {
  return GroupText()
      .set("name", "\"pt\"")
      .set("count", std::to_string(count))
      .set("spawn_us", "[0, 0]")
      .set("slant_range_m", "[50_000.0, 50_000.0]")
      .set("bearing_max_deg", "0.001")
      .set("alt_m", "[3000.0, 3000.0]")
      .set("speed_mps", "[300.0, 300.0]")
      .set("course_spread_deg", "0.0");
}

std::string straight_target(std::string_view name, double x_m, double y_m, double course_deg, std::string_view extra) {
  const auto num = [](double v) {
    std::string out;
    REQUIRE(sim::serial::append_toml_value(out, sim::serial::TomlValue::real(v)));
    return out;
  };
  return "[[target]]\nname = \"" + std::string(name) +
         "\"\nkind = \"AIRCRAFT-SEGMENTS\"\nrcs_mean_m2 = 1.0\ncue_range_rule = \"DECLARED\"\ncue_range_m = 200_000.0\n"
         "segments.x0_m = " + num(x_m) +
         "\nsegments.y0_m = " + num(y_m) + "\nsegments.alt_m = 3000.0\nsegments.speed_mps = 250.0\n"
         "segments.course_deg = " + num(course_deg) + "\n" + std::string(extra) + "\n\n";
}

std::vector<std::string> Result::rules() const {
  std::vector<std::string> out;
  for (const cfg::Message& m : log.messages()) out.push_back(m.rule);
  return out;
}

std::string Result::lines() const {
  std::string out;
  for (const cfg::Message& m : log.messages()) out += m.line() + "\n";
  return out;
}

const cfg::Message* Result::first(std::string_view rule) const {
  for (const cfg::Message& m : log.messages())
    if (m.rule == rule) return &m;
  return nullptr;
}

}  // namespace scntest
