// SPDX-License-Identifier: MIT
// tests/unit/config/config_test_util.cpp: see config_test_util.hpp.
#include "unit/config/config_test_util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>

#include "core/config/plugin_views.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "core/serial/jcs.hpp"

namespace cfgtest {
namespace {

using sim::plugin::MayChangeMask;
using sim::plugin::ParamSet;
using sim::plugin::detail::Registration;

std::unique_ptr<sim::plugin::IPlugin> no_object() { return nullptr; }

// CH09 9.1.3 with class_dwells (CH02 2.7.2): K when a band k differs from the declared dwells of its class.
MayChangeMask edf_requires(const ParamSet& ps) {
  const auto* cps = dynamic_cast<const cfg::ConfigParamSet*>(&ps);
  MayChangeMask m = 0;
  for (std::string_view cls : ps.class_names()) {
    if (!ps.has("k", cls)) continue;
    const std::int64_t dwells = cps != nullptr ? cps->class_dwells(cls) : 0;
    for (std::int64_t k : ps.get_int_array("k", cls)) {
      if (k != dwells) m |= static_cast<MayChangeMask>(sim::plugin::MayChange::K);
    }
  }
  return m;
}

MayChangeMask nothing_required(const ParamSet&) { return 0; }

constexpr sim::plugin::ApiVersion kApi{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};

const Registration kRegs[] = {
    {"ALG-EDF-v1", kApi, &no_object, &edf_requires, &sim::plugin::detail::validate_none},
    {"ALG-WMDD-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-DM-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-WB-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-QRAM-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-MWMR-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-VKB-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-EXT-TL1-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-EXT-TL2-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-EXT-TL3-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
};
const Registration* const kRegTable[] = {&kRegs[0], &kRegs[1], &kRegs[2], &kRegs[3], &kRegs[4],
                                         &kRegs[5], &kRegs[6], &kRegs[7], &kRegs[8], &kRegs[9]};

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

reg::Registry fixture_registry(const std::function<void(sim::serial::Value&)>& edit) {
  const auto bytes = reg::embedded::registry_jcs();
  const std::string_view jcs(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  auto parsed = sim::serial::parse_json(jcs);
  REQUIRE(parsed.ok);
  edit(parsed.value);
  std::string out;
  REQUIRE(sim::serial::write_jcs(parsed.value, out).ok());
  reg::LoadError err;
  auto r = reg::Registry::from_jcs(out, sim::hash::to_hex(sim::hash::sha256(out)), &err);
  INFO(err.path << ": " << err.message);
  REQUIRE(r.has_value());
  return std::move(*r);
}

sim::serial::Value* find_entry(sim::serial::Value& files, std::string_view id) {
  for (auto& f : files.as_object()) {
    sim::serial::Value* entries = f.value.find("entry");
    if (entries == nullptr || !entries->is_array()) continue;
    for (sim::serial::Value& e : entries->as_array()) {
      const sim::serial::Value* x = e.find("id");
      if (x != nullptr && x->is_string() && x->as_string() == id) return &e;
    }
  }
  return nullptr;
}

fs::path repo_root() { return fs::path(PILOT_REPO_ROOT_U8); }

std::string read_text(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  REQUIRE(in.good());
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

fs::path scenario_path(std::string_view name) {
  return repo_root() / "scenarios" / fs::path(std::string(name) + ".toml");
}

void MemoryFiles::put(const fs::path& p, std::string bytes) { files_[p.lexically_normal()] = std::move(bytes); }

std::optional<std::string> MemoryFiles::read(const fs::path& p) const {
  const auto it = files_.find(p.lexically_normal());
  if (it != files_.end()) return it->second;
  return cfg::DiskFileSource().read(p);
}

cfg::RegistrationTable test_plugins() { return kRegTable; }

std::vector<std::string> Run::rules() const {
  std::vector<std::string> out;
  for (const cfg::Message& m : result.log.messages()) out.push_back(m.rule);
  return out;
}

std::string Run::lines() const {
  std::string s;
  for (const cfg::Message& m : result.log.messages()) s += m.line() + "\n";
  return s;
}

bool Run::has(std::string_view rule) const { return first(rule) != nullptr; }

const cfg::Message* Run::first(std::string_view rule) const {
  for (const cfg::Message& m : result.log.messages()) {
    if (m.rule == rule) return &m;
  }
  return nullptr;
}

std::size_t Run::count(std::string_view rule) const { return result.log.count(rule); }

Run resolve(const Case& c) {
  MemoryFiles files;
  const fs::path sp = scenario_path(c.scenario);
  std::string bytes = read_text(sp);
  if (c.edit) c.edit(bytes);
  files.put(sp, bytes);
  for (const auto& [name, b] : c.presets) files.put(repo_root() / "presets" / fs::path(name + ".toml"), b);
  cfg::ResolveOptions o;
  o.deploy_root = repo_root();
  o.set_list = c.set_list;
  o.campaign_cell = c.cell;
  o.master_seed = c.seed;
  o.plugins = c.plugins;
  o.allow_unknown_keys = c.allow_unknown;
  const cfg::ScenarioInput in{sp, std::nullopt};
  return Run{cfg::resolve_config(in, o, c.schema != nullptr ? *c.schema : schema(),
                                 c.registry != nullptr ? *c.registry : registry(), files)};
}

void replace(std::string& s, std::string_view from, std::string_view to) {
  const auto at = s.find(from);
  INFO("missing: " << from);
  REQUIRE(at != std::string::npos);
  s.replace(at, from.size(), to);
}

}  // namespace cfgtest
