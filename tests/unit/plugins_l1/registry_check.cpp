// SPDX-License-Identifier: MIT
// Test support of the unit "policies_l1" (see registry_check.hpp).
#include "registry_check.hpp"

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "core/serial/jcs.hpp"
#include "core/serial/toml_tree.hpp"

namespace l1test {

namespace reg = sim::core::registry;
namespace pl = sim::plugin;

namespace {

const reg::Entry& entry_of(std::string_view alg_id) {
  const reg::Entry* e = registry().find(alg_id);
  if (e == nullptr) throw std::invalid_argument("no registry entry " + std::string(alg_id));
  return *e;
}

// registry key -> ParamDecl key (CH08 8.6.4): alg.<s>. removed, and the class segment of a CLASS key.
std::string decl_key(const reg::Param& p) {
  std::string_view k = p.key;
  k.remove_prefix(4);                      // "alg."
  k.remove_prefix(k.find('.') + 1);        // "<s>."
  if (p.scope == reg::Scope::kClass) k.remove_prefix(k.find('.') + 1);   // "<class>."
  return std::string(k);
}

std::string line(std::string_view key, std::string_view type, std::string_view unit, std::string_view def,
                 std::string_view range, bool class_scope) {
  std::string s;
  for (std::string_view part : {key, type, unit, def, range}) {
    s.append(part);
    s.push_back('|');
  }
  s.append(class_scope ? "CLASS" : "PLUGIN");
  return s;
}

bool printable_ascii(std::string_view s) {
  return std::all_of(s.begin(), s.end(), [](char c) { return c >= 0x20 && c <= 0x7E; });
}

}  // namespace

const reg::Registry& registry() {
  static const reg::Registry r = [] {
    reg::LoadError err;
    std::optional<reg::Registry> loaded = reg::load_embedded_registry(&err);
    if (!loaded) throw std::runtime_error("embedded registry: " + err.path + ": " + err.message);
    return std::move(*loaded);
  }();
  return r;
}

std::vector<std::string> canonical_params(std::string_view alg_id) {
  struct Row {
    std::string key;
    bool class_scope;
    std::string text;
  };
  std::vector<Row> rows;
  for (const reg::Param& p : entry_of(alg_id).params) {
    std::string def;
    if (p.default_value) {
      const sim::serial::WriteResult w = sim::serial::write_jcs(sim::serial::to_json(*p.default_value), def);
      if (!w.ok()) throw std::runtime_error("JCS of the default of " + p.key);
    }
    const bool cls = p.scope == reg::Scope::kClass;
    const std::string key = decl_key(p);
    rows.push_back({key, cls, line(key, p.type, p.unit == "-" ? "" : p.unit, def, p.range, cls)});
  }
  // CH08 8.6.4: key byte order, PLUGIN before CLASS for the same key.
  std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
    if (a.key != b.key) return a.key < b.key;
    return !a.class_scope && b.class_scope;
  });
  std::vector<std::string> out;
  for (const Row& r : rows) out.push_back(r.text);
  return out;
}

std::vector<std::string> meta_params(const pl::PluginMeta& m) {
  std::vector<std::string> out;
  for (const pl::ParamDecl& d : m.params)
    out.push_back(line(d.key, d.type, d.unit, d.default_value, d.range, d.scope == pl::ParamScope::CLASS));
  return out;
}

std::shared_ptr<sim::core::config::ConfigParamSet> default_params(std::string_view alg_id) {
  auto ps = std::make_shared<sim::core::config::ConfigParamSet>();
  for (const reg::Param& p : entry_of(alg_id).params) {
    if (!p.default_value || p.scope == reg::Scope::kClass) continue;
    const std::string key = decl_key(p);
    const sim::serial::TomlValue& v = *p.default_value;
    const std::string_view t = p.type;
    if (t == "int64") {
      ps->set_int(key, v.as_int());
    } else if (t == "float64") {
      ps->set_float(key, v.as_float());
    } else if (t == "bool") {
      ps->set_bool(key, v.as_bool());
    } else if (t == "string" || t.starts_with("enum{")) {
      ps->set_string(key, v.as_string());
    } else if (t == "array<int64>") {
      std::vector<std::int64_t> a;
      for (const auto& e : v.as_array()) a.push_back(e.as_int());
      ps->set_int_array(key, std::move(a));
    } else if (t == "array<float64>") {
      std::vector<double> a;
      for (const auto& e : v.as_array()) a.push_back(e.as_float());
      ps->set_float_array(key, std::move(a));
    } else if (t == "array<string>" || t.starts_with("array<enum{")) {
      std::vector<std::string> a;
      for (const auto& e : v.as_array()) a.push_back(e.as_string());
      ps->set_string_array(key, std::move(a));
    } else {
      throw std::invalid_argument("default_params: type " + p.type);
    }
  }
  return ps;
}

std::vector<std::string> self_check(const pl::detail::Registration& r) {
  std::vector<std::string> bad;
  const std::unique_ptr<pl::IPlugin> obj = r.factory();
  const pl::PluginMeta& m = obj->meta();
  const reg::Entry& e = entry_of(r.alg_id);
  // 2. ALG ID and required API.
  if (m.alg_id != r.alg_id) bad.push_back("2: alg_id");
  if (m.api_required.major != r.api.major || m.api_required.minor != r.api.minor) bad.push_back("2: api_required");
  // 3. variant of the entry.
  if (e.find_variant(m.variant) == nullptr) bad.push_back("3: variant " + std::string(m.variant));
  // 4. ParamDecl canonical form and order.
  if (meta_params(m) != canonical_params(r.alg_id)) bad.push_back("4: params");
  // 5. layers.
  pl::LayerMask layers = 0;
  for (const std::string& l : e.layers) {
    if (l == "L1") layers |= static_cast<pl::LayerMask>(pl::Layer::L1);
    if (l == "L2") layers |= static_cast<pl::LayerMask>(pl::Layer::L2);
    if (l == "L3") layers |= static_cast<pl::LayerMask>(pl::Layer::L3);
  }
  if (m.layers == 0 || m.layers != layers) bad.push_back("5: layers");
  // 6. requires_may_change_of of the registry defaults.
  if (r.requires_may_change_of(*default_params(r.alg_id)) != m.requires_may_change) bad.push_back("6: may_change");
  // 7. admission_release_rule.
  if (m.admission_release_rule.size() > 200 || !printable_ascii(m.admission_release_rule))
    bad.push_back("7: admission_release_rule");
  return bad;
}

std::vector<std::string> canonical_citations(std::string_view alg_id) {
  std::vector<std::string> out;
  for (const std::string& c : entry_of(alg_id).citations) {
    std::string key = c.substr(0, c.find(','));
    if (std::find(out.begin(), out.end(), key) == out.end()) out.push_back(std::move(key));
  }
  return out;
}

std::vector<std::string> meta_citations(const pl::PluginMeta& m) {
  std::vector<std::string> out;
  for (std::string_view c : m.citations) out.emplace_back(c);
  return out;
}

std::vector<std::string> non_standard_classes(std::string_view alg_id) {
  const reg::Entry& e = entry_of(alg_id);
  std::vector<std::string> out;
  for (const reg::Variant& v : e.variants)
    if (v.cls != reg::VariantClass::kStandard)
      out.push_back("variant " + v.name + " " + std::string(reg::class_name(v.cls)));
  for (const reg::Param& p : e.params) {
    if (p.key_class != reg::VariantClass::kStandard) out.push_back(p.key + " " + std::string(reg::class_name(p.key_class)));
    for (const reg::ValueClass& vc : p.value_classes)
      if (vc.cls != reg::VariantClass::kStandard)
        out.push_back(p.key + "=" + vc.value + " " + std::string(reg::class_name(vc.cls)));
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace l1test
