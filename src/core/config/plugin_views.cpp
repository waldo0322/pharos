// SPDX-License-Identifier: MIT
// src/core/config/plugin_views.cpp (sim_core). See plugin_views.hpp.
#include "core/config/plugin_views.hpp"

#include <xmmintrin.h>

#include <algorithm>

#include "core/config/values.hpp"
#include "core/registry/ids.hpp"

namespace sim::core::config {
namespace {

using serial::TomlValue;
using LT = LeafTable::Type;

constexpr unsigned kMxcsrControl = 0xFFC0;  // control bits of CH03 EQ-03-022

std::string class_key(std::string_view key, std::string_view cls) {
  std::string s(cls);
  s.push_back('/');
  s.append(key);
  return s;
}

void for_each_leaf(const TomlValue& t, const std::string& prefix, const auto& f) {
  if (!t.is_table()) {
    f(prefix, t);
    return;
  }
  for (const serial::TomlMember& m : t.as_table()) for_each_leaf(m.value, join_key(prefix, m.key), f);
}

std::vector<std::string_view> views(const std::vector<std::string>& v) { return {v.begin(), v.end()}; }

// How a message of validate_of breaks the string limits of PluginCheck; empty for a valid message.
std::string_view message_defect(std::string_view s) {
  if (s.size() > 200) return "is longer than 200 bytes";
  for (char c : s) {
    const auto u = static_cast<unsigned char>(c);
    if (u < 0x20 || u > 0x7E) return "has a character outside printable ASCII";
  }
  return {};
}

int lowest_layer(const registry::Registry& reg, std::string_view id) {
  const registry::Entry* e = reg.find(id);
  int low = 4;
  if (e == nullptr) return low;
  for (const std::string& l : e->layers) {
    if (l == "L1") low = std::min(low, 1);
    else if (l == "L2") low = std::min(low, 2);
    else if (l == "L3") low = std::min(low, 3);
  }
  return low;
}

bool takes(const registry::Registry& reg, std::string_view id, std::string_view layer) {
  const registry::Entry* e = reg.find(id);
  return e != nullptr && std::find(e->layers.begin(), e->layers.end(), layer) != e->layers.end();
}

}  // namespace

// ---------------------------------------------------------------------------------------------- LeafTable

bool LeafTable::add(std::string key, const TypeSpec& type, const TomlValue& v) {
  using K = TypeSpec::Kind;
  Leaf l;
  auto scalar = [](K k) { return k == K::kInt || k == K::kFloat || k == K::kBool || k == K::kString || k == K::kEnum; };
  if (scalar(type.kind)) {
    switch (type.kind) {
      case K::kInt:
        if (!v.is_int()) return false;
        l.type = LT::kInt;
        l.i = v.as_int();
        break;
      case K::kFloat:
        if (!v.is_float()) return false;
        l.type = LT::kFloat;
        l.f = v.as_float();
        break;
      case K::kBool:
        if (!v.is_bool()) return false;
        l.type = LT::kBool;
        l.b = v.as_bool();
        break;
      default:
        if (!v.is_string()) return false;
        l.type = LT::kString;
        l.s = v.as_string();
        break;
    }
  } else if (type.kind == K::kArray && type.element && scalar(type.element->kind) && v.is_array()) {
    const auto& a = v.as_array();
    switch (type.element->kind) {
      case K::kInt:
        l.type = LT::kIntArray;
        for (const TomlValue& x : a) {
          if (!x.is_int()) return false;
          l.ia.push_back(x.as_int());
        }
        break;
      case K::kFloat:
        l.type = LT::kFloatArray;
        for (const TomlValue& x : a) {
          if (!x.is_float()) return false;
          l.fa.push_back(x.as_float());
        }
        break;
      case K::kBool:
        l.type = LT::kBoolArray;
        l.bn = a.size();
        l.ba = std::make_unique<bool[]>(a.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
          if (!a[i].is_bool()) return false;
          l.ba[i] = a[i].as_bool();
        }
        break;
      default:
        l.type = LT::kStringArray;
        for (const TomlValue& x : a) {
          if (!x.is_string()) return false;
          l.sa.push_back(x.as_string());
        }
        break;
    }
  } else {
    return false;
  }
  put(std::move(key), std::move(l));
  return true;
}

void LeafTable::put(std::string key, Leaf leaf) {
  Leaf& stored = leaves_[std::move(key)] = std::move(leaf);
  stored.sv = views(stored.sa);
}

const LeafTable::Leaf* LeafTable::find(std::string_view key) const {
  const auto it = leaves_.find(key);
  return it == leaves_.end() ? nullptr : &it->second;
}

// ---------------------------------------------------------------------------------------------- ParamSet

ConfigParamSet::ConfigParamSet(const TomlValue& c, const Schema& schema, std::string_view config_prefix,
                               std::span<const std::string> classes)
    : classes_(classes.begin(), classes.end()) {
  std::sort(classes_.begin(), classes_.end());
  class_views_ = views(classes_);
  const std::string plugin_prefix = "alg." + std::string(config_prefix) + ".";
  const std::string class_prefix = plugin_prefix + "*.";
  for (const Element* e : schema.plugin_elements(config_prefix)) {
    if (e->scope == Scope::kClass && e->path.compare(0, class_prefix.size(), class_prefix) == 0) {
      const std::string name = e->path.substr(class_prefix.size());
      for (const std::string& cls : classes_) {
        if (const TomlValue* v = c.find_path(plugin_prefix + cls + "." + name)) leaves_.add(class_key(name, cls), e->type, *v);
      }
    } else if (const TomlValue* v = c.find_path(e->path)) {
      leaves_.add(e->path.substr(plugin_prefix.size()), e->type, *v);
    }
  }
  for (const std::string& cls : classes_) {
    const TomlValue* d = c.find_path("track_class." + cls + ".dwells");
    if (d != nullptr && d->is_int()) dwells_[cls] = d->as_int();
  }
}

ConfigParamSet::ConfigParamSet(std::vector<std::string> classes) : classes_(std::move(classes)) {
  std::sort(classes_.begin(), classes_.end());
  class_views_ = views(classes_);
}

void ConfigParamSet::put(std::string_view key, std::string_view cls, LeafTable::Leaf leaf) {
  leaves_.put(cls.empty() ? std::string(key) : class_key(key, cls), std::move(leaf));
}

void ConfigParamSet::set_int(std::string_view key, std::int64_t v, std::string_view cls) {
  LeafTable::Leaf l;
  l.type = LT::kInt;
  l.i = v;
  put(key, cls, std::move(l));
}
void ConfigParamSet::set_float(std::string_view key, double v, std::string_view cls) {
  LeafTable::Leaf l;
  l.type = LT::kFloat;
  l.f = v;
  put(key, cls, std::move(l));
}
void ConfigParamSet::set_bool(std::string_view key, bool v, std::string_view cls) {
  LeafTable::Leaf l;
  l.type = LT::kBool;
  l.b = v;
  put(key, cls, std::move(l));
}
void ConfigParamSet::set_string(std::string_view key, std::string v, std::string_view cls) {
  LeafTable::Leaf l;
  l.type = LT::kString;
  l.s = std::move(v);
  put(key, cls, std::move(l));
}
void ConfigParamSet::set_int_array(std::string_view key, std::vector<std::int64_t> v, std::string_view cls) {
  LeafTable::Leaf l;
  l.type = LT::kIntArray;
  l.ia = std::move(v);
  put(key, cls, std::move(l));
}
void ConfigParamSet::set_float_array(std::string_view key, std::vector<double> v, std::string_view cls) {
  LeafTable::Leaf l;
  l.type = LT::kFloatArray;
  l.fa = std::move(v);
  put(key, cls, std::move(l));
}
void ConfigParamSet::set_bool_array(std::string_view key, const std::vector<bool>& v, std::string_view cls) {
  LeafTable::Leaf l;
  l.type = LT::kBoolArray;
  l.bn = v.size();
  l.ba = std::make_unique<bool[]>(v.size());
  for (std::size_t i = 0; i < v.size(); ++i) l.ba[i] = v[i];
  put(key, cls, std::move(l));
}
void ConfigParamSet::set_string_array(std::string_view key, std::vector<std::string> v, std::string_view cls) {
  LeafTable::Leaf l;
  l.type = LT::kStringArray;
  l.sa = std::move(v);
  put(key, cls, std::move(l));
}
void ConfigParamSet::set_class_dwells(std::string_view cls, std::int64_t dwells) {
  dwells_.insert_or_assign(std::string(cls), dwells);
}

const LeafTable::Leaf* ConfigParamSet::get(std::string_view key, std::string_view cls, LT t) const {
  const LeafTable::Leaf* l = cls.empty() ? leaves_.find(key) : leaves_.find(class_key(key, cls));
  if (l == nullptr || l->type != t) {
    if (cls.empty()) note({key});
    else note({cls, ".", key});
    return nullptr;
  }
  return l;
}

bool ConfigParamSet::has(std::string_view key, std::string_view cls) const {
  return (cls.empty() ? leaves_.find(key) : leaves_.find(class_key(key, cls))) != nullptr;
}
std::int64_t ConfigParamSet::get_int(std::string_view key, std::string_view cls) const {
  const auto* l = get(key, cls, LT::kInt);
  return l ? l->i : 0;
}
double ConfigParamSet::get_float(std::string_view key, std::string_view cls) const {
  const auto* l = get(key, cls, LT::kFloat);
  return l ? l->f : 0.0;
}
bool ConfigParamSet::get_bool(std::string_view key, std::string_view cls) const {
  const auto* l = get(key, cls, LT::kBool);
  return l ? l->b : false;
}
std::string_view ConfigParamSet::get_string(std::string_view key, std::string_view cls) const {
  const auto* l = get(key, cls, LT::kString);
  return l ? std::string_view(l->s) : std::string_view();
}
std::span<const std::int64_t> ConfigParamSet::get_int_array(std::string_view key, std::string_view cls) const {
  const auto* l = get(key, cls, LT::kIntArray);
  return l ? std::span<const std::int64_t>(l->ia) : std::span<const std::int64_t>();
}
std::span<const double> ConfigParamSet::get_float_array(std::string_view key, std::string_view cls) const {
  const auto* l = get(key, cls, LT::kFloatArray);
  return l ? std::span<const double>(l->fa) : std::span<const double>();
}
std::span<const bool> ConfigParamSet::get_bool_array(std::string_view key, std::string_view cls) const {
  const auto* l = get(key, cls, LT::kBoolArray);
  return l ? std::span<const bool>(l->ba.get(), l->bn) : std::span<const bool>();
}
std::span<const std::string_view> ConfigParamSet::get_string_array(std::string_view key, std::string_view cls) const {
  const auto* l = get(key, cls, LT::kStringArray);
  return l ? std::span<const std::string_view>(l->sv) : std::span<const std::string_view>();
}

std::int64_t ConfigParamSet::class_dwells(std::string_view cls) const {
  const auto it = dwells_.find(cls);
  if (it == dwells_.end() || !std::binary_search(class_views_.begin(), class_views_.end(), cls)) {
    note({"track_class.", cls, ".dwells"});
    return 0;
  }
  return it->second;
}

// ---------------------------------------------------------------------------------------------- View

bool ConfigView::readable(std::string_view path) noexcept {
  const std::string_view section = path.substr(0, path.find('.'));
  if (path == "policy.name") return false;
  if (section == "models") {
    const std::string_view id = path.substr(section.size() + 1);
    for (std::string_view p : {"MDL-RAD-", "MDL-GEO-", "MDL-RRM-", "MDL-TRK-", "MDL-PLN-", "ALG-"}) {
      if (id.substr(0, p.size()) == p) return true;
    }
    return false;
  }
  for (std::string_view s : {"site", "geo", "radar", "radar_control", "search", "tracker", "track_mgmt", "track_class",
                             "policy", "plugins", "alg"}) {
    if (section == s) return true;
  }
  return false;
}

ConfigView::ConfigView(const TomlValue& c, const Schema& schema, std::span<const std::string> classes)
    : classes_(classes.begin(), classes.end()) {
  std::sort(classes_.begin(), classes_.end());
  class_views_ = views(classes_);
  static const TypeSpec kModelType = *parse_type("string");
  for (const serial::TomlMember& sec : c.as_table()) {
    for_each_leaf(sec.value, sec.key, [&](const std::string& path, const TomlValue& v) {
      if (!readable(path)) return;
      if (sec.key == "models") {
        leaves_.add(path, kModelType, v);
        return;
      }
      if (const SchemaMatch m = schema.match(path); m.element != nullptr) leaves_.add(path, m.element->type, v);
    });
  }
}

const LeafTable::Leaf* ConfigView::get(std::string_view path, LT t) const {
  const LeafTable::Leaf* l = leaves_.find(path);
  if (l == nullptr || l->type != t) {
    note({path});
    return nullptr;
  }
  return l;
}

bool ConfigView::has(std::string_view path) const { return leaves_.find(path) != nullptr; }
std::int64_t ConfigView::get_int(std::string_view path) const {
  const auto* l = get(path, LT::kInt);
  return l ? l->i : 0;
}
double ConfigView::get_float(std::string_view path) const {
  const auto* l = get(path, LT::kFloat);
  return l ? l->f : 0.0;
}
bool ConfigView::get_bool(std::string_view path) const {
  const auto* l = get(path, LT::kBool);
  return l ? l->b : false;
}
std::string_view ConfigView::get_string(std::string_view path) const {
  const auto* l = get(path, LT::kString);
  return l ? std::string_view(l->s) : std::string_view();
}
std::span<const std::int64_t> ConfigView::get_int_array(std::string_view path) const {
  const auto* l = get(path, LT::kIntArray);
  return l ? std::span<const std::int64_t>(l->ia) : std::span<const std::int64_t>();
}
std::span<const double> ConfigView::get_float_array(std::string_view path) const {
  const auto* l = get(path, LT::kFloatArray);
  return l ? std::span<const double>(l->fa) : std::span<const double>();
}
std::span<const bool> ConfigView::get_bool_array(std::string_view path) const {
  const auto* l = get(path, LT::kBoolArray);
  return l ? std::span<const bool>(l->ba.get(), l->bn) : std::span<const bool>();
}
std::span<const std::string_view> ConfigView::get_string_array(std::string_view path) const {
  const auto* l = get(path, LT::kStringArray);
  return l ? std::span<const std::string_view>(l->sv) : std::span<const std::string_view>();
}

// ---------------------------------------------------------------------------------------------- S2 checks

plugin::MayChangeMask may_change_mask(const TomlValue& c) {
  plugin::MayChangeMask m = 0;
  const TomlValue* list = c.find_path("radar_control.policy_may_change");
  if (list == nullptr || !list->is_array()) return m;
  for (const TomlValue& v : list->as_array()) {
    if (!v.is_string()) continue;
    const std::string& s = v.as_string();
    if (s == "K") m |= static_cast<plugin::MayChangeMask>(plugin::MayChange::K);
    else if (s == "SHED") m |= static_cast<plugin::MayChangeMask>(plugin::MayChange::SHED);
    else if (s == "REJECT") m |= static_cast<plugin::MayChangeMask>(plugin::MayChange::REJECT);
  }
  return m;
}

void check_plugins(TomlValue& c, const Merged& d, const Schema& schema, const registry::Registry& reg,
                   std::span<const std::string> classes, RegistrationTable table, ValidationLog& log) {
  TomlValue* policy = c.find("policy");
  TomlValue* list = policy != nullptr ? policy->find("plugins") : nullptr;
  if (list == nullptr || !list->is_array()) return;
  std::vector<std::string> ids;
  for (const TomlValue& v : list->as_array()) {
    if (v.is_string()) ids.push_back(v.as_string());
  }
  const Source src = d.source_of("policy.plugins");
  const std::string merged_text = value_text(*list);
  auto list_error = [&](std::string text) {
    log.error(Stage::kS2, "CFG_PLUGIN", src, "policy.plugins", merged_text, std::move(text));
  };
  // List-level checks in list order: registration and API MINOR, then layers L1, L2, L3, then "no L1", which is left
  // out after an ID that is not registered, because that plug-in can be the L1 owner.
  std::vector<const plugin::detail::Registration*> regs(ids.size(), nullptr);
  for (std::size_t i = 0; i < ids.size(); ++i) {
    for (const plugin::detail::Registration* r : table) {
      if (r != nullptr && r->alg_id == ids[i]) regs[i] = r;
    }
    if (regs[i] == nullptr) {
      list_error(ids[i] + ": not registered. Check --list plugins. If this is a local policy, register it and rebuild.");
    } else if (regs[i]->api.minor > SIM_PLUGIN_API_MINOR) {
      list_error(ids[i] + ": requires plugin API " + std::to_string(regs[i]->api.major) + "." +
                 std::to_string(regs[i]->api.minor) + ", host is " + std::to_string(SIM_PLUGIN_API_MAJOR) + "." +
                 std::to_string(SIM_PLUGIN_API_MINOR));
    }
  }
  bool l1 = false;
  for (std::string_view layer : {"L1", "L2", "L3"}) {
    const std::string* first = nullptr;
    for (const std::string& id : ids) {
      if (!takes(reg, id, layer)) continue;
      if (first == nullptr) first = &id;
      else list_error("layer " + std::string(layer) + " is taken by " + *first + " and " + id +
                      ". Keep one of these two IDs in policy.plugins.");
    }
    if (layer == "L1") l1 = first != nullptr;
  }
  if (!l1 && std::find(regs.begin(), regs.end(), nullptr) == regs.end())
    list_error("no plugin takes layer L1. Add one L1 owner, for example ALG-EDF-v1.");

  // policy.order (optional): each plug-in of policy.plugins exactly once.
  if (const TomlValue* order = policy->find("order"); order != nullptr && order->is_array()) {
    std::vector<std::string> named;
    for (const TomlValue& v : order->as_array())
      if (v.is_string()) named.push_back(v.as_string());
    std::vector<std::string> a = named, b = ids;
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    if (a != b || std::adjacent_find(a.begin(), a.end()) != a.end()) {
      log.error(Stage::kS2, "CFG_PLUGIN", d.source_of("policy.order"), "policy.order", value_text(*order),
                "policy.order must name every ALG ID of policy.plugins exactly once");
    }
  }

  // S2_CALL of the static functions of every registered plug-in (no plug-in object exists at S2).
  const plugin::MayChangeMask allowed = may_change_mask(c);
  AccessRecord access;   // the first refused key of each call, whichever object refused it
  const ConfigView view(c, schema, classes);
  view.note_in(access);
  for (std::size_t i = 0; i < ids.size(); ++i) {
    if (regs[i] == nullptr) continue;
    const std::string& id = ids[i];
    const std::string path = "alg." + registry::config_prefix(id);
    const ConfigParamSet params(c, schema, registry::config_prefix(id), classes);
    params.note_in(access);
    auto call = [&](std::string_view name, const auto& fn) -> bool {
      access.clear();
      const unsigned before = _mm_getcsr();
      bool threw = false;
      PluginText what;
      try {
        fn();
      } catch (...) {
        threw = true;
        what = current_exception_text();
      }
      if (threw) {
        _mm_setcsr(before);   // not in the handler: on x64 the code after it resumes with the MXCSR of the throw
        log.error(Stage::kS2, "CFG_PLUGIN", src, path, "-",
                  id + ": " + std::string(name) + " threw" + (what.size() == 0 ? "" : ": ") + std::string(what.view()));
        return false;
      }
      if ((_mm_getcsr() & kMxcsrControl) != (before & kMxcsrControl)) {
        _mm_setcsr(before);
        log.error(Stage::kS2, "CFG_PLUGIN", src, path, "-", id + ": " + std::string(name) + " changed MXCSR");
        return false;
      }
      if (access.violated()) {
        log.error(Stage::kS2, "CFG_PLUGIN", src, path, "-",
                  id + ": " + std::string(name) + " access: " + std::string(access.refused_key()) +
                      " is absent, not readable or has another type");
        return false;
      }
      return true;
    };
    plugin::MayChangeMask required = 0;
    if (!call("requires_may_change_of", [&] { required = regs[i]->requires_may_change_of(params); })) continue;
    if (const plugin::MayChangeMask missing = required & ~allowed; missing != 0) {
      // CH10 10.5.2 rule 11: the missing tokens in the enumeration order K, SHED, REJECT.
      std::string tokens;
      plugin::MayChangeMask named = 0;
      for (const auto& [token, bit] : {std::pair{"K", plugin::MayChange::K}, std::pair{"SHED", plugin::MayChange::SHED},
                                       std::pair{"REJECT", plugin::MayChange::REJECT}}) {
        const auto b = static_cast<plugin::MayChangeMask>(bit);
        named |= b;
        if ((missing & b) != 0) tokens += (tokens.empty() ? "" : ", ") + std::string(token);
      }
      if ((missing & ~named) != 0) tokens += (tokens.empty() ? "" : ", ") + std::string("mask ") + std::to_string(missing & ~named);
      const std::string key = "radar_control.policy_may_change";
      const TomlValue* pmc = c.find_path(key);
      log.error(Stage::kS2, "CFG_COMBINATION", d.source_of(key), key, pmc ? value_text(*pmc) : "-",
                id + " requires " + tokens + ", which radar_control.policy_may_change does not allow");
    }
    plugin::PluginCheck check;
    if (!call("validate_of", [&] { check = regs[i]->validate_of(params, view); })) continue;
    std::string_view defect;   // of the first invalid message
    for (const std::string& w : check.warnings) if (defect.empty()) defect = message_defect(w);
    for (const std::string& x : check.errors) if (defect.empty()) defect = message_defect(x);
    if (!defect.empty()) {
      log.error(Stage::kS2, "CFG_PLUGIN", src, path, "-", id + ": validate_of message " + std::string(defect));
      continue;
    }
    for (const std::string& w : check.warnings) log.warning(Stage::kS2, "CFG_PLUGIN_RULE", src, path, "-", id + ": " + w);
    for (const std::string& x : check.errors) log.error(Stage::kS2, "CFG_PLUGIN_RULE", src, path, "-", id + ": " + x);
  }

  // CH10 10.2.4: policy.plugins in plug-in order, so that two orders of one set resolve alike.
  std::stable_sort(list->as_array().begin(), list->as_array().end(), [&](const TomlValue& a, const TomlValue& b) {
    return lowest_layer(reg, a.is_string() ? a.as_string() : "") < lowest_layer(reg, b.is_string() ? b.as_string() : "");
  });
}

}  // namespace sim::core::config
