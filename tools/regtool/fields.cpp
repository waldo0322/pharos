// SPDX-License-Identifier: MIT
// tools/regtool/fields.cpp: the field rules of CH02 2.8.1 and registry/deviations.toml and the cross checks of
// Algorithm 2.7 (CH02 2.8.2).
#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <set>
#include <span>

#include "core/registry/cond.hpp"
#include "core/registry/ids.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/schema.hpp"
#include "regtool.hpp"

namespace sim::regtool {
namespace {

namespace reg = sim::core::registry;
using serial::TomlKind;
using serial::TomlValue;

enum class FT { kString, kInt, kBool, kStrings, kTable, kTables, kAny };

struct FieldRule {
  std::string_view name;
  FT type;
  bool required;
};

constexpr std::array<FieldRule, 24> kEntryRules = {{
    {"id", FT::kString, true},         {"version", FT::kInt, true},          {"title", FT::kString, true},
    {"area", FT::kString, true},       {"role", FT::kString, true},          {"result_impact", FT::kString, true},
    {"status", FT::kString, true},     {"basis", FT::kString, true},
    {"deviation", FT::kStrings, true}, {"adr", FT::kStrings, true},          {"default_variant", FT::kString, true},
    {"used_if", FT::kString, false},   {"layers", FT::kStrings, false},      {"chapter", FT::kString, true},
    {"domain", FT::kString, true},     {"numeric", FT::kStrings, true},      {"rng", FT::kTables, true},
    {"validation", FT::kTable, true},  {"approx", FT::kString, true},        {"code", FT::kStrings, true},
    {"equations", FT::kStrings, true}, {"citations", FT::kStrings, true},    {"variant", FT::kTables, false},
    {"param", FT::kTables, false},
}};
// CH02 2.8.1 variant: class is optional (absent = STANDARD, CH00 0.6.3).
constexpr std::array<FieldRule, 6> kVariantRules = {{{"name", FT::kString, true},
                                                     {"source", FT::kString, false},
                                                     {"tag", FT::kString, true},
                                                     {"tags", FT::kStrings, false},
                                                     {"implemented", FT::kBool, true},
                                                     {"class", FT::kString, false}}};
// CH02 2.8.1 lists every param field without marking one optional except tags; symbol, meaning_en, source, tag,
// card, hash, default and the condition fields have documented absences. since and doc are required: the reader of
// the executable reads them as required, and a registry that passes the build must load (CH02 2.8.2). layer is
// required (CH00 0.7: every parameter belongs to one layer); class is a string or a table (CH10 10.1.7), absent =
// STANDARD.
constexpr std::array<FieldRule, 27> kParamRules = {{
    {"key", FT::kString, true},       {"symbol", FT::kString, false},      {"meaning_en", FT::kString, false},
    {"unit", FT::kString, true},      {"type", FT::kString, true},         {"default", FT::kAny, false},
    {"default_if", FT::kTables, false}, {"optional", FT::kBool, false},    {"range", FT::kString, true},
    {"len", FT::kString, false},      {"pattern", FT::kString, false},     {"class_values", FT::kTables, false},
    {"source", FT::kString, false},   {"tag", FT::kString, false},         {"tags", FT::kStrings, false},
    {"layer", FT::kString, true},     {"class", FT::kAny, false},          {"card", FT::kBool, false},
    {"hash", FT::kBool, false},       {"scope", FT::kString, true},        {"files", FT::kStrings, true},
    {"item", FT::kStrings, true},     {"variants", FT::kStrings, true},    {"used_if", FT::kString, false},
    {"required_if", FT::kString, false}, {"since", FT::kString, true},     {"doc", FT::kString, true},
}};
constexpr std::array<FieldRule, 3> kClassValueRules = {{{"class", FT::kString, true},
                                                        {"default", FT::kAny, false},
                                                        {"range", FT::kString, true}}};
constexpr std::array<FieldRule, 4> kRngRules = {{{"purpose", FT::kInt, true},
                                                 {"entity", FT::kString, true},
                                                 {"index", FT::kString, true},
                                                 {"draws", FT::kString, true}}};
// PRM records in registry/deviations.toml.
constexpr std::array<FieldRule, 2> kDevMetaRules = {{{"format_version", FT::kString, true},
                                                     {"kind", FT::kString, true}}};
constexpr std::array<FieldRule, 12> kPrmRules = {{
    {"id", FT::kString, true},       {"status", FT::kString, true},     {"merged_into", FT::kString, false},
    {"category", FT::kString, false}, {"title", FT::kString, false},    {"sources", FT::kStrings, false},
    {"models", FT::kStrings, true},  {"adr", FT::kStrings, false},      {"tv", FT::kStrings, false},
    {"revert", FT::kStrings, false}, {"impact", FT::kString, false},    {"applies_when", FT::kTables, false},
}};
constexpr std::array<FieldRule, 5> kAppliesWhenRules = {{{"model", FT::kString, true},
                                                         {"variant", FT::kStrings, false},
                                                         {"key", FT::kString, false},
                                                         {"in", FT::kAny, false},
                                                         {"not_in", FT::kAny, false}}};

constexpr std::array<std::string_view, 5> kRoles = {"WORLD", "CONTROL", "PLAN", "EVAL", "INF"};
constexpr std::array<std::string_view, 3> kImpacts = {"RESULT", "ORACLE", "NONE"};
constexpr std::array<std::string_view, 3> kStatuses = {"ACTIVE", "DEFERRED", "DEPRECATED"};
constexpr std::array<std::string_view, 3> kClasses = {"STANDARD", "VALIDATION", "EXPERIMENTAL"};
constexpr std::array<std::string_view, 5> kParamLayers = {"EXPERIMENT", "SCENARIO", "REFERENCE", "USER-PREFERENCE",
                                                          "FILE-FORMAT"};
constexpr std::array<std::string_view, 4> kBases = {"SOURCE", "CORRECTED", "DERIVED", "DESIGN"};
constexpr std::array<std::string_view, 6> kTags = {"P", "S", "B", "D", "A", "U"};
constexpr std::array<std::string_view, 8> kScopes = {"GLOBAL", "CLASS", "PLUGIN", "TARGET",
                                                     "GROUP", "MODELS", "META", "CAMPAIGN"};
constexpr std::array<std::string_view, 5> kFiles = {"SCENARIO", "PRESET", "CAMPAIGN", "CAMPAIGN-SET", "CLI"};
constexpr std::array<std::string_view, 3> kLayers = {"L1", "L2", "L3"};
constexpr std::array<std::string_view, 3> kPrmStatus = {"ACTIVE", "MERGED", "WITHDRAWN"};
constexpr std::array<std::string_view, 5> kPrmCategory = {"DIFFERS", "UNSPECIFIED", "INCONSISTENT", "EXTENSION",
                                                          "TOOL"};
// CH02 2.8.1: the area of an INF entry is the area code of the chapter that holds its heading.
constexpr std::array<std::pair<std::string_view, std::string_view>, 9> kInfAreas = {{{"CH00", "DOC"},
                                                                                     {"CH02", "ARC"},
                                                                                     {"CH03", "EXE"},
                                                                                     {"CH08", "RRM"},
                                                                                     {"CH10", "SCN"},
                                                                                     {"CH12", "LOG"},
                                                                                     {"CH13", "GUI"},
                                                                                     {"CH14", "VV"},
                                                                                     {"CH15", "EXP"}}};
// The fields a config schema element shares with a registry param (CH10 10.1.7; the element's path is the key).
constexpr std::array<std::string_view, 20> kSchemaShared = {
    "scope", "type",     "unit",     "default", "default_if", "required_if", "optional", "range", "pattern", "len",
    "class_values", "item", "variants", "used_if", "files", "layer", "class", "hash", "since", "doc"};

template <std::size_t N>
bool in(std::string_view s, const std::array<std::string_view, N>& set) {
  return std::find(set.begin(), set.end(), s) != set.end();
}

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

struct Out {
  std::vector<Problem>& problems;
  void add(const std::string& where, std::string message) { problems.push_back(Problem{where, std::move(message)}); }
};

bool type_ok(const TomlValue& v, FT t) {
  switch (t) {
    case FT::kString: return v.is_string();
    case FT::kInt: return v.is_int();
    case FT::kBool: return v.is_bool();
    case FT::kTable: return v.is_table();
    case FT::kAny: return true;
    case FT::kStrings:
    case FT::kTables:
      if (!v.is_array()) return false;
      for (const TomlValue& e : v.as_array()) {
        if (t == FT::kStrings ? !e.is_string() : !e.is_table()) return false;
      }
      return true;
  }
  return false;
}

// Unknown fields, field types and required fields of one table. A value that is no table is itself a problem (an
// element of an array of tables given in another TOML form).
template <std::size_t N>
void check_fields(const TomlValue& t, const std::array<FieldRule, N>& rules, const std::string& where, Out& out,
                  std::string_view prefix = "") {
  if (!t.is_table()) {
    out.add(where, std::string(prefix) + "element is not a table");
    return;
  }
  for (const auto& m : t.as_table()) {
    const auto it = std::find_if(rules.begin(), rules.end(), [&](const FieldRule& r) { return r.name == m.key; });
    if (it == rules.end()) out.add(where, std::string(prefix) + "unknown field " + m.key);
    else if (!type_ok(m.value, it->type)) out.add(where + "/" + m.key, std::string(prefix) + "field of the wrong TOML type");
  }
  for (const FieldRule& r : rules) {
    if (r.required && !t.find(r.name)) out.add(where, std::string(prefix) + "required field " + std::string(r.name) + " missing");
  }
}

std::string str(const TomlValue& t, std::string_view name) {
  const TomlValue* v = t.find(name);
  return v && v->is_string() ? v->as_string() : std::string();
}

std::vector<std::string> strs(const TomlValue& t, std::string_view name) {
  std::vector<std::string> out;
  if (const TomlValue* v = t.find(name); v && v->is_array()) {
    for (const TomlValue& e : v->as_array()) {
      if (e.is_string()) out.push_back(e.as_string());
    }
  }
  return out;
}

std::span<const TomlValue> array_of(const TomlValue& t, std::string_view name) {
  const TomlValue* v = t.find(name);
  if (!v || !v->is_array()) return {};
  return v->as_array();
}

std::string lower_ascii(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

// Unicode scalar values of a UTF-8 string (the "characters" of a length limit).
std::size_t scalar_count(std::string_view s) {
  return static_cast<std::size_t>(
      std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

// ------------------------------------------------------------------------------------------ grammars

bool name_char(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }

// CH10 10.1.7 type grammar.
bool type_grammar(std::string_view t) {
  for (std::string_view atom : {"int64", "float64", "bool", "string", "table", "breakpoints", "macro-list", "turn-list",
                                "set-list", "any"}) {
    if (t == atom) return true;
  }
  if (t.size() > 7 && t.substr(0, 6) == "array<" && t.back() == '>') return type_grammar(t.substr(6, t.size() - 7));
  if (t.size() > 6 && t.substr(0, 5) == "enum{" && t.back() == '}') {
    std::string_view body = t.substr(5, t.size() - 6);
    while (true) {
      const auto sep = body.find(", ");
      const std::string_view n = body.substr(0, sep);
      if (n.empty() || !name_char(n[0])) return false;
      for (char c : n) {
        if (!name_char(c) && c != '_' && c != '-') return false;
      }
      if (sep == std::string_view::npos) return true;
      body.remove_prefix(sep + 2);
    }
  }
  return false;
}

std::vector<std::string> enum_values(std::string_view t) {
  std::vector<std::string> out;
  if (t.size() < 6 || t.substr(0, 5) != "enum{") return out;
  std::string_view body = t.substr(5, t.size() - 6);
  while (true) {
    const auto sep = body.find(", ");
    out.emplace_back(body.substr(0, sep));
    if (sep == std::string_view::npos) return out;
    body.remove_prefix(sep + 2);
  }
}

bool number_text(std::string_view s) {
  std::size_t i = 0;
  if (i < s.size() && s[i] == '-') ++i;
  const std::size_t d0 = i;
  while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
  bool digits = i > d0;
  if (i < s.size() && s[i] == '.') {
    ++i;
    const std::size_t f0 = i;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    digits = digits || i > f0;
  }
  if (!digits) return false;
  if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
    ++i;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
    const std::size_t e0 = i;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    if (i == e0) return false;
  }
  return i == s.size();
}

// CH10 10.1.7 range grammar.
bool range_grammar(std::string_view r) {
  if (r.empty() || number_text(r)) return true;
  if (r.front() == '{' && r.back() == '}') {
    std::string_view body = r.substr(1, r.size() - 2);
    while (true) {
      const auto sep = body.find(", ");
      if (!number_text(body.substr(0, sep))) return false;
      if (sep == std::string_view::npos) return true;
      body.remove_prefix(sep + 2);
    }
  }
  if (r.size() >= 5 && (r.front() == '[' || r.front() == '(') && (r.back() == ']' || r.back() == ')')) {
    const std::string_view body = r.substr(1, r.size() - 2);
    const auto sep = body.find(", ");
    if (sep == std::string_view::npos) return false;
    const std::string_view lo = body.substr(0, sep);
    const std::string_view hi = body.substr(sep + 2);
    return (lo == "-inf" || number_text(lo)) && (hi == "inf" || number_text(hi));
  }
  return false;
}

// CH10 10.1.7 len: "a-b" (decimal a <= b) or "=<path>".
bool len_grammar(std::string_view s) {
  if (!s.empty() && s[0] == '=') return reg::is_config_path(s.substr(1));
  const auto dash = s.find('-');
  if (dash == std::string_view::npos || s.find('-', dash + 1) != std::string_view::npos) return false;
  auto bound = [](std::string_view d, long long& x) {
    if (d.empty() || d.size() > 18 || !std::all_of(d.begin(), d.end(), [](char c) { return c >= '0' && c <= '9'; })) {
      return false;
    }
    return std::from_chars(d.data(), d.data() + d.size(), x).ec == std::errc{};
  };
  long long a = 0;
  long long b = 0;
  return bound(s.substr(0, dash), a) && bound(s.substr(dash + 1), b) && a <= b;
}

// A registry value of a CH10 10.1.7 type. Registry files are generated, and the TOML type of a value enters H_reg
// (CH02 2.8.1), so a float64 place holds a TOML float and an integer is refused there (the reader of the executable
// undoes J by type and refuses the integer form, CH02 2.8.2).
bool value_of_type(const TomlValue& v, std::string_view t) {
  if (t == "int64") return v.is_int();
  if (t == "float64") return v.is_float();
  if (t == "bool") return v.is_bool();
  if (t == "string") return v.is_string();
  if (t.substr(0, 5) == "enum{") {
    const auto vals = enum_values(t);
    return v.is_string() && std::find(vals.begin(), vals.end(), v.as_string()) != vals.end();
  }
  if (t.substr(0, 6) == "array<") {
    if (!v.is_array()) return false;
    for (const TomlValue& e : v.as_array()) {
      if (!value_of_type(e, t.substr(6, t.size() - 7))) return false;
    }
    return true;
  }
  if (t == "breakpoints") {
    if (!v.is_array()) return false;
    for (const TomlValue& e : v.as_array()) {
      if (!e.is_array() || e.as_array().size() != 2 || !e.as_array()[0].is_int() || !e.as_array()[1].is_float()) {
        return false;
      }
    }
    return true;
  }
  if (t == "table") return v.is_table();
  if (t == "macro-list" || t == "turn-list" || t == "set-list") {
    if (!v.is_array()) return false;
    for (const TomlValue& e : v.as_array()) {
      if (!e.is_table()) return false;
    }
    return true;
  }
  return t == "any";
}

std::string jcs_of(const TomlValue& v) {
  std::string s;
  (void)serial::write_jcs(serial::to_json(v), s);
  return s;
}

std::string schema_path(std::string key) {
  for (auto p = key.find(".<class>."); p != std::string::npos; p = key.find(".<class>.")) key.replace(p, 9, ".*.");
  return key;
}

bool chapter_key(std::string_view c) {
  if (c.size() == 4 && c.substr(0, 2) == "CH" && c[2] >= '0' && c[2] <= '1' && c[3] >= '0' && c[3] <= '9') {
    return c <= "CH15";
  }
  if (c.size() == 4 && c.substr(0, 3) == "APP" && c[3] >= 'A' && c[3] <= 'G') return true;
  return c == "IDX1";
}

std::string_view inf_area(std::string_view chapter) {
  for (const auto& [ch, area] : kInfAreas) {
    if (ch == chapter) return area;
  }
  return {};
}

std::vector<std::string> variant_names_of(const TomlValue& entry) {
  std::vector<std::string> out;
  for (const TomlValue& v : array_of(entry, "variant")) out.push_back(str(v, "name"));
  return out;
}

// The message of a variant or param source of the wrong form; ext: the entry is an extension entry (ALG-EXT-).
std::string source_form(bool ext) {
  return ext ? "source of the wrong form (citations, ADR IDs or EXT:<label> joined by \"; \")"
             : "source of the wrong form (citations or ADR IDs joined by \"; \")";
}

// ext: the variant belongs to an extension entry (ALG-EXT-), whose source may also hold EXT:<label>.
void check_variant(const TomlValue& v, bool ext, const std::string& vw, Out& out) {
  check_fields(v, kVariantRules, vw, out);
  if (!v.is_table()) return;
  if (!reg::is_variant_name(str(v, "name"))) out.add(vw, "variant name of the wrong form");
  if (!in(str(v, "tag"), kTags)) out.add(vw, "tag outside P, S, B, D, A, U");
  for (const std::string& t : strs(v, "tags")) {
    if (!in(t, kTags)) out.add(vw, "tags element outside P, S, B, D, A, U");
  }
  if (const TomlValue* src = v.find("source"); src && src->is_string() && !reg::is_source(src->as_string(), ext)) {
    out.add(vw, source_form(ext));
  }
  if (v.find("class") && !in(str(v, "class"), kClasses)) out.add(vw, "class outside STANDARD, VALIDATION, EXPERIMENTAL");
}

// CH10 10.1.7 class of a param: a string (the key's own class), or for an enumeration type (also array<enum{...}>)
// a table whose names are values of the type and whose values are classes.
void check_param_class(const TomlValue& p, std::string_view type, const std::string& pw, Out& out) {
  const TomlValue* c = p.find("class");
  if (!c) return;
  if (c->is_string()) {
    if (!in(c->as_string(), kClasses)) out.add(pw, "class outside STANDARD, VALIDATION, EXPERIMENTAL");
    return;
  }
  if (!c->is_table()) {
    out.add(pw + "/class", "class is neither a string nor a table");
    return;
  }
  std::string_view inner = type;
  while (inner.size() > 7 && inner.substr(0, 6) == "array<" && inner.back() == '>') inner = inner.substr(6, inner.size() - 7);
  const auto values = enum_values(inner);
  if (values.empty()) out.add(pw + "/class", "a class table on a key that is no enumeration");
  for (const auto& m : c->as_table()) {
    if (!values.empty() && std::find(values.begin(), values.end(), m.key) == values.end()) {
      out.add(pw + "/class", "class table names " + m.key + ", which is no value of " + std::string(type));
    }
    if (!m.value.is_string() || !in(m.value.as_string(), kClasses)) {
      out.add(pw + "/class", "class of value " + m.key + " is outside STANDARD, VALIDATION, EXPERIMENTAL");
    }
  }
}

// ------------------------------------------------------------------------------------------ condition checks

struct CondUse {
  std::string where;
  std::string text;
  bool allow_declared;
  std::string element_scope;  // TARGET or GROUP for required_if / default_if of element keys (CH10 10.1.6a)
};

struct ParamRef {
  const TomlValue* param;
  const TomlValue* entry;
  std::string file;
};

struct Registry {
  std::map<std::string, const TomlValue*> entries;                  // ID -> entry
  std::map<std::string, std::vector<std::string>> variants;         // ID -> variant names
  std::map<std::string, ParamRef> params;                           // key -> param
  std::map<std::string, const TomlValue*> schema;                   // schema path -> element
};

// The type of a configuration path: a registry param, else a config schema element ("" when neither holds it).
std::string type_of_path(const Registry& r, const std::string& path) {
  if (auto it = r.params.find(path); it != r.params.end()) return str(*it->second.param, "type");
  if (auto it = r.schema.find(schema_path(path)); it != r.schema.end()) return str(*it->second, "type");
  return {};
}

bool known_path(const Registry& r, const std::string& path) {
  return r.params.count(path) != 0 || r.schema.count(schema_path(path)) != 0;
}

// A key-atom path as the resolver reads it: in element evaluation an unprefixed path is a field of the element
// (CH10 10.1.6a); a group condition may also name a field the group passes to its members (CH10 10.3.7).
std::string resolve_key_path(const Registry& r, const std::string& path, std::string_view element_scope) {
  const bool prefixed = starts_with(path, "target.") || starts_with(path, "target_group.");
  if (element_scope.empty() || prefixed) return path;
  const std::string own = (element_scope == "TARGET" ? "target." : "target_group.") + path;
  if (element_scope == "GROUP" && !known_path(r, own) && known_path(r, "target." + path)) return "target." + path;
  return own;
}

// ------------------------------------------------------------------------------------------ deviations.toml

void check_deviations(const std::string& path, const TomlValue& tree, const Registry& r, Out& out) {
  for (const auto& m : tree.as_table()) {
    if (m.key != "meta" && m.key != "prm") out.add(path, "PRM_SCHEMA: unknown table " + m.key);
  }
  if (const TomlValue* meta = tree.find("meta")) check_fields(*meta, kDevMetaRules, path + "/meta", out, "PRM_SCHEMA: ");
  const TomlValue* prm = tree.find("prm");
  if (!prm) return;
  if (!type_ok(*prm, FT::kTables)) {
    out.add(path, "PRM_SCHEMA: prm is not an array of tables");
    return;
  }
  std::set<std::string> seen;
  for (const TomlValue& p : prm->as_array()) {
    const std::string id = str(p, "id");
    const std::string w = path + "/prm/" + id;
    check_fields(p, kPrmRules, w, out, "PRM_SCHEMA: ");
    if (!reg::is_prm_id(id) || !seen.insert(id).second) out.add(w, "PRM_SCHEMA: id malformed or repeated");
    const std::string st = str(p, "status");
    if (!in(st, kPrmStatus)) out.add(w, "PRM_SCHEMA: status outside the enumeration");
    if ((st == "MERGED") != (p.find("merged_into") != nullptr)) out.add(w, "PRM_SCHEMA: merged_into rule");
    if (p.find("merged_into") && !reg::is_prm_id(str(p, "merged_into"))) out.add(w, "PRM_SCHEMA: merged_into is no PRM ID");
    if (st == "ACTIVE") {
      for (std::string_view f : {"category", "title", "sources", "impact"}) {
        if (!p.find(f)) out.add(w, "PRM_SCHEMA: required field " + std::string(f) + " missing");
      }
    }
    if (p.find("category") && !in(str(p, "category"), kPrmCategory)) {
      out.add(w, "PRM_SCHEMA: category outside the enumeration");
    }
    for (std::string_view f : {"title", "impact"}) {
      const std::string text = str(p, f);
      const std::size_t limit = f == "title" ? 120 : 200;
      if (scalar_count(text) > limit || text.find('\n') != std::string::npos) {
        out.add(w, "PRM_SCHEMA: " + std::string(f) + " is not one line of at most " + std::to_string(limit) + " characters");
      }
    }
    for (const std::string& s : strs(p, "sources")) {
      if (!reg::is_citation(s.substr(0, s.find(' ')))) out.add(w, "PRM_SCHEMA: sources element without a bib key: " + s);
    }
    for (const std::string& a : strs(p, "adr")) {
      if (!reg::is_adr_id(a)) out.add(w, "PRM_SCHEMA: adr element is no ADR ID: " + a);
    }
    for (const std::string& t : strs(p, "tv")) {
      if (!reg::is_tv_id(t)) out.add(w, "PRM_SCHEMA: tv element is no TV ID: " + t);
    }
    for (const std::string& v : strs(p, "revert")) {
      const auto eq = v.find(" = ");
      const auto colon = v.rfind(':');
      const bool setting = eq != std::string::npos && reg::is_config_path(v.substr(0, eq)) && eq + 3 < v.size();
      const bool variant = colon != std::string::npos && reg::is_item_id(v.substr(0, colon)) &&
                           reg::is_variant_name(v.substr(colon + 1));
      if (!setting && !variant) out.add(w, "PRM_SCHEMA: revert element is neither <item_id>:<variant> nor <key> = <value>");
    }
    const auto models = strs(p, "models");
    std::set<std::string> seen_models;
    for (const std::string& m : models) {
      if (!seen_models.insert(m).second) out.add(w, "PRM_SCHEMA: models names " + m + " twice");
      auto it = r.entries.find(m);
      if (it == r.entries.end() || str(*it->second, "status") == "DEPRECATED") out.add(w, "PRM_UNKNOWN_MODEL " + m);
    }
    for (const TomlValue& x : array_of(p, "applies_when")) {
      const std::string aw = w + "/applies_when";
      check_fields(x, kAppliesWhenRules, aw, out, "PRM_SCHEMA: ");
      const std::string model = str(x, "model");
      if (std::find(models.begin(), models.end(), model) == models.end()) {
        out.add(aw, "PRM_SCHEMA: applies_when.model is not in models");
      }
      const auto vit = r.variants.find(model);
      const std::vector<std::string> none;
      const std::vector<std::string>& names = vit == r.variants.end() ? none : vit->second;
      for (const std::string& v : strs(x, "variant")) {
        if (std::find(names.begin(), names.end(), v) == names.end()) {
          out.add(aw, "PRM_SCHEMA: applies_when.variant " + v + " is no variant of " + model);
        }
      }
      const bool has_in = x.find("in") != nullptr;
      const bool has_not_in = x.find("not_in") != nullptr;
      if (!x.find("key")) {
        if (has_in || has_not_in) out.add(aw, "PRM_SCHEMA: in and not_in need key");
        continue;
      }
      if (has_in == has_not_in) out.add(aw, "PRM_SCHEMA: key needs exactly one of in, not_in");
      const std::string key = str(x, "key");
      std::string type;
      std::vector<std::string> model_variants;
      bool model_key = false;
      if (starts_with(key, "models.")) {
        const std::string item = key.substr(7);
        model_key = r.entries.count(item) != 0;
        if (auto it = r.variants.find(item); it != r.variants.end()) model_variants = it->second;
        if (!model_key) out.add(aw, "PRM_SCHEMA: key models.<ID> names no registry entry: " + key);
      } else if (auto it = r.params.find(key); it != r.params.end()) {
        type = str(*it->second.param, "type");
        if (type == "float64") out.add(aw, "PRM_SCHEMA: key " + key + " of type float64 cannot be used in applies_when");
      } else {
        out.add(aw, "PRM_SCHEMA: key is neither a registry parameter key nor models.<ID>: " + key);
      }
      for (std::string_view f : {"in", "not_in"}) {
        const TomlValue* list = x.find(f);
        if (!list) continue;
        if (!list->is_array()) {
          out.add(aw, "PRM_SCHEMA: " + std::string(f) + " is not an array");
          continue;
        }
        for (const TomlValue& e : list->as_array()) {
          const bool ok = model_key ? e.is_string() && std::find(model_variants.begin(), model_variants.end(),
                                                                 e.as_string()) != model_variants.end()
                                    : type.empty() || value_of_type(e, type);
          if (!ok) out.add(aw, "PRM_SCHEMA: " + std::string(f) + " element does not match the key");
        }
      }
    }
  }
}

}  // namespace

void check_registry(const std::vector<ParsedFile>& files, const serial::TomlValue* config_schema,
                    const std::vector<std::string>& plugin_ids, std::vector<Problem>& problems) {
  Out out{problems};
  Registry r;
  std::vector<CondUse> conds;
  std::vector<std::pair<std::string, const TomlValue*>> deviations;
  if (config_schema) {
    for (const TomlValue& el : array_of(*config_schema, "element")) r.schema.emplace(str(el, "path"), &el);
  }

  for (const ParsedFile& f : files) {
    const TomlValue* meta = f.tree.find("meta");
    if (!meta || !meta->is_table()) {
      out.add(f.path, "required table meta missing");
      continue;
    }
    const std::string kind = str(*meta, "kind");
    const std::string fv = str(*meta, "format_version");
    if (!reg::is_format_version(fv)) out.add(f.path + "/meta", "format_version is not MAJOR.MINOR");
    if (kind == "MODEL-DATA") {
      for (const auto& m : meta->as_table()) {
        if (m.key != "kind" && m.key != "format_version") out.add(f.path + "/meta", "unknown field " + m.key);
      }
      if (!starts_with(f.path, "registry/data/")) {
        out.add(f.path, "a MODEL-DATA file sits under registry/data/ (CH02 2.8.1, CH10 10.0.3)");
      }
      continue;
    }
    if (kind == "DEVIATIONS") {
      if (f.path != "registry/deviations.toml") out.add(f.path, "the DEVIATIONS file is registry/deviations.toml (CH02 2.8.1)");
      deviations.emplace_back(f.path, &f.tree);
      continue;
    }
    if (kind != "REGISTRY") {
      out.add(f.path + "/meta", "kind is not REGISTRY, MODEL-DATA or DEVIATIONS");
      continue;
    }
    const std::string area = str(*meta, "area");
    for (const auto& m : meta->as_table()) {
      if (m.key != "kind" && m.key != "format_version" && m.key != "area") {
        out.add(f.path + "/meta", "unknown field " + m.key);
      }
    }
    if (!reg::is_area_code(area)) out.add(f.path + "/meta", "area is no area code");
    else if (f.path != "registry/" + lower_ascii(area) + ".toml") {
      out.add(f.path, "an area file is registry/<area>.toml with the area of meta.area in lower case (CH02 2.8.1)");
    }
    for (const auto& m : f.tree.as_table()) {
      if (m.key != "meta" && m.key != "entry") out.add(f.path, "unknown table " + m.key);
    }
    const TomlValue* es = f.tree.find("entry");
    if (!es) continue;
    if (!es->is_array()) {
      out.add(f.path, "entry is not an array of tables");
      continue;
    }
    std::size_t idx = 0;
    for (const TomlValue& e : es->as_array()) {
      const std::string id = str(e, "id");
      const std::string where = f.path + "/entry/" + (id.empty() ? std::to_string(idx) : id);
      ++idx;
      if (!e.is_table()) {
        out.add(where, "entry is not a table");
        continue;
      }
      const std::string status = str(e, "status");
      check_fields(e, kEntryRules, where, out);
      // CH02 2.8.1 used_if row (required on ACTIVE entries) and CH00 0.6.3: an entry that is not
      // ACTIVE cannot be chosen and has no used_if.
      const bool active = status == "ACTIVE";
      if (active && !e.find("used_if")) out.add(where, "required field used_if missing (ACTIVE entry)");
      if (!active && e.find("used_if")) out.add(where, "used_if on an entry that is not ACTIVE");
      // identity
      if (!reg::is_item_id(id)) out.add(where, "id does not follow the MDL, ALG or INF form");
      if (const TomlValue* v = e.find("version"); !v || !v->is_int() || reg::item_version(id) != v->as_int()) {
        out.add(where, "version differs from the -v<k> of the id");
      }
      if (r.entries.count(id)) out.add(where, "duplicate entry id");
      r.entries[id] = &e;
      const bool ext = reg::is_extension_id(id);
      const std::string chapter = str(e, "chapter");
      const std::string expect_area = reg::is_mdl_id(id) ? std::string(reg::mdl_area(id))
                                     : reg::is_alg_id(id) ? std::string("ALG")
                                                          : std::string(inf_area(chapter));
      if (str(e, "area") != area) out.add(where, "area differs from meta.area");
      if (reg::is_inf_id(id) && expect_area.empty()) out.add(where, "the chapter of an INF entry has no INF area (CH02 2.8.1)");
      else if (!expect_area.empty() && area != expect_area) out.add(where, "area differs from the area of the id or chapter");
      if (!in(str(e, "role"), kRoles)) out.add(where, "role outside the enumeration");
      if (!in(status, kStatuses)) out.add(where, "status outside the enumeration");
      if (!chapter_key(chapter) && !(ext && chapter == "EXT")) out.add(where, "chapter is no document key");
      for (const std::string& c : strs(e, "citations")) {
        if (!reg::is_citation(c)) out.add(where + "/citations", "citation of the wrong form: " + c);
      }
      if (reg::is_alg_id(id)) {
        const auto layers = strs(e, "layers");
        if (layers.empty()) out.add(where, "ALG entry without layers");
        for (const std::string& l : layers) {
          if (!in(l, kLayers)) out.add(where + "/layers", "layer outside L1, L2, L3");
        }
      } else if (e.find("layers")) {
        out.add(where, "layers on an entry that is not ALG");
      }
      if (!in(str(e, "result_impact"), kImpacts)) out.add(where, "result_impact outside the enumeration");
      if (!in(str(e, "basis"), kBases)) out.add(where, "basis outside the enumeration");
      for (const std::string& p : strs(e, "deviation")) {
        if (!reg::is_prm_id(p)) out.add(where + "/deviation", "not a PRM ID: " + p);
      }
      for (const std::string& a : strs(e, "adr")) {
        if (!reg::is_adr_id(a) && !(ext && reg::is_ext_label(a))) out.add(where + "/adr", "not an ADR ID: " + a);
      }
      for (const std::string& q : strs(e, "equations")) {
        if (!reg::is_eq_id(q)) out.add(where + "/equations", "not an EQ ID: " + q);
      }
      if (const TomlValue* val = e.find("validation"); val && val->is_table()) {
        for (const auto& m : val->as_table()) {
          if (m.key != "tv" && m.key != "tst") out.add(where + "/validation", "unknown field " + m.key);
          else if (!type_ok(m.value, FT::kStrings)) out.add(where + "/validation/" + m.key, "field of the wrong TOML type");
        }
        for (const std::string& x : strs(*val, "tv")) {
          if (!reg::is_tv_id(x)) out.add(where + "/validation", "not a TV ID: " + x);
        }
        for (const std::string& x : strs(*val, "tst")) {
          if (!reg::is_tst_id(x)) out.add(where + "/validation", "not a TST ID: " + x);
        }
        if (!val->find("tv") || !val->find("tst")) out.add(where + "/validation", "tv and tst are required");
      }
      for (const TomlValue& x : array_of(e, "rng")) check_fields(x, kRngRules, where + "/rng", out);
      // variants
      std::vector<std::string> vnames;
      for (const TomlValue& v : array_of(e, "variant")) {
        const std::string vn = str(v, "name");
        const std::string vw = where + "/variant/" + vn;
        check_variant(v, ext, vw, out);
        if (std::find(vnames.begin(), vnames.end(), vn) != vnames.end()) out.add(vw, "duplicate variant name");
        vnames.push_back(vn);
      }
      r.variants[id] = vnames;
      const std::string dv = str(e, "default_variant");
      if (!dv.empty() && std::find(vnames.begin(), vnames.end(), dv) == vnames.end()) {
        out.add(where, "default_variant is not a variant name");
      }
      if (active) conds.push_back(CondUse{where + "/used_if", str(e, "used_if"), false, {}});
      if (active && reg::is_alg_id(id) && str(e, "used_if") != "plugin " + id) {
        out.add(where, "used_if of an ALG entry is not \"plugin " + id + "\"");
      }
      // params
      for (const TomlValue& p : array_of(e, "param")) {
        const std::string key = str(p, "key");
        const std::string pw = where + "/param/" + key;
        check_fields(p, kParamRules, pw, out);
        if (!p.is_table()) continue;
        if (!reg::is_param_key(key)) out.add(pw, "key of the wrong form");
        if (r.params.count(key)) out.add(pw, "param key declared twice in the registry");
        r.params[key] = ParamRef{&p, &e, f.path};
        const std::string type = str(p, "type");
        if (!type_grammar(type)) out.add(pw, "type outside the CH10 10.1.7 grammar");
        const TomlValue* dflt = p.find("default");
        if (dflt && type_grammar(type) && !value_of_type(*dflt, type)) out.add(pw, "default does not match the type");
        if (!range_grammar(str(p, "range"))) out.add(pw, "range outside the CH10 10.1.7 grammar");
        if (p.find("layer") && !in(str(p, "layer"), kParamLayers)) {
          out.add(pw, "layer outside EXPERIMENT, SCENARIO, REFERENCE, USER-PREFERENCE, FILE-FORMAT");
        }
        check_param_class(p, type, pw, out);
        if (p.find("len") && !len_grammar(str(p, "len"))) out.add(pw, "len is neither a-b (a <= b) nor =<path>");
        if (p.find("pattern")) {
          if (auto why = serial::check_pattern_subset(str(p, "pattern"))) out.add(pw, "pattern: " + *why);
        }
        const std::string tag = str(p, "tag");
        if (!tag.empty() && !in(tag, kTags)) out.add(pw, "tag outside P, S, B, D, A, U");
        for (const std::string& t : strs(p, "tags")) {
          if (!in(t, kTags)) out.add(pw, "tags element outside P, S, B, D, A, U");
        }
        if ((dflt || p.find("default_if")) && tag.empty()) out.add(pw, "a param with a default needs a tag");
        if (const TomlValue* src = p.find("source"); src && src->is_string() && !reg::is_source(src->as_string(), ext)) {
          out.add(pw, source_form(ext));
        }
        const std::string scope = str(p, "scope");
        if (!in(scope, kScopes)) out.add(pw, "scope outside the enumeration");
        for (const std::string& fk : strs(p, "files")) {
          if (!in(fk, kFiles)) out.add(pw, "files element outside the enumeration");
        }
        if (p.find("class_values") && scope != "CLASS") out.add(pw, "class_values on a key whose scope is not CLASS");
        for (const TomlValue& x : array_of(p, "class_values")) {
          check_fields(x, kClassValueRules, pw + "/class_values", out);
          if (!range_grammar(str(x, "range"))) out.add(pw + "/class_values", "range outside the grammar");
          if (const TomlValue* d = x.find("default"); d && !value_of_type(*d, type)) {
            out.add(pw + "/class_values", "default does not match the type");
          }
        }
        // variants: "*" alone, or variants of the item that defines the key (the resolver's activity rule reads
        // the run variant of item[0], CH10 10.1.6a)
        const auto pvars = strs(p, "variants");
        for (const std::string& v : pvars) {
          const bool star = v == "*";
          if (star ? pvars.size() != 1 : std::find(vnames.begin(), vnames.end(), v) == vnames.end()) {
            out.add(pw + "/variants", star ? "\"*\" is not the only element" : "names no variant of " + id + ": " + v);
          }
        }
        const auto items = strs(p, "item");
        if (items.empty() || items[0] != id) out.add(pw, "item[0] is not the entry that holds the param");
        const std::string element_scope = scope == "TARGET" || scope == "GROUP" ? scope : std::string();
        if (p.find("used_if")) conds.push_back(CondUse{pw + "/used_if", str(p, "used_if"), false, {}});
        if (p.find("required_if")) conds.push_back(CondUse{pw + "/required_if", str(p, "required_if"), true, element_scope});
        for (const TomlValue& x : array_of(p, "default_if")) {
          conds.push_back(CondUse{pw + "/default_if", str(x, "when"), true, element_scope});
          const TomlValue* val = x.find("value");
          if (!val || !value_of_type(*val, type)) out.add(pw + "/default_if", "value does not match the type");
        }
        // schema equality: every field the element shares
        if (config_schema) {
          const auto it = r.schema.find(schema_path(key));
          if (it == r.schema.end()) {
            out.add(pw, "key missing in schemas/config.schema.toml");
          } else {
            for (std::string_view field : kSchemaShared) {
              const TomlValue* a = it->second->find(field);
              const TomlValue* b = p.find(field);
              if ((a == nullptr) != (b == nullptr) || (a && jcs_of(*a) != jcs_of(*b))) {
                out.add(pw, std::string(field) + " differs from schemas/config.schema.toml");
              }
            }
          }
        }
      }
    }
  }
  // item references
  for (const auto& [key, ref] : r.params) {
    for (const std::string& it : strs(*ref.param, "item")) {
      if (!r.entries.count(it)) out.add(ref.file + "/param/" + key, "item names no registry entry: " + it);
    }
  }
  // conditions
  auto activity_has_key_atom = [&](const std::string& path) -> bool {
    auto it = r.params.find(path);
    if (it == r.params.end()) return false;
    std::vector<std::string> texts;
    if (const TomlValue* u = it->second.param->find("used_if")) texts.push_back(u->is_string() ? u->as_string() : "");
    else {
      for (const std::string& item : strs(*it->second.param, "item")) {
        if (auto e = r.entries.find(item); e != r.entries.end()) texts.push_back(str(*e->second, "used_if"));
      }
    }
    for (const std::string& t : texts) {
      if (auto c = reg::parse_cond(t); c && reg::uses_atom(*c, reg::AtomKind::kKeyEq)) return true;
    }
    return false;
  };
  for (const CondUse& u : conds) {
    reg::CondError err;
    const auto c = reg::parse_cond(u.text, &err);
    if (!c) {
      out.add(u.where, "does not parse as cond (CH10 10.1.6a): " + err.message);
      continue;
    }
    if (!u.allow_declared && (reg::uses_atom(*c, reg::AtomKind::kDeclared) || reg::uses_atom(*c, reg::AtomKind::kUndeclared))) {
      out.add(u.where, "declared and undeclared are allowed only in required_if and default_if");
    }
    for (const auto& term : c->terms) {
      for (const reg::Atom& a : term) {
        const bool variant_atom = a.kind == reg::AtomKind::kVariantEq || a.kind == reg::AtomKind::kVariantNe;
        if ((variant_atom || a.kind == reg::AtomKind::kPlugin) && !r.entries.count(a.subject)) {
          out.add(u.where, "names no registry ID: " + a.subject);
        } else if (variant_atom) {
          const auto& names = r.variants[a.subject];
          if (std::find(names.begin(), names.end(), a.value) == names.end()) {
            out.add(u.where, "names no variant of " + a.subject + ": " + a.value);
          }
        }
        if (a.kind != reg::AtomKind::kKeyEq) continue;
        const std::string path = resolve_key_path(r, a.subject, u.element_scope);
        if (config_schema) {
          if (!known_path(r, path)) {
            out.add(u.where, "key atom names no configuration key: " + a.subject);
          } else if (const auto vals = enum_values(type_of_path(r, path));
                     !vals.empty() && std::find(vals.begin(), vals.end(), a.value) == vals.end()) {
            out.add(u.where, "key atom value " + a.value + " is outside the enumeration of " + path);
          }
        }
        if (activity_has_key_atom(path)) out.add(u.where, "key " + path + " has a key atom in its own activity condition");
      }
    }
  }
  // SIM_PLUGIN_LIST
  for (const std::string& id : plugin_ids) {
    auto it = r.entries.find(id);
    if (it == r.entries.end() || !reg::is_alg_id(id)) out.add("SIM_PLUGIN_LIST", id + " is no ALG entry of the registry");
  }
  // registry/deviations.toml
  for (const auto& [path, tree] : deviations) check_deviations(path, *tree, r, out);
}

}  // namespace sim::regtool
