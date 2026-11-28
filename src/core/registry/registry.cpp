// SPDX-License-Identifier: MIT
// src/core/registry/registry.cpp: reader of the embedded registry JCS text (CH02 2.8.2) into typed entries.
#include "core/registry/registry.hpp"

#include <algorithm>
#include <array>
#include <charconv>

#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "core/registry/ids.hpp"

namespace sim::core::registry {
namespace {

using serial::Kind;
using serial::TomlValue;
using serial::Value;

struct Reader {
  std::string where;
  LoadError* error;
  bool ok = true;

  void fail(std::string_view field, std::string_view message) {
    if (ok && error) *error = LoadError{where + "/" + std::string(field), std::string(message)};
    ok = false;
  }

  const Value* get(const Value& obj, std::string_view name, bool required) {
    const Value* v = obj.find(name);
    if (!v && required) fail(name, "required field missing");
    return v;
  }

  std::string str(const Value& obj, std::string_view name, bool required = true) {
    const Value* v = get(obj, name, required);
    if (!v) return {};
    if (!v->is_string()) {
      fail(name, "string expected");
      return {};
    }
    return v->as_string();
  }

  // J integer: a decimal string.
  std::int64_t integer(const Value& obj, std::string_view name, bool required = true) {
    const Value* v = get(obj, name, required);
    if (!v) return 0;
    std::int64_t x = 0;
    const std::string* s = v->is_string() ? &v->as_string() : nullptr;
    const auto r = s ? std::from_chars(s->data(), s->data() + s->size(), x) : std::from_chars_result{};
    if (!s || s->empty() || r.ec != std::errc{} || r.ptr != s->data() + s->size()) fail(name, "integer expected");
    return x;
  }

  bool boolean(const Value& obj, std::string_view name, bool fallback) {
    const Value* v = get(obj, name, false);
    if (!v) return fallback;
    if (!v->is_bool()) {
      fail(name, "boolean expected");
      return fallback;
    }
    return v->as_bool();
  }

  std::vector<std::string> strings(const Value& obj, std::string_view name, bool required = true) {
    std::vector<std::string> out;
    const Value* v = get(obj, name, required);
    if (!v) return out;
    if (!v->is_array()) {
      fail(name, "array expected");
      return out;
    }
    for (const Value& e : v->as_array()) {
      if (!e.is_string()) {
        fail(name, "array of strings expected");
        return out;
      }
      out.push_back(e.as_string());
    }
    return out;
  }

  std::optional<std::string> opt_str(const Value& obj, std::string_view name) {
    if (!obj.find(name)) return std::nullopt;
    return str(obj, name);
  }
};

template <class E, std::size_t N>
E enum_of(Reader& r, std::string_view field, const std::string& s, const std::array<std::string_view, N>& names) {
  for (std::size_t i = 0; i < N; ++i) {
    if (names[i] == s) return static_cast<E>(i);
  }
  r.fail(field, "value outside the enumeration");
  return static_cast<E>(0);
}

constexpr std::array<std::string_view, 5> kRoles = {"WORLD", "CONTROL", "PLAN", "EVAL", "INF"};
constexpr std::array<std::string_view, 3> kImpacts = {"RESULT", "ORACLE", "NONE"};
constexpr std::array<std::string_view, 3> kStatuses = {"ACTIVE", "DEFERRED", "DEPRECATED"};
constexpr std::array<std::string_view, 4> kBases = {"SOURCE", "CORRECTED", "DERIVED", "DESIGN"};
constexpr std::array<std::string_view, 8> kScopes = {"GLOBAL", "CLASS", "PLUGIN", "TARGET",
                                                     "GROUP", "MODELS", "META", "CAMPAIGN"};
constexpr std::array<std::string_view, 5> kFiles = {"SCENARIO", "PRESET", "CAMPAIGN", "CAMPAIGN-SET", "CLI"};
constexpr std::array<std::string_view, 3> kClasses = {"STANDARD", "VALIDATION", "EXPERIMENTAL"};
constexpr std::array<std::string_view, 5> kLayers = {"EXPERIMENT", "SCENARIO", "REFERENCE", "USER-PREFERENCE",
                                                     "FILE-FORMAT"};

std::optional<TomlValue> int_from_j(const Value& v) {
  if (!v.is_string()) return std::nullopt;
  const std::string& s = v.as_string();
  std::int64_t x = 0;
  const auto r = std::from_chars(s.data(), s.data() + s.size(), x);
  if (r.ec != std::errc{} || r.ptr != s.data() + s.size() || s.empty()) return std::nullopt;
  return TomlValue::integer(x);
}

// J form of a value whose type the reader does not know: objects become tables, numbers binary64.
TomlValue generic_from_j(const Value& v) {
  switch (v.kind()) {
    case Kind::kBool: return TomlValue::boolean(v.as_bool());
    case Kind::kInt:
    case Kind::kFloat: return TomlValue::real(v.as_double());
    case Kind::kString: return TomlValue::string(v.as_string());
    case Kind::kArray: {
      serial::TomlArray a;
      for (const Value& e : v.as_array()) a.push_back(generic_from_j(e));
      return TomlValue::array(std::move(a));
    }
    case Kind::kObject: {
      TomlValue t = TomlValue::table();
      for (const auto& m : v.as_object()) t.set(m.name, generic_from_j(m.value));
      return t;
    }
    case Kind::kNull: break;
  }
  return TomlValue::string({});
}

}  // namespace

std::optional<serial::TomlValue> value_from_j(const serial::Value& v, std::string_view type) {
  if (type == "int64") return int_from_j(v);
  if (type == "float64") {
    if (!v.is_number()) return std::nullopt;
    return TomlValue::real(v.as_double());
  }
  if (type == "bool") {
    if (!v.is_bool()) return std::nullopt;
    return TomlValue::boolean(v.as_bool());
  }
  if (type == "string" || type.substr(0, 5) == "enum{") {
    if (!v.is_string()) return std::nullopt;
    return TomlValue::string(v.as_string());
  }
  if (type.substr(0, 6) == "array<" && type.back() == '>') {
    if (!v.is_array()) return std::nullopt;
    const std::string_view inner = type.substr(6, type.size() - 7);
    serial::TomlArray a;
    for (const Value& e : v.as_array()) {
      auto x = value_from_j(e, inner);
      if (!x) return std::nullopt;
      a.push_back(std::move(*x));
    }
    return TomlValue::array(std::move(a));
  }
  if (type == "breakpoints") {
    if (!v.is_array()) return std::nullopt;
    serial::TomlArray a;
    for (const Value& e : v.as_array()) {
      if (!e.is_array() || e.as_array().size() != 2) return std::nullopt;
      auto t = int_from_j(e.as_array()[0]);
      if (!t || !e.as_array()[1].is_number()) return std::nullopt;
      a.push_back(TomlValue::array({std::move(*t), TomlValue::real(e.as_array()[1].as_double())}));
    }
    return TomlValue::array(std::move(a));
  }
  return generic_from_j(v);
}

std::string_view class_name(VariantClass c) noexcept { return kClasses[static_cast<std::size_t>(c)]; }
std::string_view layer_name(Layer l) noexcept { return kLayers[static_cast<std::size_t>(l)]; }

VariantClass Param::class_of_value(std::string_view value) const noexcept {
  for (const ValueClass& v : value_classes) {
    if (v.value == value) return v.cls;
  }
  return VariantClass::kStandard;
}

bool Param::required() const noexcept {
  return !default_value && default_if.empty() && !required_if && !optional;
}

bool Param::used_by_variant(std::string_view variant) const noexcept {
  for (const std::string& v : variants) {
    if (v == "*" || v == variant) return true;
  }
  return false;
}

const Variant* Entry::find_variant(std::string_view name) const noexcept {
  for (const Variant& v : variants) {
    if (v.name == name) return &v;
  }
  return nullptr;
}

bool Entry::is_mdl() const noexcept { return is_mdl_id(id); }
bool Entry::is_alg() const noexcept { return is_alg_id(id); }
bool Entry::is_inf() const noexcept { return is_inf_id(id); }

namespace {

void read_param(Reader& r, const Value& o, Param& p) {
  p.key = r.str(o, "key");
  p.symbol = r.str(o, "symbol", false);
  p.meaning_en = r.str(o, "meaning_en", false);
  p.unit = r.str(o, "unit");
  p.type = r.str(o, "type");
  if (const Value* d = o.find("default")) {
    p.default_value = value_from_j(*d, p.type);
    if (!p.default_value) r.fail("default", "default does not match the type");
  }
  if (const Value* di = o.find("default_if")) {
    if (!di->is_array()) r.fail("default_if", "array expected");
    else {
      for (const Value& e : di->as_array()) {
        ConditionalDefault c;
        c.when = r.str(e, "when");
        const Value* val = e.find("value");
        auto x = val ? value_from_j(*val, p.type) : std::nullopt;
        if (!x) r.fail("default_if", "value does not match the type");
        else c.value = std::move(*x);
        p.default_if.push_back(std::move(c));
      }
    }
  }
  p.optional = r.boolean(o, "optional", false);
  p.range = r.str(o, "range");
  p.len = r.opt_str(o, "len");
  p.pattern = r.opt_str(o, "pattern");
  if (const Value* cv = o.find("class_values")) {
    if (!cv->is_array()) r.fail("class_values", "array expected");
    else {
      for (const Value& e : cv->as_array()) {
        ClassValue c;
        c.cls = r.str(e, "class");
        c.range = r.str(e, "range");
        if (const Value* d = e.find("default")) {
          c.default_value = value_from_j(*d, p.type);
          if (!c.default_value) r.fail("class_values", "default does not match the type");
        }
        p.class_values.push_back(std::move(c));
      }
    }
  }
  p.source = r.str(o, "source", false);
  p.tag = r.str(o, "tag", false);
  p.tags = r.strings(o, "tags", false);
  p.layer = enum_of<Layer>(r, "layer", r.str(o, "layer"), kLayers);
  if (const Value* c = o.find("class")) {
    if (c->is_string()) {
      p.key_class = enum_of<VariantClass>(r, "class", c->as_string(), kClasses);
    } else if (c->is_object()) {
      for (const auto& m : c->as_object()) {
        if (!m.value.is_string()) {
          r.fail("class", "class of a value is not a string");
          break;
        }
        p.value_classes.push_back(ValueClass{m.name, enum_of<VariantClass>(r, "class", m.value.as_string(), kClasses)});
      }
    } else {
      r.fail("class", "string or table expected");
    }
  }
  p.card = r.boolean(o, "card", false);
  p.hash = r.boolean(o, "hash", true);
  p.scope = enum_of<Scope>(r, "scope", r.str(o, "scope"), kScopes);
  for (const std::string& f : r.strings(o, "files")) p.files.push_back(enum_of<FileKind>(r, "files", f, kFiles));
  p.item = r.strings(o, "item");
  p.variants = r.strings(o, "variants");
  p.used_if = r.opt_str(o, "used_if");
  p.required_if = r.opt_str(o, "required_if");
  p.since = r.str(o, "since");
  p.doc = r.str(o, "doc");
}

void read_variants(Reader& r, const Value& o, std::vector<Variant>& out) {
  const Value* vs = o.find("variant");
  if (!vs || !vs->is_array()) return;
  for (const Value& x : vs->as_array()) {
    Variant v;
    v.name = r.str(x, "name");
    v.source = r.str(x, "source", false);
    v.tag = r.str(x, "tag");
    v.tags = r.strings(x, "tags", false);
    v.implemented = r.boolean(x, "implemented", false);
    if (x.find("class")) v.cls = enum_of<VariantClass>(r, "class", r.str(x, "class"), kClasses);
    out.push_back(std::move(v));
  }
}

void read_entry(Reader& r, const Value& o, Entry& e) {
  e.id = r.str(o, "id");
  e.version = r.integer(o, "version");
  e.title = r.str(o, "title");
  e.area = r.str(o, "area");
  e.role = enum_of<Role>(r, "role", r.str(o, "role"), kRoles);
  e.status = enum_of<Status>(r, "status", r.str(o, "status"), kStatuses);
  e.chapter = r.str(o, "chapter");
  e.citations = r.strings(o, "citations");
  e.layers = r.strings(o, "layers", false);
  e.result_impact = enum_of<ResultImpact>(r, "result_impact", r.str(o, "result_impact"), kImpacts);
  e.basis = enum_of<Basis>(r, "basis", r.str(o, "basis"), kBases);
  e.deviation = r.strings(o, "deviation");
  e.adr = r.strings(o, "adr");
  e.default_variant = r.str(o, "default_variant");
  e.used_if = r.str(o, "used_if", e.status == Status::kActive);
  e.domain = r.str(o, "domain");
  e.numeric = r.strings(o, "numeric");
  if (const Value* rng = r.get(o, "rng", true)) {
    if (rng->is_array()) {
      for (const Value& x : rng->as_array()) {
        e.rng.push_back(RngUse{r.integer(x, "purpose"), r.str(x, "entity"), r.str(x, "index"), r.str(x, "draws")});
      }
    } else {
      r.fail("rng", "array expected");
    }
  }
  if (const Value* val = r.get(o, "validation", true)) {
    e.validation_tv = r.strings(*val, "tv");
    e.validation_tst = r.strings(*val, "tst");
  }
  e.approx = r.str(o, "approx");
  e.code = r.strings(o, "code");
  e.equations = r.strings(o, "equations");
  read_variants(r, o, e.variants);
  if (const Value* ps = o.find("param"); ps && ps->is_array()) {
    for (const Value& x : ps->as_array()) {
      Param p;
      read_param(r, x, p);
      e.params.push_back(std::move(p));
    }
  }
}

}  // namespace

std::optional<Registry> Registry::from_jcs(std::string_view jcs, std::string_view expected_hash_hex,
                                           LoadError* error) {
  const std::string h = hash::to_hex(hash::sha256(jcs));
  if (h != expected_hash_hex) {
    if (error) *error = LoadError{"", "embedded registry bytes do not match the embedded H_reg"};
    return std::nullopt;
  }
  const serial::JsonParseResult pr = serial::parse_json(jcs);
  if (!pr.ok || !pr.value.is_object()) {
    if (error) *error = LoadError{"", "embedded registry is not a JSON object: " + pr.error.message};
    return std::nullopt;
  }
  Registry reg;
  reg.hash_ = h;
  for (const auto& file : pr.value.as_object()) {
    Reader r{file.name, error};
    const Value* meta = file.value.find("meta");
    const std::string kind = meta ? r.str(*meta, "kind") : std::string();
    if (!meta) r.fail("meta", "required table missing");
    if (kind == "REGISTRY") {
      if (const Value* es = file.value.find("entry"); es && es->is_array()) {
        for (const Value& x : es->as_array()) {
          Entry e;
          read_entry(r, x, e);
          e.file = file.name;
          reg.entries_.push_back(std::move(e));
        }
      }
    } else if (kind == "MODEL-DATA" || kind == "DEVIATIONS") {
      reg.data_.push_back(DataFile{file.name, file.value});
    } else if (r.ok) {
      r.fail("meta/kind", "unknown file kind");
    }
    if (!r.ok) return std::nullopt;
  }
  std::sort(reg.entries_.begin(), reg.entries_.end(), [](const Entry& a, const Entry& b) { return a.id < b.id; });
  for (const Entry& e : reg.entries_) {
    for (const Param& p : e.params) reg.by_key_.emplace_back(p.key, &p);
  }
  std::sort(reg.by_key_.begin(), reg.by_key_.end());
  return reg;
}

const Entry* Registry::find(std::string_view id) const noexcept {
  const auto it = std::lower_bound(entries_.begin(), entries_.end(), id,
                                   [](const Entry& e, std::string_view k) { return e.id < k; });
  return it != entries_.end() && it->id == id ? &*it : nullptr;
}

const Param* Registry::find_param(std::string_view key) const noexcept {
  const auto it = std::lower_bound(by_key_.begin(), by_key_.end(), key,
                                   [](const auto& p, std::string_view k) { return p.first < k; });
  return it != by_key_.end() && it->first == key ? it->second : nullptr;
}

const Param* Registry::match_param(std::string_view path) const noexcept {
  if (const Param* p = find_param(path)) return p;
  std::vector<std::string_view> seg;
  std::size_t start = 0;
  while (true) {
    const auto dot = path.find('.', start);
    seg.push_back(path.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start));
    if (dot == std::string_view::npos) break;
    start = dot + 1;
  }
  std::size_t at = 0;
  if (seg.size() >= 3 && seg[0] == "track_class") at = 1;
  else if (seg.size() >= 4 && seg[0] == "alg") at = 2;
  if (at == 0) return nullptr;
  std::string key;
  for (std::size_t i = 0; i < seg.size(); ++i) {
    if (i) key.push_back('.');
    key += i == at ? std::string_view("<class>") : seg[i];
  }
  return find_param(key);
}

const Entry* Registry::entry_of(const Param& p) const noexcept { return p.item.empty() ? nullptr : find(p.item[0]); }

const DataFile* Registry::find_data(std::string_view path) const noexcept {
  for (const DataFile& d : data_) {
    if (d.path == path) return &d;
  }
  return nullptr;
}

std::optional<Registry> load_embedded_registry(LoadError* error) {
  const auto bytes = embedded::registry_jcs();
  const std::string_view jcs(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  auto reg = Registry::from_jcs(jcs, embedded::registry_hash_hex(), error);
  if (reg && reg->entries().size() != embedded::registry_entry_count()) {
    if (error) *error = LoadError{"", "embedded entry count differs from the parsed entries"};
    return std::nullopt;
  }
  return reg;
}

}  // namespace sim::core::registry
