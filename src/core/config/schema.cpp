// SPDX-License-Identifier: MIT
// src/core/config/schema.cpp (sim_core). See schema.hpp.
#include "core/config/schema.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>

#include "core/config/values.hpp"
#include "core/registry/embedded.hpp"

namespace sim::core::config {
namespace {

using serial::TomlValue;

bool parse_number(std::string_view s, RangeNumber& out) {
  if (s.empty()) return false;
  const bool integral = s.find_first_of(".eE") == std::string_view::npos;
  if (integral) {
    std::int64_t i = 0;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), i);
    if (ec == std::errc() && p == s.data() + s.size()) {
      out.is_int = true;
      out.i = i;
      out.d = static_cast<double>(i);
      return true;
    }
  }
  double d = 0.0;
  const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), d);
  if (ec != std::errc() || p != s.data() + s.size() || !std::isfinite(d)) return false;
  out.is_int = false;
  out.d = d;
  return true;
}

// Three-way comparison of an int64 with a binary64 by exact value.
int cmp_int_double(std::int64_t a, double b) {
  if (b >= 9223372036854775808.0) return -1;
  if (b < -9223372036854775808.0) return 1;
  const double fb = std::floor(b);
  const auto ib = static_cast<std::int64_t>(fb);
  if (a < ib) return -1;
  if (a > ib) return 1;
  return fb == b ? 0 : -1;
}

int cmp_value(const TomlValue& v, const RangeNumber& n) {
  if (v.is_int()) {
    if (n.is_int) return v.as_int() < n.i ? -1 : (v.as_int() > n.i ? 1 : 0);
    return cmp_int_double(v.as_int(), n.d);
  }
  const double x = v.as_float();
  if (n.is_int) return -cmp_int_double(n.i, x);
  return x < n.d ? -1 : (x > n.d ? 1 : 0);
}

std::vector<std::string_view> split_list(std::string_view s, std::string_view sep) {
  std::vector<std::string_view> out;
  std::size_t start = 0;
  while (true) {
    const auto p = s.find(sep, start);
    out.push_back(s.substr(start, p == std::string_view::npos ? std::string_view::npos : p - start));
    if (p == std::string_view::npos) return out;
    start = p + sep.size();
  }
}

std::vector<std::string_view> segments(std::string_view path) { return split_list(path, "."); }

std::string join_from(const std::vector<std::string_view>& seg, std::size_t from) {
  std::string s;
  for (std::size_t i = from; i < seg.size(); ++i) {
    if (i > from) s.push_back('.');
    s.append(seg[i]);
  }
  return s;
}

// Group fields that pass to every member under the target field of the same name (CH10 10.3.7): their type, range and
// activity follow the target. row of the same name, and the schema has no target_group rows for them.
bool is_pass_through(std::string_view field) {
  for (std::string_view p : {"cue_range_rule", "cue_pd", "cue_range_m"}) {
    if (field == p) return true;
  }
  for (std::string_view p : {"rcs.", "aircraft.markov.", "aircraft.singer.", "aircraft.weave."}) {
    if (field.substr(0, p.size()) == p) return true;
  }
  return false;
}

bool is_pass_through_table(std::string_view field) {
  for (std::string_view p : {"rcs", "aircraft", "aircraft.markov", "aircraft.singer", "aircraft.weave"}) {
    if (field == p) return true;
  }
  return false;
}

// ---------------------------------------------------------------------------------------------- loader

class Reader {
 public:
  explicit Reader(std::string* err) : err_(err) {}
  bool ok() const { return ok_; }
  void fail(std::string_view path, std::string_view what) {
    if (ok_ && err_ != nullptr) *err_ = std::string(path) + ": " + std::string(what);
    ok_ = false;
  }
  std::string str(const TomlValue& t, std::string_view key, std::string_view path, bool required = true) {
    const TomlValue* v = t.find(key);
    if (v == nullptr) {
      if (required) fail(path, std::string(key) + " missing");
      return {};
    }
    if (!v->is_string()) {
      fail(path, std::string(key) + " is not a string");
      return {};
    }
    return v->as_string();
  }
  std::vector<std::string> strings(const TomlValue& t, std::string_view key, std::string_view path) {
    std::vector<std::string> out;
    const TomlValue* v = t.find(key);
    if (v == nullptr) {
      fail(path, std::string(key) + " missing");
      return out;
    }
    if (!v->is_array()) {
      fail(path, std::string(key) + " is not an array");
      return out;
    }
    for (const TomlValue& e : v->as_array()) {
      if (!e.is_string()) fail(path, std::string(key) + " holds a non-string");
      else out.push_back(e.as_string());
    }
    return out;
  }
  registry::Cond cond(std::string_view text, std::string_view path) {
    registry::CondError ce;
    auto c = registry::parse_cond(text, &ce);
    if (!c) {
      fail(path, "condition: " + ce.message);
      return {};
    }
    return std::move(*c);
  }

 private:
  std::string* err_;
  bool ok_ = true;
};

std::optional<Scope> scope_of(std::string_view s) {
  static constexpr std::pair<std::string_view, Scope> kScopes[] = {
      {"GLOBAL", Scope::kGlobal}, {"CLASS", Scope::kClass},   {"PLUGIN", Scope::kPlugin},
      {"TARGET", Scope::kTarget}, {"GROUP", Scope::kGroup},   {"MODELS", Scope::kModels},
      {"META", Scope::kMeta},     {"CAMPAIGN", Scope::kCampaign}};
  for (const auto& [n, sc] : kScopes) {
    if (n == s) return sc;
  }
  return std::nullopt;
}

std::optional<registry::Layer> layer_of(std::string_view s) {
  using registry::Layer;
  static constexpr Layer kLayers[] = {Layer::kExperiment, Layer::kScenario, Layer::kReference,
                                      Layer::kUserPreference, Layer::kFileFormat};
  for (Layer l : kLayers) {
    if (registry::layer_name(l) == s) return l;
  }
  return std::nullopt;
}

std::optional<VariantClass> class_of(std::string_view s) {
  static constexpr VariantClass kClasses[] = {VariantClass::kStandard, VariantClass::kValidation,
                                              VariantClass::kExperimental};
  for (VariantClass c : kClasses) {
    if (registry::class_name(c) == s) return c;
  }
  return std::nullopt;
}

std::optional<std::uint8_t> file_bit(std::string_view s) {
  if (s == "SCENARIO") return kFileScenario;
  if (s == "PRESET") return kFilePreset;
  if (s == "CAMPAIGN") return kFileCampaign;
  if (s == "CAMPAIGN-SET") return kFileCampaignSet;
  if (s == "CLI") return kFileCli;
  return std::nullopt;
}

bool parse_since(std::string_view s, int& major, int& minor) {
  const auto dot = s.find('.');
  if (dot == std::string_view::npos) return false;
  const auto [p1, e1] = std::from_chars(s.data(), s.data() + dot, major);
  const auto [p2, e2] = std::from_chars(s.data() + dot + 1, s.data() + s.size(), minor);
  return e1 == std::errc() && e2 == std::errc() && p1 == s.data() + dot && p2 == s.data() + s.size();
}

std::optional<TomlValue> typed_value(const TomlValue& v, const TypeSpec& t) {
  TomlValue x = v;
  if (check_type(t, x).issue != TypeIssue::kNone) return std::nullopt;
  return x;
}

std::optional<RangeSpec> range_field(Reader& r, const TomlValue& t, std::string_view key, std::string_view path) {
  const TomlValue* v = t.find(key);
  if (v == nullptr) return RangeSpec{};
  if (!v->is_string()) {
    r.fail(path, std::string(key) + " is not a string");
    return std::nullopt;
  }
  auto rs = RangeSpec::parse(v->as_string());
  if (!rs) r.fail(path, std::string(key) + " does not follow the range grammar: " + v->as_string());
  return rs;
}

bool read_element(Reader& r, const TomlValue& t, Element& e) {
  e.path = r.str(t, "path", "element");
  const std::string& p = e.path;
  const auto sc = scope_of(r.str(t, "scope", p));
  if (!sc) r.fail(p, "unknown scope");
  else e.scope = *sc;
  const std::string type_text = r.str(t, "type", p);
  auto ty = parse_type(type_text);
  if (!ty) {
    r.fail(p, "type does not follow the type grammar: " + type_text);
    return false;
  }
  e.type = std::move(*ty);
  e.unit = r.str(t, "unit", p);
  if (const TomlValue* d = t.find("default")) {
    e.default_value = typed_value(*d, e.type);
    if (!e.default_value) r.fail(p, "default does not match the type");
  }
  if (const TomlValue* di = t.find("default_if")) {
    if (!di->is_array()) r.fail(p, "default_if is not an array");
    else {
      for (const TomlValue& c : di->as_array()) {
        ConditionalValue cv;
        cv.when_text = r.str(c, "when", p);
        cv.when = r.cond(cv.when_text, p);
        const TomlValue* val = c.find("value");
        auto tv = val ? typed_value(*val, e.type) : std::nullopt;
        if (!tv) r.fail(p, "default_if value does not match the type");
        else cv.value = std::move(*tv);
        e.default_if.push_back(std::move(cv));
      }
    }
  }
  if (t.find("required_if") != nullptr) {
    e.required_if_text = r.str(t, "required_if", p);
    e.required_if = r.cond(e.required_if_text, p);
  }
  if (const TomlValue* o = t.find("optional")) {
    if (!o->is_bool()) r.fail(p, "optional is not a boolean");
    else e.optional = o->as_bool();
  }
  if (auto rs = range_field(r, t, "range", p)) e.range = std::move(*rs);
  if (t.find("pattern") != nullptr) {
    e.pattern_text = r.str(t, "pattern", p);
    try {
      e.pattern = std::make_shared<const std::regex>(e.pattern_text, std::regex::ECMAScript);
    } catch (const std::regex_error&) {
      r.fail(p, "pattern is not a regular expression");
    }
  }
  if (t.find("len") != nullptr) {
    auto ls = LenSpec::parse(r.str(t, "len", p));
    if (!ls) r.fail(p, "len does not follow the len grammar");
    else e.len = std::move(*ls);
  }
  e.item = r.strings(t, "item", p);
  e.variants = r.strings(t, "variants", p);
  if (t.find("used_if") != nullptr) {
    e.used_if_text = r.str(t, "used_if", p);
    e.used_if = r.cond(e.used_if_text, p);
  }
  for (const std::string& f : r.strings(t, "files", p)) {
    const auto b = file_bit(f);
    if (!b) r.fail(p, "unknown file kind " + f);
    else e.files |= *b;
  }
  if (const auto l = layer_of(r.str(t, "layer", p))) e.layer = *l;
  else r.fail(p, "unknown layer");
  if (const TomlValue* c = t.find("class")) {
    if (c->is_string()) {
      const auto k = class_of(c->as_string());
      if (!k) r.fail(p, "unknown class " + c->as_string());
      else e.key_class = *k;
    } else if (c->is_table()) {
      for (const serial::TomlMember& m : c->as_table()) {
        const auto k = m.value.is_string() ? class_of(m.value.as_string()) : std::nullopt;
        if (!k) r.fail(p, "class of value " + m.key + " is not a class name");
        else e.value_classes.emplace_back(m.key, *k);
      }
    } else {
      r.fail(p, "class is neither a string nor a table");
    }
  }
  if (const TomlValue* h = t.find("hash")) {
    if (!h->is_bool()) r.fail(p, "hash is not a boolean");
    else e.hash = h->as_bool();
  }
  if (!parse_since(r.str(t, "since", p), e.since_major, e.since_minor)) r.fail(p, "since is not MAJOR.MINOR");
  if (const TomlValue* cv = t.find("class_values")) {
    if (!cv->is_array()) r.fail(p, "class_values is not an array");
    else {
      for (const TomlValue& c : cv->as_array()) {
        ClassSpec cs;
        cs.cls = r.str(c, "class", p);
        if (const TomlValue* d = c.find("default")) {
          cs.default_value = typed_value(*d, e.type);
          if (!cs.default_value) r.fail(p, "class default does not match the type");
        }
        if (auto rs = range_field(r, c, "range", p)) cs.range = std::move(*rs);
        e.class_values.push_back(std::move(cs));
      }
    }
  }
  if (e.item.empty()) r.fail(p, "item is empty");
  return r.ok();
}

}  // namespace

// ---------------------------------------------------------------------------------------------- types

bool TypeSpec::has_value(std::string_view v) const noexcept {
  for (const std::string& x : values) {
    if (x == v) return true;
  }
  return false;
}

const TypeSpec& TypeSpec::leaf() const noexcept {
  const TypeSpec* t = this;
  while (t->kind == Kind::kArray && t->element) t = t->element.get();
  return *t;
}

std::optional<TypeSpec> parse_type(std::string_view text) {
  TypeSpec t;
  t.text = std::string(text);
  using K = TypeSpec::Kind;
  static constexpr std::pair<std::string_view, K> kNames[] = {
      {"int64", K::kInt},           {"float64", K::kFloat},         {"bool", K::kBool},
      {"string", K::kString},       {"table", K::kTable},           {"breakpoints", K::kBreakpoints},
      {"macro-list", K::kMacroList}, {"turn-list", K::kTurnList},   {"set-list", K::kSetList},
      {"any", K::kAny}};
  for (const auto& [n, k] : kNames) {
    if (text == n) {
      t.kind = k;
      return t;
    }
  }
  if (text.size() > 6 && text.substr(0, 5) == "enum{" && text.back() == '}') {
    t.kind = K::kEnum;
    for (std::string_view v : split_list(text.substr(5, text.size() - 6), ", ")) {
      if (v.empty()) return std::nullopt;
      t.values.emplace_back(v);
    }
    return t;
  }
  if (text.size() > 7 && text.substr(0, 6) == "array<" && text.back() == '>') {
    auto inner = parse_type(text.substr(6, text.size() - 7));
    if (!inner) return std::nullopt;
    t.kind = K::kArray;
    t.element = std::make_shared<const TypeSpec>(std::move(*inner));
    return t;
  }
  return std::nullopt;
}

// ---------------------------------------------------------------------------------------------- range, len

std::optional<RangeSpec> RangeSpec::parse(std::string_view text) {
  RangeSpec r;
  r.text_ = std::string(text);
  if (text.empty()) return r;
  if (text.front() == '{') {
    if (text.back() != '}') return std::nullopt;
    r.kind_ = Kind::kSet;
    for (std::string_view n : split_list(text.substr(1, text.size() - 2), ", ")) {
      RangeNumber x;
      if (!parse_number(n, x)) return std::nullopt;
      r.set_.push_back(x);
    }
    return r;
  }
  if (text.front() == '[' || text.front() == '(') {
    const char close = text.back();
    if (close != ']' && close != ')') return std::nullopt;
    const auto parts = split_list(text.substr(1, text.size() - 2), ", ");
    if (parts.size() != 2) return std::nullopt;
    r.kind_ = Kind::kInterval;
    r.lo_open_ = text.front() == '(';
    r.hi_open_ = close == ')';
    if (parts[0] == "-inf") r.lo_inf_ = true;
    else {
      r.lo_inf_ = false;
      if (!parse_number(parts[0], r.lo_)) return std::nullopt;
    }
    if (parts[1] == "inf") r.hi_inf_ = true;
    else {
      r.hi_inf_ = false;
      if (!parse_number(parts[1], r.hi_)) return std::nullopt;
    }
    return r;
  }
  r.kind_ = Kind::kFixed;
  if (!parse_number(text, r.lo_)) return std::nullopt;
  return r;
}

bool RangeSpec::contains(const TomlValue& v) const {
  if (kind_ == Kind::kNone || !(v.is_int() || v.is_float())) return true;
  switch (kind_) {
    case Kind::kFixed:
      return cmp_value(v, lo_) == 0;
    case Kind::kSet:
      for (const RangeNumber& n : set_) {
        if (cmp_value(v, n) == 0) return true;
      }
      return false;
    case Kind::kInterval: {
      if (!lo_inf_) {
        const int c = cmp_value(v, lo_);
        if (c < 0 || (c == 0 && lo_open_)) return false;
      }
      if (!hi_inf_) {
        const int c = cmp_value(v, hi_);
        if (c > 0 || (c == 0 && hi_open_)) return false;
      }
      return true;
    }
    case Kind::kNone:
      break;
  }
  return true;
}

std::optional<LenSpec> LenSpec::parse(std::string_view text) {
  LenSpec l;
  if (text.empty()) return l;
  if (text.front() == '=') {
    l.kind = Kind::kSameAs;
    l.same_as = std::string(text.substr(1));
    return l.same_as.empty() ? std::nullopt : std::optional<LenSpec>(l);
  }
  const auto dash = text.find('-');
  if (dash == std::string_view::npos) return std::nullopt;
  const auto [p1, e1] = std::from_chars(text.data(), text.data() + dash, l.min);
  const auto [p2, e2] = std::from_chars(text.data() + dash + 1, text.data() + text.size(), l.max);
  if (e1 != std::errc() || e2 != std::errc() || p1 != text.data() + dash || p2 != text.data() + text.size() ||
      l.min > l.max) {
    return std::nullopt;
  }
  l.kind = Kind::kMinMax;
  return l;
}

// ---------------------------------------------------------------------------------------------- element

bool Element::required() const noexcept {
  return !default_value && default_if.empty() && !required_if && !optional;
}

bool Element::used_by_variant(std::string_view variant) const noexcept {
  for (const std::string& v : variants) {
    if (v == "*" || v == variant) return true;
  }
  return false;
}

VariantClass Element::class_of_value(std::string_view value) const noexcept {
  for (const auto& [v, c] : value_classes) {
    if (v == value) return c;
  }
  return VariantClass::kStandard;
}

const std::optional<TomlValue>& Element::class_default(std::string_view cls) const noexcept {
  for (const ClassSpec& c : class_values) {
    if (c.cls == cls) return c.default_value;
  }
  return default_value;
}

const std::optional<TomlValue>& Element::class_reference(std::string_view cls) const noexcept {
  const auto& own = class_default(cls);
  return !own && path.starts_with("track_class.") ? class_default("aircraft") : own;
}

const RangeSpec& Element::class_range(std::string_view cls) const noexcept {
  for (const ClassSpec& c : class_values) {
    if (c.cls == cls) return c.range;
  }
  return range;
}

std::string_view Element::name() const noexcept {
  const std::string_view p = path;
  const auto dot = p.rfind('.');
  return dot == std::string_view::npos ? p : p.substr(dot + 1);
}

// ---------------------------------------------------------------------------------------------- schema

std::optional<Schema> Schema::parse(std::string_view text, std::string* error) {
  auto parsed = serial::parse_toml(text);
  if (!parsed.ok()) {
    if (error != nullptr) *error = "schema file: " + parsed.issues.front().detail;
    return std::nullopt;
  }
  const TomlValue* list = parsed.root.find("element");
  if (list == nullptr || !list->is_array()) {
    if (error != nullptr) *error = "schema file: no [[element]] tables";
    return std::nullopt;
  }
  Schema s;
  Reader r(error);
  s.elements_.reserve(list->as_array().size());
  for (const TomlValue& t : list->as_array()) {
    Element e;
    if (!t.is_table() || !read_element(r, t, e)) {
      if (r.ok()) r.fail("element", "not a table");
      return std::nullopt;
    }
    s.elements_.push_back(std::move(e));
  }
  for (std::size_t i = 0; i < s.elements_.size(); ++i) {
    const std::string& p = s.elements_[i].path;
    if (!s.by_path_.emplace(p, i).second) {
      if (error != nullptr) *error = p + ": duplicate element";
      return std::nullopt;
    }
    for (std::size_t dot = p.find('.'); dot != std::string::npos; dot = p.find('.', dot + 1)) {
      s.tables_.insert(p.substr(0, dot));
    }
  }
  return s;
}

std::optional<Schema> Schema::load_embedded(std::string* error) {
  for (const auto& f : registry::embedded::schema_files()) {
    if (f.path == "schemas/config.schema.toml") {
      return parse(std::string_view(reinterpret_cast<const char*>(f.bytes.data()), f.bytes.size()), error);
    }
  }
  if (error != nullptr) *error = "schemas/config.schema.toml is not embedded";
  return std::nullopt;
}

const Element* Schema::find(std::string_view schema_path) const noexcept {
  const auto it = by_path_.find(std::string(schema_path));
  return it == by_path_.end() ? nullptr : &elements_[it->second];
}

SchemaMatch Schema::match(std::string_view path) const {
  if (const Element* e = find(path)) return {e, {}};
  const auto seg = segments(path);
  if (seg.size() >= 3 && seg[0] == "track_class") {
    if (const Element* e = find("track_class.*." + join_from(seg, 2))) return {e, std::string(seg[1])};
  }
  if (seg.size() >= 4 && seg[0] == "alg") {
    if (const Element* e = find("alg." + std::string(seg[1]) + ".*." + join_from(seg, 3))) {
      return {e, std::string(seg[2])};
    }
  }
  if (seg.size() >= 2 && seg[0] == "target_group") {
    const std::string field = join_from(seg, 1);
    if (is_pass_through(field)) {
      if (const Element* e = find("target." + field)) return {e, {}};
    }
  }
  return {};
}

bool Schema::is_table(std::string_view path, std::uint8_t file_bit) const {
  const auto allowed = [&](const std::string& table) {
    if (!tables_.contains(table)) return false;
    if (file_bit == 0) return true;
    const std::string prefix = table + ".";
    return std::any_of(elements_.begin(), elements_.end(), [&](const Element& e) {
      return e.allows(file_bit) && e.path.starts_with(prefix);
    });
  };
  if (allowed(std::string(path))) return true;
  const auto seg = segments(path);
  if (seg.size() >= 2 && seg[0] == "track_class") {
    std::string p = "track_class.*";
    if (seg.size() > 2) p += "." + join_from(seg, 2);
    return allowed(p);
  }
  if (seg.size() >= 3 && seg[0] == "alg") {
    std::string p = "alg." + std::string(seg[1]) + ".*";
    if (seg.size() > 3) p += "." + join_from(seg, 3);
    return allowed(p);
  }
  if (seg.size() >= 2 && seg[0] == "target_group") {
    const std::string field = join_from(seg, 1);
    return is_pass_through_table(field) && (file_bit == 0 || allowed("target." + field));
  }
  return false;
}

bool Schema::is_exact_table(std::string_view path) const { return tables_.contains(std::string(path)); }

bool Schema::is_plugin_section(std::string_view s) const { return tables_.contains("alg." + std::string(s)); }

bool Schema::is_plugin_key(std::string_view s, std::string_view name) const {
  const Element* e = find("alg." + std::string(s) + "." + std::string(name));
  return e != nullptr && e->scope == Scope::kPlugin;
}

std::vector<const Element*> Schema::plugin_elements(std::string_view s) const {
  std::vector<const Element*> out;
  const std::string prefix = "alg." + std::string(s) + ".";
  for (const Element& e : elements_) {
    if (e.path.compare(0, prefix.size(), prefix) == 0) out.push_back(&e);
  }
  return out;
}

bool is_class_name(std::string_view s) noexcept {
  if (s.empty() || s.size() > 32 || s[0] < 'a' || s[0] > 'z') return false;
  for (char c : s) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  }
  return true;
}

bool is_predefined_class(std::string_view s) noexcept { return s == "aircraft"; }

}  // namespace sim::core::config
