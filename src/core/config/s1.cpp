// SPDX-License-Identifier: MIT
// src/core/config/s1.cpp (sim_core). See s1.hpp.
#include "core/config/s1.hpp"

#include <algorithm>
#include <charconv>

#include "core/config/values.hpp"

namespace sim::core::config {
namespace {

using serial::TomlValue;

constexpr std::int64_t kMinSetIntervalUs = 100000;  // Lower bound of the EDF period table (CH09 9.2.3).
// CH11 11.3 / CH10 10.5.2 rule 20: test-harness switches such as test.eval.prepoint_off are outside the registry
// and the schema. S1 checks only that test is a table. S2 accepts it only with meta.purpose = TEST.
constexpr std::string_view kTestSection = "test";
// Array keys whose range cell says "no duplicates": each repeated element is CFG_RANGE at S1 (CH10 10.2.2
// meta.presets, CH08 8.6.3 radar_control.policy_may_change). The range grammar of 10.1.7 has no form for it.
constexpr std::string_view kNoDuplicateKeys[] = {"meta.presets", "radar_control.policy_may_change"};

// Unicode scalar values of a UTF-8 string (the len of a string key, CH10 10.1.7): bytes that do not continue a
// sequence (S0 checked the encoding).
std::size_t scalar_count(std::string_view s) noexcept {
  std::size_t n = 0;
  for (char c : s) n += (static_cast<unsigned char>(c) & 0xC0) != 0x80 ? 1 : 0;
  return n;
}

bool bare_key(std::string_view k) noexcept {
  if (k.empty()) return false;
  for (char c : k) {
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
      return false;
    }
  }
  return true;
}

std::string_view role_kind(LayerRole r) noexcept { return r == LayerRole::kPreset ? "PRESET" : "SCENARIO"; }

bool starts_with(std::string_view s, std::string_view p) noexcept { return s.substr(0, p.size()) == p; }

// "MAJOR.MINOR" without leading zeros (CH10 10.1.10).
bool parse_version(std::string_view s, int& major, int& minor) {
  const auto dot = s.find('.');
  if (dot == std::string_view::npos || dot == 0 || dot + 1 >= s.size()) return false;
  const std::string_view a = s.substr(0, dot), b = s.substr(dot + 1);
  for (std::string_view x : {a, b}) {
    if (x.size() > 1 && x[0] == '0') return false;
    for (char c : x) {
      if (c < '0' || c > '9') return false;
    }
  }
  const auto [p1, e1] = std::from_chars(a.data(), a.data() + a.size(), major);
  const auto [p2, e2] = std::from_chars(b.data(), b.data() + b.size(), minor);
  return e1 == std::errc() && e2 == std::errc() && p1 == a.data() + a.size() && p2 == b.data() + b.size();
}

bool printable_ascii(std::string_view s) noexcept {
  for (char c : s) {
    const auto u = static_cast<unsigned char>(c);
    if (u < 0x20 || u > 0x7E) return false;
  }
  return true;
}

bool strings_ascii(const TomlValue& v) {
  if (v.is_string()) return printable_ascii(v.as_string());
  if (v.is_array()) {
    for (const TomlValue& e : v.as_array()) {
      if (!strings_ascii(e)) return false;
    }
  }
  if (v.is_table()) {
    for (const serial::TomlMember& m : v.as_table()) {
      if (!strings_ascii(m.value)) return false;
    }
  }
  return true;
}

class Checker {
 public:
  Checker(const Schema& s, Layer& l, const S1Options& o, ValidationLog& log) : schema_(s), layer_(l), opt_(o), log_(log) {}

  void file() {
    TomlValue& root = layer_.tree;
    // A failing check does not stop the other rules of the stage (10.1.5): a file without [meta] is still checked
    // section by section.
    header(root);
    std::vector<std::string> drop;
    for (serial::TomlMember& m : root.as_table()) {
      if (!bare_key(m.key)) {
        if (unknown(m.key, m.value)) drop.push_back(m.key);
        continue;
      }
      if (m.key == "meta") {
        if (m.value.is_table()) meta(m.value);
      } else if (m.key == "target" || m.key == "target_group") elements(m.key, m.value);
      else if (m.key == "models") models(m.value, m.key);
      else if (m.key == kTestSection) {
        if (!m.value.is_table()) error("CFG_TYPE", m.key, m.value, "test must be a table");
      } else if (member(m, "", "")) drop.push_back(m.key);
    }
    for (const std::string& k : drop) root.erase(k);
  }

  void assignment(Assignment& a) {
    const auto path = parse_path(a.path);
    if (!path) return;  // CFG_PATH at S2
    const std::string plain = path->plain();
    const std::string_view first = path->segments.front().name;
    if (first == "meta") {
      error("CFG_SECTION_NOT_ALLOWED", a.path, a.value, "[meta] cannot be set by layers 4 and 5 (CH10 10.2.1)");
      return;
    }
    if (first == kTestSection) {
      if (a.path == kTestSection && !a.value.is_table()) error("CFG_TYPE", a.path, a.value, "test must be a table");
      return;
    }
    if (first == "models" && path->segments.size() == 2) {
      if (!a.value.is_string()) error("CFG_TYPE", a.path, a.value, "a [models] value is a variant name string");
      return;
    }
    if (first == "models" && path->segments.size() == 1) {
      models(a.value, a.path);   // the same rule as [models] in a file: item IDs and variants are judged at S2
      return;
    }
    if (a.value.is_table() && schema_.is_table(plain)) {
      std::vector<std::string> drop;
      for (serial::TomlMember& c : a.value.as_table()) {
        if (member(c, plain, a.path)) drop.push_back(c.key);
      }
      for (const std::string& k : drop) a.value.erase(k);
      return;
    }
    const SchemaMatch m = schema_.match(plain);
    if (m.element == nullptr) {
      a.dropped = unknown_subtree(a.value, plain, a.path);
      return;
    }
    a.dropped = leaf(a.path, a.value, m);
  }

 private:
  // ---------------------------------------------------------------------------------------- messages
  void error(std::string_view rule, const std::string& path, const TomlValue& v, std::string text) {
    log_.error(Stage::kS1, rule, layer_.at(v.pos()), path, value_text(v), std::move(text));
  }
  void error_novalue(std::string_view rule, const std::string& path, serial::SourcePos p, std::string text) {
    log_.error(Stage::kS1, rule, layer_.at(p), path, "-", std::move(text));
  }
  // CFG_UNKNOWN_KEY; true when the key is dropped (warning mode).
  bool unknown(const std::string& path, const TomlValue& v) {
    if (opt_.allow_unknown_keys) {
      log_.warning(Stage::kS1, "CFG_UNKNOWN_KEY", layer_.at(v.pos()), path, value_text(v), "key is not in the schema");
      return true;
    }
    error("CFG_UNKNOWN_KEY", path, v, "key is not in the schema");
    return false;
  }
  // Every leaf of a table no schema path continues; true when the subtree is dropped.
  bool unknown_subtree(const TomlValue& t, const std::string& path, const std::string& disp) {
    if (!t.is_table() || t.as_table().empty()) return unknown(disp, t);
    bool dropped = true;
    for (const serial::TomlMember& m : t.as_table()) {
      dropped &= unknown_subtree(m.value, join_key(path, m.key), join_key(disp, m.key));
    }
    return dropped;
  }

  // ---------------------------------------------------------------------------------------- header
  void header(TomlValue& root) {
    TomlValue* meta = root.find("meta");
    if (meta == nullptr || !meta->is_table()) {
      error_novalue("CFG_FILE_KIND", "meta", meta ? meta->pos() : serial::SourcePos{}, "the file has no [meta] table");
      layer_.format_minor = kFormatMinor;   // the sections are checked against the program's format
      return;
    }
    const TomlValue* kind = meta->find("kind");
    if (kind == nullptr) {
      error_novalue("CFG_FILE_KIND", "meta.kind", meta->pos(), "meta.kind is not declared");
    } else if (!kind->is_string() || kind->as_string() != role_kind(layer_.role)) {
      error("CFG_FILE_KIND", "meta.kind", *kind,
            "the file is read as a " + std::string(role_kind(layer_.role)) + " file");
    }
    const TomlValue* fv = meta->find("format_version");
    int major = 0, minor = 0;
    if (fv == nullptr) {
      // 10.1.2: a missing meta.format_version is CFG_FORMAT_VERSION.
      error_novalue("CFG_FORMAT_VERSION", "meta.format_version", meta->pos(), "meta.format_version is not declared");
    } else if (!fv->is_string() || !parse_version(fv->as_string(), major, minor)) {
      error("CFG_FORMAT_VERSION", "meta.format_version", *fv, "format version is not MAJOR.MINOR");
    } else if (major != kFormatMajor) {
      error("CFG_FORMAT_VERSION", "meta.format_version", *fv,
            "MAJOR differs from the program format " + std::to_string(kFormatMajor) + "." +
                std::to_string(kFormatMinor));
    } else if (minor > kFormatMinor) {
      error("CFG_FORMAT_VERSION", "meta.format_version", *fv,
            "the file is newer than the program format " + std::to_string(kFormatMajor) + "." +
                std::to_string(kFormatMinor));
    } else {
      layer_.format_minor = minor;
    }
    if (layer_.role == LayerRole::kScenario) {
      layer_.resolution = read_resolution(root);
      if (layer_.resolution != Resolution::kNone) {
        const TomlValue* gen = meta->find("generator");
        if (gen == nullptr || !gen->is_string() || gen->as_string().empty()) {
          error_novalue("CFG_RANGE", "meta.generator", gen ? gen->pos() : meta->pos(),
                        "a resolved file needs a non-empty meta.generator (CH10 10.1.8)");
        }
      }
    }
  }

  // ---------------------------------------------------------------------------------------- sections
  void meta(TomlValue& t) {
    std::vector<std::string> drop;
    for (serial::TomlMember& m : t.as_table()) {
      if (m.key == "kind" || m.key == "format_version") continue;  // header()
      const std::string path = "meta." + m.key;
      if (layer_.role == LayerRole::kPreset && m.key != "title" && m.key != "description") {
        error("CFG_SECTION_NOT_ALLOWED", path, m.value,
              "a preset holds only meta.kind, format_version, title and description (CH10 10.2.1)");
        continue;
      }
      if (!bare_key(m.key)) {
        if (unknown(path, m.value)) drop.push_back(m.key);
        continue;
      }
      if (member(m, "meta", "meta")) drop.push_back(m.key);
    }
    for (const std::string& k : drop) t.erase(k);
  }

  void models(TomlValue& t, const std::string& path) {
    if (!t.is_table()) {
      error("CFG_TYPE", path, t, "[models] is a table of variant names");
      return;
    }
    for (serial::TomlMember& m : t.as_table()) {
      // S1 checks strings. S2 validates model IDs and variants (CH10 10.1.6).
      if (!m.value.is_string()) error("CFG_TYPE", path + "." + m.key, m.value, "a [models] value is a variant name string");
    }
  }

  void elements(const std::string& section, TomlValue& arr) {
    if (layer_.role == LayerRole::kPreset ||
        (section == "target_group" && layer_.resolution == Resolution::kFull)) {
      const std::string why = layer_.role == LayerRole::kPreset
                                  ? "a preset holds no targets or target groups (CH10 10.1.4)"
                                  : "a FULL resolved file holds no target groups (CH10 10.1.8)";
      if (arr.is_array()) {
        for (std::size_t i = 0; i < arr.as_array().size(); ++i) {
          error_novalue("CFG_SECTION_NOT_ALLOWED", display_path(layer_.tree, element_key(section, i)),
                        arr.as_array()[i].pos(), why);
        }
      } else {
        error_novalue("CFG_SECTION_NOT_ALLOWED", section, arr.pos(), why);
      }
      return;
    }
    if (!arr.is_array()) {
      error_novalue("CFG_TYPE", section, arr.pos(), section + " is an array of tables ([[" + section + "]])");
      return;
    }
    for (std::size_t i = 0; i < arr.as_array().size(); ++i) {
      TomlValue& el = arr.as_array()[i];
      const std::string disp = display_path(layer_.tree, element_key(section, i));
      if (!el.is_table()) {
        error("CFG_TYPE", disp, el, section + " elements are tables");
        continue;
      }
      std::vector<std::string> drop;
      for (serial::TomlMember& m : el.as_table()) {
        // Only resolved targets may carry origin and derived fields. S1 skips their contents (CH10 10.4.4).
        if (section == "target" && (m.key == "origin" || m.key == "derived")) {
          if (layer_.resolution == Resolution::kNone) {
            error_novalue("CFG_SECTION_NOT_ALLOWED", join_key(disp, m.key), m.value.pos(),
                          "origin.* and derived.* are read only from resolved files (CH10 10.1.8)");
          }
          continue;
        }
        if (!bare_key(m.key)) {
          if (unknown(join_key(disp, m.key), m.value)) drop.push_back(m.key);
          continue;
        }
        if (member(m, section, disp)) drop.push_back(m.key);
      }
      for (const std::string& k : drop) el.erase(k);
    }
  }

  // One member of a table at (schema path prefix, display prefix). True when the member is dropped.
  bool member(serial::TomlMember& m, const std::string& prefix, const std::string& disp_prefix) {
    const std::string path = join_key(prefix, m.key);
    const std::string disp = join_key(disp_prefix, m.key);
    TomlValue& v = m.value;
    if (v.is_table()) {
      const SchemaMatch sm = schema_.match(path);
      // A class table alg.<s>.<c> named like a plug-in key of <s> (CH10 10.2.4, e.g. alg.qram.k1): its members are
      // checked as class keys here and S2 gives CFG_PATH, as for the same table given by --set.
      const bool plugin_named_class = starts_with(prefix, "alg.") && prefix.find('.', 4) == std::string::npos &&
                                      schema_.is_plugin_key(std::string_view(prefix).substr(4), m.key) &&
                                      schema_.is_table(path);
      if (!plugin_named_class && sm.element != nullptr && sm.element->type.kind != TypeSpec::Kind::kTable &&
          sm.element->type.kind != TypeSpec::Kind::kAny) {
        error_novalue("CFG_TYPE", disp, v.pos(), sm.element->type.text + " key holds a table");
        return false;
      }
      if (!plugin_named_class && sm.element != nullptr) return leaf(disp, v, sm);
      if (!schema_.is_table(path)) return unknown_subtree(v, path, disp);
      if (!class_segment_ok(prefix, m.key, disp, v)) return false;
      std::vector<std::string> drop;
      for (serial::TomlMember& c : v.as_table()) {
        if (!bare_key(c.key)) {
          if (unknown(join_key(disp, c.key), c.value)) drop.push_back(c.key);
          continue;
        }
        if (member(c, path, disp)) drop.push_back(c.key);
      }
      for (const std::string& k : drop) v.erase(k);
      return false;
    }
    const SchemaMatch sm = schema_.match(path);
    if (sm.element == nullptr) {
      if (v.is_array() && schema_.is_table(path)) {
        const auto before = log_.count("CFG_SECTION_NOT_ALLOWED");
        for (std::size_t i = 0; i < v.as_array().size(); ++i) {
          TomlValue& el = v.as_array()[i];
          if (!el.is_table()) continue;
          for (serial::TomlMember& c : el.as_table()) member(c, path, disp + "[" + std::to_string(i) + "]");
        }
        if (schema_.is_table(path, layer_.file_bit)) {
          error("CFG_TYPE", disp, v, path + " is a table ([" + path + "]), not an array");
        } else if (log_.count("CFG_SECTION_NOT_ALLOWED") == before) {
          error("CFG_SECTION_NOT_ALLOWED", disp, v, "this file kind or layer cannot hold the section (CH10 10.2.1)");
        }
        return false;
      }
      return unknown(disp, v);
    }
    return leaf(disp, v, sm);
  }

  // track_class.<c> and alg.<s>.<c>: the class segment follows ^[a-z][a-z0-9_]{0,31}$ (CH10 10.2.5).
  bool class_segment_ok(const std::string& prefix, std::string_view key, const std::string& disp, const TomlValue& v) {
    std::string_view cls;
    if (prefix == "track_class") cls = key;
    else if (starts_with(prefix, "alg.") && prefix.find('.', 4) == std::string::npos &&
             !schema_.is_plugin_key(std::string_view(prefix).substr(4), key) &&
             !schema_.is_exact_table(prefix + "." + std::string(key))) {
      cls = key;
    }
    if (cls.empty() || is_class_name(cls)) return true;
    // 10.1.7 pattern row: a class name that does not match the class-name pattern is S1 CFG_RANGE.
    error_novalue("CFG_RANGE", disp, v.pos(), "class name does not match ^[a-z][a-z0-9_]{0,31}$");
    return false;
  }

  // ---------------------------------------------------------------------------------------- leaves
  // One schema leaf; true when the value is dropped (an unknown key in warning mode).
  bool leaf(const std::string& disp, TomlValue& v, const SchemaMatch& sm) {
    const Element& e = *sm.element;
    if (!e.allows(layer_.file_bit)) {
      error("CFG_SECTION_NOT_ALLOWED", disp, v, "this file kind or layer cannot hold the key (CH10 10.2.1)");
      return false;
    }
    // CH10 10.1.10: a key newer than the file's format version is an unknown key (10.5.2 CFG_UNKNOWN_KEY, a warning
    // with --allow-unknown-keys). Layers 4 and 5 have no file version; they are read with the program's format.
    const int minor = layer_.is_file() ? layer_.format_minor : kFormatMinor;
    if (e.since_major > kFormatMajor || (e.since_major == kFormatMajor && e.since_minor > minor)) {
      const std::string text =
          "key exists since format " + std::to_string(e.since_major) + "." + std::to_string(e.since_minor);
      if (opt_.allow_unknown_keys) {
        log_.warning(Stage::kS1, "CFG_UNKNOWN_KEY", layer_.at(v.pos()), disp, value_text(v), text);
        return true;
      }
      error("CFG_UNKNOWN_KEY", disp, v, text);
      return false;
    }
    const TypeCheckResult tc = check_type(e.type, v);
    switch (tc.issue) {
      case TypeIssue::kNone: break;
      case TypeIssue::kType: error("CFG_TYPE", disp, v, tc.detail); return false;
      case TypeIssue::kEnum: error("CFG_ENUM", disp, v, tc.detail); return false;
      case TypeIssue::kUnknownField: error("CFG_UNKNOWN_KEY", disp, v, tc.detail); return false;
    }
    const bool track_class = e.scope == Scope::kClass && starts_with(e.path, "track_class.");
    const RangeSpec& range = track_class ? e.class_range(sm.cls) : e.range;
    range_check(e, range, disp, v, v, -1);
    if (e.len.kind == LenSpec::Kind::kMinMax && v.is_array() &&
        (v.as_array().size() < e.len.min || v.as_array().size() > e.len.max)) {
      error("CFG_RANGE", disp, v,
            "array length " + std::to_string(v.as_array().size()) + " outside " + std::to_string(e.len.min) + "-" +
                std::to_string(e.len.max));
    }
    if (e.len.kind == LenSpec::Kind::kMinMax && v.is_string()) {
      const std::size_t n = scalar_count(v.as_string());
      if (n < e.len.min || n > e.len.max) {
        error("CFG_RANGE", disp, v,
              "string length " + std::to_string(n) + " outside " + std::to_string(e.len.min) + "-" +
                  std::to_string(e.len.max) + " characters");
      }
    }
    if (e.pattern && e.path != "meta.format_version") pattern_check(e, disp, v);
    if (e.hash && !strings_ascii(v)) {
      error("CFG_RANGE", disp, v, "a hashed string holds characters outside U+0020 - U+007E (CH10 10.1.9)");
    }
    if (v.is_array() && std::find(std::begin(kNoDuplicateKeys), std::end(kNoDuplicateKeys), e.path) !=
                            std::end(kNoDuplicateKeys)) {
      const serial::TomlArray& items = v.as_array();
      for (std::size_t i = 0; i < items.size(); ++i) {
        const bool repeated =
            items[i].is_string() &&
            std::any_of(items.begin(), items.begin() + static_cast<std::ptrdiff_t>(i), [&](const TomlValue& x) {
              return x.is_string() && x.as_string() == items[i].as_string();
            });
        if (!repeated) continue;
        error("CFG_RANGE", disp, items[i],
              e.path == "meta.presets" ? "preset " + items[i].as_string() + " is named twice (CH10 10.2.2)"
                                       : items[i].as_string() + " is listed twice (CH08 8.6.3)");
      }
    }
    return false;
  }

  // Numbers of a scalar or (nested) array against the range; index of the array element.
  void range_check(const Element& e, const RangeSpec& range, const std::string& disp, const TomlValue& whole,
                   const TomlValue& v, std::int64_t index) {
    const TypeSpec::Kind k = e.type.kind;
    if (k == TypeSpec::Kind::kBreakpoints || k == TypeSpec::Kind::kMacroList || k == TypeSpec::Kind::kTurnList) return;
    if (v.is_array()) {
      std::int64_t i = 0;
      for (const TomlValue& x : v.as_array()) range_check(e, range, disp, whole, x, index < 0 ? i++ : index);
      return;
    }
    if (!(v.is_int() || v.is_float())) return;
    if (range.contains(v)) return;
    if (e.path == "alg.edf.*.period_us" && v.is_int() && v.as_int() < kMinSetIntervalUs) {
      error("CFG_REVISIT_MIN", disp, whole,
            "band period " + std::to_string(index < 0 ? 0 : index) +
                " below the table minimum of " + std::to_string(kMinSetIntervalUs) + " us");
      return;
    }
    std::string text = "value outside " + range.text();
    if (index >= 0) text = "element " + std::to_string(index) + " " + text;
    error("CFG_RANGE", disp, whole, std::move(text));
  }

  void pattern_check(const Element& e, const std::string& disp, const TomlValue& v) {
    auto ok = [&](const std::string& s) {
      try {
        return std::regex_match(s, *e.pattern);
      } catch (const std::regex_error&) {
        return false;
      }
    };
    bool good = true;
    if (v.is_string()) good = ok(v.as_string());
    else if (v.is_array()) {
      for (const TomlValue& x : v.as_array()) {
        if (x.is_string() && !ok(x.as_string())) good = false;
      }
    }
    // 10.1.7: a pattern mismatch is S1 CFG_RANGE. This also covers the name format of target.name.
    if (!good) error("CFG_RANGE", disp, v, "value does not match " + e.pattern_text);
  }

  const Schema& schema_;
  Layer& layer_;
  const S1Options& opt_;
  ValidationLog& log_;
};

}  // namespace

Resolution read_resolution(const TomlValue& tree) {
  const TomlValue* r = tree.find_path("meta.resolution");
  if (r == nullptr || !r->is_string()) return Resolution::kNone;
  if (r->as_string() == "CONFIG") return Resolution::kConfig;
  if (r->as_string() == "FULL") return Resolution::kFull;
  return Resolution::kNone;
}

void s1_check_file(const Schema& schema, Layer& layer, const S1Options& opt, ValidationLog& log) {
  Checker(schema, layer, opt, log).file();
}

void s1_check_assignments(const Schema& schema, Layer& layer, const S1Options& opt, ValidationLog& log) {
  Checker c(schema, layer, opt, log);
  for (Assignment& a : layer.assignments) c.assignment(a);
}

}  // namespace sim::core::config
