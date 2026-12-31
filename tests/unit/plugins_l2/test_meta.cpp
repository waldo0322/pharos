// SPDX-License-Identifier: MIT
// tests/unit/plugins_l2/test_meta.cpp: metadata and registration of the four L2 plug-ins against the registry of the
// build, as the start self-check of CH02 2.7a.2 compares them (conditions 2 - 7; condition 1 is the table order).
// Condition 4 builds the CH08 8.6.4 ParamDecl canonical form of every registry parameter here, independently of the
// plug-in sources; the same conversion reproduces ALG-EDF-v1's params and the TV-RRM-031 rows. Also: the CH09 9.1.2,
// 9.1.3 and 9.1.6 table values, the citation keys of CH08 8.6.4, the registry classes of the variants, keys and
// enumeration values, the metadata after init (CH08 8.6.5), and a scan of the plug-in sources for what REQ-ALG-001
// and REQ-ALG-002 forbid.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <ostream>
#include <string>
#include <tuple>
#include <vector>

#include "core/registry/ids.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/toml_tree.hpp"
#include "plugins/dm/dm.hpp"
#include "plugins/hpedf/hpedf.hpp"
#include "plugins/wedd/wedd.hpp"
#include "plugins/wmdd/wmdd.hpp"
#include "unit/plugins_l2/l2_test_util.hpp"

using namespace l2test;
namespace reg = sim::core::registry;

namespace {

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

struct Decl {
  std::string key, type, unit, default_value, range;
  pl::ParamScope scope;
  friend bool operator==(const Decl&, const Decl&) = default;
};

std::string scope_text(pl::ParamScope s) { return s == pl::ParamScope::PLUGIN ? "PLUGIN" : "CLASS"; }

std::ostream& operator<<(std::ostream& os, const Decl& d) {
  return os << '{' << d.key << " | " << d.type << " | " << d.unit << " | " << d.default_value << " | " << d.range
            << " | " << scope_text(d.scope) << '}';
}

// CH08 8.6.4: the canonical ParamDecl of one registry parameter of the entry with configuration prefix s.
Decl canonical(const reg::Param& p, std::string_view s) {
  Decl d;
  const std::string prefix = "alg." + std::string(s) + ".";
  REQUIRE(p.key.rfind(prefix, 0) == 0);
  d.key = p.key.substr(prefix.size());
  d.scope = p.scope == reg::Scope::kClass ? pl::ParamScope::CLASS : pl::ParamScope::PLUGIN;
  if (d.scope == pl::ParamScope::CLASS) d.key = d.key.substr(d.key.find('.') + 1);   // the <class> segment goes
  d.type = p.type;
  d.unit = p.unit == "-" ? "" : p.unit;
  if (p.default_value) {
    REQUIRE(sim::serial::write_jcs(sim::serial::to_json(*p.default_value), d.default_value).ok());
  }
  d.range = p.range;
  return d;
}

std::vector<Decl> canonical_params(const reg::Entry& e) {
  std::vector<Decl> out;
  const std::string s = reg::config_prefix(e.id);
  for (const reg::Param& p : e.params) out.push_back(canonical(p, s));
  std::sort(out.begin(), out.end(), [](const Decl& a, const Decl& b) {
    return std::tie(a.key, a.scope) < std::tie(b.key, b.scope);   // key bytes, PLUGIN (0) before CLASS (1)
  });
  return out;
}

std::vector<Decl> meta_params(const pl::PluginMeta& m) {
  std::vector<Decl> out;
  for (const pl::ParamDecl& p : m.params)
    out.push_back(Decl{std::string(p.key), std::string(p.type), std::string(p.unit), std::string(p.default_value),
                       std::string(p.range), p.scope});
  return out;
}

pl::LayerMask layers_of(const reg::Entry& e) {
  pl::LayerMask m = 0;
  for (const std::string& l : e.layers) {
    if (l == "L1") m |= static_cast<pl::LayerMask>(pl::Layer::L1);
    if (l == "L2") m |= static_cast<pl::LayerMask>(pl::Layer::L2);
    if (l == "L3") m |= static_cast<pl::LayerMask>(pl::Layer::L3);
  }
  return m;
}

// The ParamSet of the registry defaults (self-check condition 6): every parameter with an unconditional default.
Params default_params(const reg::Entry& e) {
  Params ps;
  const std::string s = reg::config_prefix(e.id);
  for (const reg::Param& p : e.params) {
    if (!p.default_value || p.scope == reg::Scope::kClass) continue;
    const std::string key = p.key.substr(("alg." + s + ".").size());
    const sim::serial::TomlValue& v = *p.default_value;
    if (v.is_int()) ps.set_int(key, v.as_int());
    else if (v.is_float()) ps.set_float(key, v.as_float());
    else if (v.is_bool()) ps.set_bool(key, v.as_bool());
    else if (v.is_string()) ps.set_string(key, v.as_string());
    else FAIL("default of " << p.key << " has a type the four L2 plug-ins do not use");
  }
  return ps;
}

bool printable_ascii(std::string_view s) {
  return std::all_of(s.begin(), s.end(), [](char c) { return c >= 0x20 && c <= 0x7E; });
}

struct Expect {
  std::string_view id, short_name, variant;
  pl::L2Mode mode;
  std::size_t params;
  std::vector<std::string> citations;
};
const Expect kExpect[] = {
    {"ALG-DM-v1", "DM", "INVERSE-DEADLINE", pl::L2Mode::KEY, 0, {"leung1982complexity"}},
    {"ALG-HPEDF-v1", "HPEDF", "CONTINUOUS", pl::L2Mode::SELECT, 6, {"li2020task"}},
    {"ALG-WEDD-v1", "WEDD", "PERIODIC", pl::L2Mode::KEY, 1, {"kanet2004weighted"}},
    {"ALG-WMDD-v1", "WMDD", "PERIODIC", pl::L2Mode::KEY, 0, {"kanet2004weighted", "jeong2023beam"}},
};

}  // namespace

TEST_CASE("The canonical ParamDecl conversion reproduces ALG-EDF-v1 and the TV-RRM-031 rows", "[policies_l2][meta]") {
  const reg::Entry* e = registry().find("ALG-EDF-v1");
  REQUIRE(e != nullptr);
  const auto want = canonical_params(*e);
  const auto obj = sim_reg_edf.factory();
  CHECK(meta_params(obj->meta()) == want);
  // TV-RRM-031 (CH08 8.16.2): the params order band_edges_m, k, period_us (all CLASS), the rows of period_us (also
  // its C++ initialisation form) and k.
  REQUIRE(want.size() == 3);
  CHECK(want[0].key == "band_edges_m");
  CHECK(want[0].scope == pl::ParamScope::CLASS);
  CHECK(want[1] == Decl{"k", "array<int64>", "", "", "[1, 5]", pl::ParamScope::CLASS});
  CHECK(want[2] == Decl{"period_us", "array<int64>", "us", "", "[100000, 10000000]", pl::ParamScope::CLASS});
}

TEST_CASE("Start self-check conditions 2 - 7 of CH02 2.7a.2 for the four L2 plug-ins", "[policies_l2][meta]") {
  // Condition 1: the registration table of the build is in strict ALG ID byte order.
  const auto table = built_plugins();
  for (std::size_t i = 1; i < table.size(); ++i) CHECK(table[i - 1]->alg_id < table[i]->alg_id);
  for (const Expect& x : kExpect) {
    INFO(x.id);
    const pl::detail::Registration* r = built(x.id);
    REQUIRE(r != nullptr);
    const reg::Entry* e = registry().find(x.id);
    REQUIRE(e != nullptr);
    CHECK(e->status == reg::Status::kActive);
    const std::unique_ptr<pl::IPlugin> obj = r->factory();
    const pl::PluginMeta& m = obj->meta();
    // 2. ALG ID and API version equal the registration.
    CHECK(m.alg_id == r->alg_id);
    CHECK(m.api_required.major == r->api.major);
    CHECK(m.api_required.minor == r->api.minor);
    CHECK(r->api.major == SIM_PLUGIN_API_MAJOR);
    CHECK(r->api.minor <= SIM_PLUGIN_API_MINOR);
    // 3. The variant before init is one of the entry's variants: the default variant (CH08 8.6.5).
    CHECK(e->find_variant(m.variant) != nullptr);
    CHECK(m.variant == e->default_variant);
    CHECK(m.variant == x.variant);
    // 4. params equal the canonical form of the entry's parameters, in key byte order.
    const auto want = canonical_params(*e);
    CHECK(meta_params(m) == want);
    CHECK(want.size() == x.params);
    // 5. layers are not empty and equal the entry's layers.
    CHECK(m.layers != 0);
    CHECK(m.layers == layers_of(*e));
    // 6. requires_may_change_of of the registry defaults equals the metadata value.
    const Params defaults = default_params(*e);
    CHECK(r->requires_may_change_of(defaults) == m.requires_may_change);
    CHECK_FALSE(defaults.violated());
    // 7. admission_release_rule is printable ASCII of at most 200 bytes.
    CHECK(printable_ascii(m.admission_release_rule));
    CHECK(m.admission_release_rule.size() <= 200);
    // CH09 9.1.2, 9.1.3, 9.1.6 values.
    CHECK(m.short_name == x.short_name);
    CHECK(m.layers == static_cast<pl::LayerMask>(pl::Layer::L2));
    CHECK(m.l2_mode == x.mode);
    CHECK(m.requires_may_change == 0);
    CHECK_FALSE(m.reads_class_meta);
    CHECK_FALSE(m.uses_rng);
    CHECK(m.decision_kinds.empty());
    CHECK(m.counters.empty());
    CHECK(m.admission_release_rule.empty());
    // CH08 8.6.4 citations: the bibliography key of each registry citation (the part before the first comma), registry
    // order, each key once.
    std::vector<std::string> want_citations;
    for (const std::string& rc : e->citations) {
      const std::string key = rc.substr(0, rc.find(','));
      if (std::find(want_citations.begin(), want_citations.end(), key) == want_citations.end())
        want_citations.push_back(key);
    }
    std::vector<std::string> got_citations;
    for (std::string_view c : m.citations) {
      CHECK(reg::is_citation(c));
      got_citations.emplace_back(c);
    }
    CHECK(got_citations == want_citations);
    CHECK(got_citations == x.citations);
    // Registry classes (CH00 0.6.3): the only variant of each item is standard; of the parameters only the value
    // PLAIN of alg.wedd.negative is experimental (CH09 9.3.6).
    REQUIRE(e->variants.size() == 1);
    CHECK(e->variants[0].cls == reg::VariantClass::kStandard);
    for (const reg::Param& p : e->params) {
      INFO(p.key);
      CHECK(p.key_class == reg::VariantClass::kStandard);
      for (const reg::ValueClass& vc : p.value_classes) {
        CHECK(p.key == "alg.wedd.negative");
        CHECK(vc.value == "PLAIN");
        CHECK(vc.cls == reg::VariantClass::kExperimental);
      }
    }
    // The interface of the declared layer only; no validate_of (the default validate_none is registered).
    CHECK(obj->l1() == nullptr);
    CHECK(obj->l2() != nullptr);
    CHECK(obj->l3() == nullptr);
    CHECK(r->validate_of == &pl::detail::validate_none);
  }
}

TEST_CASE("Metadata after init: variant from InitContext, other fields unchanged (CH08 8.6.5)", "[policies_l2][meta]") {
  for (const Expect& x : kExpect) {
    INFO(x.id);
    const pl::detail::Registration* r = built(x.id);
    REQUIRE(r != nullptr);
    const std::unique_ptr<pl::IPlugin> obj = r->factory();
    const std::string before_short(obj->meta().short_name);
    const std::size_t before_params = obj->meta().params.size();
    // The variant string is valid only during init (CH08 8.6.4): the plug-in must keep its own copy, so overwriting
    // the context's string afterwards must not change the metadata.
    Params ps;
    MockInit ctx{std::string(x.variant)};
    obj->init(ctx, ps);
    ctx.variant.assign(ctx.variant.size(), 'x');
    CHECK(obj->meta().variant == x.variant);
    CHECK(obj->meta().short_name == before_short);
    CHECK(obj->meta().params.size() == before_params);
    CHECK(obj->meta().requires_may_change == r->requires_may_change_of(ps));
    CHECK_FALSE(ps.violated());   // init reads declared keys only, with has() first
  }
}

TEST_CASE("Plug-in sources: no truth, no oracle, no forbidden API (REQ-ALG-001, REQ-ALG-002)", "[policies_l2][meta]") {
  const std::filesystem::path root(PILOT_REPO_ROOT_U8);
  const char* const files[] = {"src/plugins/wmdd/wmdd.hpp", "src/plugins/wmdd/wmdd.cpp", "src/plugins/wedd/wedd.hpp",
                               "src/plugins/wedd/wedd.cpp", "src/plugins/dm/dm.hpp",     "src/plugins/dm/dm.cpp",
                               "src/plugins/hpedf/hpedf.hpp", "src/plugins/hpedf/hpedf.cpp"};
  const char* const banned[] = {"oracle_accel", "world/", "Truth", "<random>", "rand(", "std::thread", "unordered_",
                                "time(", "clock(", "chrono", "fopen", "fstream", "getenv", "thread_local"};
  for (const char* f : files) {
    INFO(f);
    std::ifstream in(root / f, std::ios::binary);
    REQUIRE(in.good());
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (const char* b : banned) {
      INFO(b);
      CHECK(text.find(b) == std::string::npos);
    }
    // Only the public API and the plug-in's own header are included (CH02 2.1.3: sim_api, sim_base).
    std::size_t at = 0;
    while ((at = text.find("#include \"", at)) != std::string::npos) {
      const std::size_t end = text.find('"', at + 10);
      const std::string inc = text.substr(at + 10, end - at - 10);
      CHECK(inc.rfind("plugins/", 0) == 0);
      at = end;
    }
  }
}
