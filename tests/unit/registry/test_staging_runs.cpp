// SPDX-License-Identifier: MIT
// tests/unit/registry/test_staging_runs.cpp: the staging list (tools/registry/staging.toml, CH02 2.8.3) against the
// code of the tree, through the real embedded registry and the real resolver.
// - Every plug-in the tree builds is registerable, its ALG entry has its variants implemented, every ALG entry
//   without a plug-in has none, and its metadata equals its registry entry (CH02 2.7a.2 conditions 1 - 7).
// - Every scenario file of scenarios/ and every cell of the shipped campaigns resolves through stages
//   S0 - S3 (CH10 Algorithm 10.1) with no E-CFG.
// The registration table is the one the product's (generated/plugin_table.cpp) holds: every plug-in built here, in
// ALG ID byte order.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "core/config/plugin_views.hpp"
#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/bindings.hpp"
#include "core/registry/ids.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/toml_tree.hpp"
#include "world/scenario/resolver.hpp"

extern const sim::plugin::detail::Registration sim_reg_dm;
extern const sim::plugin::detail::Registration sim_reg_edf;
extern const sim::plugin::detail::Registration sim_reg_hpedf;
extern const sim::plugin::detail::Registration sim_reg_mwmr;
extern const sim::plugin::detail::Registration sim_reg_tb;
extern const sim::plugin::detail::Registration sim_reg_vkb;
extern const sim::plugin::detail::Registration sim_reg_wb;
extern const sim::plugin::detail::Registration sim_reg_wedd;
extern const sim::plugin::detail::Registration sim_reg_wmdd;

namespace {

namespace cfg = sim::core::config;
namespace reg = sim::core::registry;
namespace scn = sim::world::scenario;
namespace pl = sim::plugin;
namespace fs = std::filesystem;
using sim::serial::TomlValue;

constexpr std::string_view kVersion = "0.0.0-pilot";

// ALG ID byte order (CH02 2.7a.2 condition 1).
const pl::detail::Registration* const kTable[] = {&sim_reg_dm,  &sim_reg_edf, &sim_reg_hpedf,
                                                  &sim_reg_mwmr, &sim_reg_tb,  &sim_reg_vkb,
                                                  &sim_reg_wb,  &sim_reg_wedd, &sim_reg_wmdd};

fs::path repo_root() { return fs::path(PILOT_REPO_ROOT_U8); }

// A path from UTF-8 text (never through the ANSI code page, CH02 2.10.4).
fs::path u8path(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string read_bytes(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  REQUIRE(in.good());
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string file_name(const fs::path& p) {
  const std::u8string n = p.filename().u8string();
  return std::string(n.begin(), n.end());
}

std::vector<fs::path> toml_files(const fs::path& dir) {
  std::vector<fs::path> out;
  for (const auto& e : fs::directory_iterator(dir)) {
    if (e.is_regular_file() && e.path().extension() == ".toml") out.push_back(e.path());
  }
  std::sort(out.begin(), out.end());
  return out;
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

// ------------------------------------------------------------------------------------------ plug-in metadata

struct Decl {
  std::string key, type, unit, default_value, range;
  pl::ParamScope scope;
  friend bool operator==(const Decl&, const Decl&) = default;
};

// CH08 8.6.4: the ParamDecl canonical form of a registry parameter of the entry with short name s.
Decl canonical(const reg::Param& p, const std::string& s) {
  Decl d;
  const std::string prefix = "alg." + s + ".";
  REQUIRE(p.key.starts_with(prefix));
  d.key = p.key.substr(prefix.size());
  d.scope = p.scope == reg::Scope::kClass ? pl::ParamScope::CLASS : pl::ParamScope::PLUGIN;
  if (d.scope == pl::ParamScope::CLASS) d.key = d.key.substr(d.key.find('.') + 1);   // the <class> segment goes
  d.type = p.type;
  d.unit = p.unit == "-" ? "" : p.unit;
  if (p.default_value) REQUIRE(sim::serial::write_jcs(sim::serial::to_json(*p.default_value), d.default_value).ok());
  d.range = p.range;
  return d;
}

std::vector<Decl> registry_decls(const reg::Entry& e) {
  std::vector<Decl> out;
  const std::string s = reg::short_name(e.id);
  for (const reg::Param& p : e.params) out.push_back(canonical(p, s));
  std::sort(out.begin(), out.end(), [](const Decl& a, const Decl& b) {
    return std::tie(a.key, a.scope) < std::tie(b.key, b.scope);   // key bytes, PLUGIN before CLASS
  });
  return out;
}

std::vector<Decl> meta_decls(const pl::PluginMeta& m) {
  std::vector<Decl> out;
  for (const pl::ParamDecl& p : m.params) {
    out.push_back(Decl{std::string(p.key), std::string(p.type), std::string(p.unit), std::string(p.default_value),
                       std::string(p.range), p.scope});
  }
  return out;
}

pl::LayerMask layer_mask(const reg::Entry& e) {
  pl::LayerMask m = 0;
  for (const std::string& l : e.layers) {
    if (l == "L1") m |= static_cast<pl::LayerMask>(pl::Layer::L1);
    else if (l == "L2") m |= static_cast<pl::LayerMask>(pl::Layer::L2);
    else if (l == "L3") m |= static_cast<pl::LayerMask>(pl::Layer::L3);
  }
  return m;
}

// The ParamSet of the registry defaults (condition 6): every plug-in-scope parameter with an unconditional default,
// typed by its registry type (CH10 10.1.7: int64, float64, bool, string, enum{...} and one-level arrays of them).
void set_defaults(cfg::ConfigParamSet& ps, const reg::Entry& e) {
  const std::string prefix = "alg." + reg::short_name(e.id) + ".";
  for (const reg::Param& p : e.params) {
    if (!p.default_value || p.scope == reg::Scope::kClass) continue;
    INFO(p.key << " : " << p.type);
    const std::string key = p.key.substr(prefix.size());
    const TomlValue& v = *p.default_value;
    if (!p.type.starts_with("array<")) {
      if (v.is_int()) ps.set_int(key, v.as_int());
      else if (v.is_float()) ps.set_float(key, v.as_float());
      else if (v.is_bool()) ps.set_bool(key, v.as_bool());
      else if (v.is_string()) ps.set_string(key, v.as_string());
      else FAIL("scalar default that is no scalar");
      continue;
    }
    REQUIRE(v.is_array());
    const sim::serial::TomlArray& a = v.as_array();
    if (p.type == "array<int64>") {
      std::vector<std::int64_t> x;
      for (const TomlValue& y : a) x.push_back(y.as_int());
      ps.set_int_array(key, std::move(x));
    } else if (p.type == "array<float64>") {
      std::vector<double> x;
      for (const TomlValue& y : a) x.push_back(y.as_float());
      ps.set_float_array(key, std::move(x));
    } else if (p.type == "array<bool>") {
      std::vector<bool> x;
      for (const TomlValue& y : a) x.push_back(y.as_bool());
      ps.set_bool_array(key, x);
    } else {   // array<string>, array<enum{...}>
      std::vector<std::string> x;
      for (const TomlValue& y : a) x.push_back(y.as_string());
      ps.set_string_array(key, std::move(x));
    }
  }
}

bool printable_ascii(std::string_view s) {
  return std::all_of(s.begin(), s.end(), [](char c) { return c >= 0x20 && c <= 0x7E; });
}

// ------------------------------------------------------------------------------------------ resolution

struct Outcome {
  cfg::ValidationLog log;                  // S0 - S3 messages, sorted
  std::optional<scn::ResolvedScenario> s;  // present when S0 - S2 had no E-CFG and S3 ran
  bool s3_ok() const { return s.has_value() && s->ok; }
  std::set<std::pair<std::string, std::string>> errors() const {
    std::set<std::pair<std::string, std::string>> out;
    for (const cfg::Message& m : log.messages()) {
      if (m.error()) out.emplace(m.rule, m.path);
    }
    return out;
  }
  std::string lines() const {
    std::string out;
    for (const cfg::Message& m : log.messages()) out += m.line() + "\n";
    return out;
  }
};

Outcome resolve(const fs::path& scenario, cfg::ResolveOptions o, bool run_s3) {
  o.deploy_root = repo_root();
  o.plugins = kTable;
  Outcome out;
  cfg::ResolveResult c =
      cfg::resolve_config(cfg::ScenarioInput{scenario, std::nullopt}, o, schema(), registry(), cfg::DiskFileSource());
  out.log = std::move(c.log);
  if (c.config && run_s3) {
    scn::ScenarioResolverOptions so;
    so.version = std::string(kVersion);
    so.set_list_used = !o.set_list.empty();
    so.schema = &schema();
    const scn::ScenarioResolver resolver(so);
    const cfg::ResolvedConfig& rc = *c.config;
    out.s = resolver.resolve(rc, rc.master_seed, static_cast<std::uint32_t>(rc.run_index), out.log);
  }
  out.log.sort();
  return out;
}

// ------------------------------------------------------------------------------------------ campaign cells

// One cell of a campaign file (CH10 10.8.2, EQ-10-020): arm first, then the axes in file order, last axis fastest;
// layer L4 is campaign.set + the arm's set + one value of every axis.
struct Cell {
  std::int64_t index = 0;
  std::string label;
  std::vector<cfg::Assignment> values;
  // Stage S3 runs for this cell. A group-count axis (target_group[...].count) only scales the generator's work and
  // takes no part in the variant decisions (CH02 2.8.3: U does not depend on count), so S3 runs at its smallest and
  // largest value only; every cell goes through S0 - S2.
  bool s3 = true;
};

void add_set_list(const TomlValue* list, std::vector<cfg::Assignment>& out) {
  if (list == nullptr) return;
  REQUIRE(list->is_array());
  for (const TomlValue& item : list->as_array()) {
    const TomlValue* key = item.find("key");
    const TomlValue* value = item.find("value");
    REQUIRE(key != nullptr);
    REQUIRE(value != nullptr);
    out.push_back(cfg::Assignment{key->as_string(), *value});
  }
}

std::vector<Cell> expand_cells(const TomlValue& campaign) {
  struct Dim {
    std::vector<std::string> labels;
    std::vector<std::vector<cfg::Assignment>> values;
    bool count_axis = false;
  };
  std::vector<Dim> dims;
  if (const TomlValue* arms = campaign.find("arm")) {
    Dim d;
    for (const TomlValue& arm : arms->as_array()) {
      d.labels.push_back(arm.find("name")->as_string());
      d.values.emplace_back();
      add_set_list(arm.find("set"), d.values.back());
    }
    dims.push_back(std::move(d));
  }
  if (const TomlValue* axes = campaign.find("axis")) {
    for (const TomlValue& axis : axes->as_array()) {
      Dim d;
      const TomlValue* key = axis.find("key");
      const TomlValue* keys = axis.find("keys");
      REQUIRE((key != nullptr) != (keys != nullptr));
      d.count_axis = key != nullptr && key->as_string().starts_with("target_group[") &&
                     key->as_string().ends_with("].count");
      for (const TomlValue& v : axis.find("values")->as_array()) {
        std::vector<cfg::Assignment> a;
        std::string label;
        if (key != nullptr) {
          a.push_back(cfg::Assignment{key->as_string(), v});
        } else {
          REQUIRE(v.as_array().size() == keys->as_array().size());
          for (std::size_t q = 0; q < v.as_array().size(); ++q) {
            a.push_back(cfg::Assignment{keys->as_array()[q].as_string(), v.as_array()[q]});
          }
        }
        for (const cfg::Assignment& x : a) {
          std::string text;
          REQUIRE(sim::serial::append_toml_value(text, x.value));
          label += (label.empty() ? "" : ", ") + x.path + " = " + text;
        }
        d.labels.push_back(label);
        d.values.push_back(std::move(a));
      }
      dims.push_back(std::move(d));
    }
  }
  std::vector<cfg::Assignment> common;
  add_set_list(campaign.find_path("campaign.set"), common);
  std::int64_t n = 1;
  for (const Dim& d : dims) n *= static_cast<std::int64_t>(d.values.size());
  std::vector<Cell> cells;
  for (std::int64_t nu = 0; nu < n; ++nu) {
    Cell c;
    c.index = nu;
    c.values = common;
    std::vector<std::size_t> at(dims.size());
    std::int64_t rest = nu;
    for (std::size_t l = dims.size(); l-- > 0;) {
      const auto size = static_cast<std::int64_t>(dims[l].values.size());
      at[l] = static_cast<std::size_t>(rest % size);
      rest /= size;
    }
    for (std::size_t l = 0; l < dims.size(); ++l) {
      c.label += (l == 0 ? "" : " | ") + dims[l].labels[at[l]];
      c.values.insert(c.values.end(), dims[l].values[at[l]].begin(), dims[l].values[at[l]].end());
      if (dims[l].count_axis && at[l] != 0 && at[l] + 1 != dims[l].values.size()) c.s3 = false;
    }
    cells.push_back(std::move(c));
  }
  return cells;
}

}  // namespace

TEST_CASE("staging: every built plug-in is registerable and matches its registry entry (CH02 2.7a.2)",
          "[registry][staging]") {
  const reg::Registry& r = registry();
  std::vector<std::string_view> ids;
  for (const pl::detail::Registration* x : kTable) ids.push_back(x->alg_id);
  CHECK(reg::check_registered_plugins(r, ids).empty());   // condition 1, ACTIVE ALG entries
  // A built-in ALG entry has implemented variants exactly when a plug-in of the tree registers it, and then every
  // variant of the entry is one the plug-in runs (each of these plug-ins takes all variants of its item in init()).
  // An extension entry (ALG-EXT-) of a user's copy has its plug-in outside this table (CH02 2.7a.5).
  for (const reg::Entry& e : r.entries()) {
    if (!e.is_alg() || e.status != reg::Status::kActive || reg::is_extension_id(e.id)) continue;
    INFO(e.id);
    const bool registered = std::find(ids.begin(), ids.end(), e.id) != ids.end();
    for (const reg::Variant& v : e.variants) {
      INFO(v.name);
      CHECK(v.implemented == registered);
    }
  }
  for (const pl::detail::Registration* x : kTable) {
    INFO(x->alg_id);
    const reg::Entry* e = r.find(x->alg_id);
    REQUIRE(e != nullptr);
    const std::unique_ptr<pl::IPlugin> p = x->factory();   // made once, init() not called (CH02 2.7a.2)
    REQUIRE(p != nullptr);
    const pl::PluginMeta& m = p->meta();
    // condition 2
    CHECK(m.alg_id == x->alg_id);
    CHECK(m.api_required.major == x->api.major);
    CHECK(m.api_required.minor == x->api.minor);
    CHECK(m.api_required.major == SIM_PLUGIN_API_MAJOR);
    // condition 3
    CHECK(e->find_variant(m.variant) != nullptr);
    // condition 4: byte equality in the CH08 8.6.4 order
    const std::vector<Decl> want = registry_decls(*e);
    const std::vector<Decl> got = meta_decls(m);
    REQUIRE(got.size() == want.size());
    for (std::size_t i = 0; i < want.size(); ++i) {
      INFO(want[i].key);
      CHECK(got[i] == want[i]);
    }
    // condition 5
    CHECK(m.layers != 0);
    CHECK(m.layers == layer_mask(*e));
    // condition 6
    cfg::ConfigParamSet defaults;
    set_defaults(defaults, *e);
    CHECK(x->requires_may_change_of(defaults) == m.requires_may_change);
    CHECK_FALSE(defaults.violated());
    // condition 7
    CHECK(m.admission_release_rule.size() <= 200);
    CHECK(printable_ascii(m.admission_release_rule));
  }
}

TEST_CASE("staging: every built-in policy list of CH09 9.1.2 with code passes stage S2 with the embedded registry",
          "[registry][staging]") {
  // SCN-ARC-SINGLE with the may-change list of TV-SCN-017, so that no requires_may_change (rule 11) is refused: one
  // L1 item alone or with one L2 item, and the composite ALG-MWMR-v1 alone.
  const fs::path arc = repo_root() / "scenarios" / "scn_arc_single.toml";
  const std::string_view l1[] = {"ALG-EDF-v1", "ALG-VKB-v1", "ALG-WB-v1"};
  const std::string_view l2[] = {"", "ALG-DM-v1", "ALG-HPEDF-v1", "ALG-TB-v1", "ALG-WEDD-v1", "ALG-WMDD-v1"};
  std::vector<std::string> lists;
  for (std::string_view a : l1) {
    for (std::string_view b : l2) {
      lists.push_back("[\"" + std::string(a) + "\"" + (b.empty() ? "" : ", \"" + std::string(b) + "\"") + "]");
    }
  }
  lists.emplace_back("[\"ALG-MWMR-v1\"]");
  for (const std::string& list : lists) {
    INFO(list);
    cfg::ResolveOptions o;
    o.set_list = {"policy.plugins=" + list, R"(radar_control.policy_may_change=["K", "SHED", "REJECT"])"};
    const Outcome out = resolve(arc, o, false);
    INFO(out.lines());
    CHECK(out.errors().empty());
  }
  // ALG-QRAM-v1 is DEFERRED (CH09 9.5): it is no item of U (CH10 10.1.6a) and the build registers no plug-in for it, so
  // the list names an unregistered ID (CFG_PLUGIN "<id>: not registered", CH10 10.2.4, CH02 Algorithm 2.6).
  cfg::ResolveOptions o;
  o.set_list = {R"(policy.plugins=["ALG-QRAM-v1"])"};
  const Outcome qram = resolve(arc, o, false);
  INFO(qram.lines());
  CHECK(qram.errors().contains({"CFG_PLUGIN", "policy.plugins"}));
  CHECK_FALSE(qram.errors().contains({"CFG_MODEL_ID", "models.ALG-QRAM-v1"}));
}

TEST_CASE("staging: every scenario file resolves through stages S0 - S3 with the embedded registry",
          "[registry][staging]") {
  const std::vector<fs::path> files = toml_files(repo_root() / "scenarios");
  REQUIRE(files.size() >= 11);
  for (const fs::path& f : files) {
    const std::string name = file_name(f);
    INFO(name);
    const Outcome o = resolve(f, cfg::ResolveOptions{}, true);
    INFO(o.lines());
    CHECK(o.errors().empty());
    CHECK(o.s3_ok());
  }
}

TEST_CASE("staging: every shipped campaign resolves through stages S0 - S3 with the embedded registry",
          "[registry][staging]") {
  struct ShippedCampaign {
    const char* name;
    std::size_t cells;
    std::size_t s3;
    std::string_view sha256;
  };
  constexpr ShippedCampaign shipped[] = {
      {"blair96_all.toml", 6, 6, "1b95dd7c95703d3e7a7a9a5099d1e96e4f8a2bbe6950ac2739f5b26970d4fb6d"},
      {"exp_load_ladder.toml", 90, 18, "3b13552cc0ba2c936ea65ab40b9a6fde315924424694347862586b1e49f79376"},
      {"perf_reference.toml", 90, 18, "1ccc5df9dcf915b6dd3a9a326a7e21cf632b08660d0a87fbd68bcd16e2504891"},
      {"exp_alg_ladder_paper.toml", 30, 12, "65ff93ad3aad77380d68226e8a38470562c42f99e18a19e10f72fca54108f83b"},
      {"exp_alg_sched_paper.toml", 30, 12, "48a103345a3fe4ab41461391450402d604e460e5c815b1d17cee2f6c2e0ce82f"}};
  for (const auto& [name, expected_cells, expected_s3, sha256] : shipped) {
    INFO(name);
    const fs::path f = repo_root() / "campaigns" / name;
    REQUIRE(fs::is_regular_file(f));
    const std::string bytes = read_bytes(f);
    CHECK(sim::hash::to_hex(sim::hash::sha256(bytes)) == sha256);
    const sim::serial::TomlParseResult parsed = sim::serial::parse_toml(bytes);
    REQUIRE(parsed.ok());
    const TomlValue& campaign = parsed.root;
    REQUIRE(campaign.find_path("meta.kind") != nullptr);
    CHECK(campaign.find_path("meta.kind")->as_string() == "CAMPAIGN");
    const fs::path dir = f.parent_path();
    const fs::path base = (dir / u8path(campaign.find_path("campaign.base")->as_string())).lexically_normal();
    const TomlValue* r0 = campaign.find_path("campaign.run_index_base");
    const auto cells = expand_cells(campaign);
    CHECK(cells.size() == expected_cells);
    std::size_t s3_cells = 0;
    for (const Cell& c : cells) {
      INFO("cell " << c.index << ": " << c.label);
      cfg::ResolveOptions o;
      o.campaign_cell = cfg::CampaignCell{c.index, c.values};
      o.master_seed = campaign.find_path("campaign.master_seed")->as_int();
      o.run_index = r0 != nullptr ? r0->as_int() : 0;
      const Outcome out = resolve(base, o, c.s3);
      INFO(out.lines());
      CHECK(out.errors().empty());
      if (c.s3) {
        CHECK(out.s3_ok());
        ++s3_cells;
      }
    }
    CHECK(s3_cells == expected_s3);
  }
}
