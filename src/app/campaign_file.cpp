// SPDX-License-Identifier: MIT
// src/app/campaign_file.cpp (sim_app). See campaign_file.hpp.
#include "app/campaign_file.hpp"

#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <regex>
#include <set>
#include <system_error>

#include "core/config/values.hpp"
#include "core/records/log_codes.hpp"
#include "core/hash/sha256.hpp"
#include "core/serial/jcs.hpp"
#include "core/utf8_path.hpp"
#include "log/run_folder.hpp"

namespace sim::app::campaign {

namespace {

namespace cfg = core::config;
namespace fs = std::filesystem;
using serial::TomlValue;

constexpr std::string_view kSections[] = {"meta", "campaign", "axis", "arm", "exclude", "pair"};

fs::path normal_abs(const fs::path& p) {
  if (p.empty()) return p;
  std::error_code ec;
  const fs::path a = fs::absolute(p, ec);
  return (ec ? p : a).lexically_normal();
}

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

// Keys that every cell must share (10.8.1): only the base scenario, its presets and campaign.set may give them.
std::string_view shared_key(std::string_view path, const TomlValue* value = nullptr) {
  if (starts_with(path, "logging.") || starts_with(path, "evaluation.stat.") || starts_with(path, "evaluation.cap.") ||
      path == "logging" || path == "evaluation.stat" || path == "evaluation.cap") return path;
  if (path == "evaluation" && value && value->is_table()) {
    if (value->find("stat")) return "evaluation.stat";
    if (value->find("cap")) return "evaluation.cap";
  }
  return {};
}

// A table assignment merges its members. Arrays and scalar values replace one setting.
void settings(const std::string& key, const TomlValue& value, std::set<std::string>& out) {
  if (value.is_table()) {
    for (const auto& m : value.as_table()) settings(key + "." + m.key, m.value, out);
  } else {
    out.insert(key);
  }
}

constexpr std::string_view kElementName = "].name";   // the end of a path that names a target or target group

// The element that a path selects: "target_group[ac]" of target_group[ac].count. Empty for a path without a selector.
std::string element_of(const std::string& path) {
  const auto close = path.find(']');
  return close == std::string::npos ? std::string() : path.substr(0, close + 1);
}

// The same element by the name that an assignment gives it: "target_group[alt]" for target_group[ac].name = "alt".
// Empty when the assignment names no element.
std::string renamed_element(const std::string& path, const TomlValue& value) {
  if (!path.ends_with(kElementName) || !value.is_string()) return {};
  return path.substr(0, path.find('[') + 1) + value.as_string() + "]";
}

// Why a CH11 metric number cannot be a pair.metrics element (CH10 10.8.1); empty when it can. A paired metric has a
// metric row in summary.csv (CH12 12.6.4: KM / AJ forms and count rows have none), and CH11 11.10.10 forbids pairing
// metrics 81 and 88.
std::string_view pair_metric_refusal(std::int64_t e) noexcept;

class Reader {
 public:
  Reader(const cfg::Schema& schema, CampaignFile& f, cfg::ValidationLog& log) : schema_(schema), f_(f), log_(log) {}

  void run() {
    TomlValue& root = f_.tree;
    header(root);
    for (serial::TomlMember& m : root.as_table()) {
      const auto known = std::find(std::begin(kSections), std::end(kSections), m.key);
      if (known == std::end(kSections)) {
        const bool schema_section = schema_.is_table(m.key) || schema_.find(m.key) != nullptr;
        if (schema_section) {
          error_novalue("CFG_SECTION_NOT_ALLOWED", m.key, m.value.pos(),
                        "a campaign file holds only [meta], [campaign], [[axis]], [[arm]], [[exclude]] and [[pair]]");
        } else {
          error("CFG_UNKNOWN_KEY", m.key, m.value, "key is not in the schema");
        }
        continue;
      }
      if (m.key == "meta") {
        if (m.value.is_table()) meta(m.value);
      } else if (m.key == "campaign") campaign(m.value);
      else if (m.key == "axis") each_table(m, [&](TomlValue& t, const std::string& disp) { axis(t, disp); });
      else if (m.key == "arm") each_table(m, [&](TomlValue& t, const std::string& disp) { arm(t, disp); });
      else if (m.key == "exclude") each_table(m, [&](TomlValue& t, const std::string& disp) { exclude(t, disp); });
      else if (m.key == "pair") each_table(m, [&](TomlValue& t, const std::string& disp) { pair(t, disp); });
    }
    if (root.find("campaign") == nullptr) {
      error_novalue("CFG_REQUIRED", "campaign.id", {}, "key must be declared");
    }
    cross_checks();
  }

 private:
  // ------------------------------------------------------------------------------------------------ messages
  cfg::Source at(serial::SourcePos p) const {
    cfg::Source s;
    s.rank = cfg::SourceRank::kCampaignFile;
    s.where = f_.rel_path;
    if (p.line > 0) {
      s.line = p.line;
      s.column = p.column;
    }
    return s;
  }
  void error(std::string_view rule, std::string path, const TomlValue& v, std::string text) {
    log_.error(cfg::Stage::kS1, rule, at(v.pos()), std::move(path), cfg::value_text(v), std::move(text));
  }
  void error_novalue(std::string_view rule, std::string path, serial::SourcePos p, std::string text) {
    log_.error(cfg::Stage::kS1, rule, at(p), std::move(path), "-", std::move(text));
  }

  // ------------------------------------------------------------------------------------------------ header
  void header(TomlValue& root) {
    const TomlValue* meta = root.find("meta");
    if (meta == nullptr || !meta->is_table()) {
      error_novalue("CFG_FILE_KIND", "meta", meta ? meta->pos() : serial::SourcePos{}, "the file has no [meta] table");
      return;
    }
    const TomlValue* kind = meta->find("kind");
    if (kind == nullptr) {
      error_novalue("CFG_FILE_KIND", "meta.kind", meta->pos(), "meta.kind is not declared");
    } else if (!kind->is_string() || kind->as_string() != "CAMPAIGN") {
      error("CFG_FILE_KIND", "meta.kind", *kind, "the file is read as a CAMPAIGN file");
    }
    const TomlValue* fv = meta->find("format_version");
    int major = 0, minor = 0;
    if (fv == nullptr) {
      error_novalue("CFG_FORMAT_VERSION", "meta.format_version", meta->pos(), "meta.format_version is not declared");
    } else if (!fv->is_string() || !parse_version(fv->as_string(), major, minor)) {
      error("CFG_FORMAT_VERSION", "meta.format_version", *fv, "format version is not MAJOR.MINOR");
    } else if (major != cfg::kFormatMajor || minor > cfg::kFormatMinor) {
      error("CFG_FORMAT_VERSION", "meta.format_version", *fv,
            "the file format differs from the program format " + std::to_string(cfg::kFormatMajor) + "." +
                std::to_string(cfg::kFormatMinor));
    }
  }

  void meta(TomlValue& t) {
    for (serial::TomlMember& m : t.as_table()) {
      if (m.key == "kind" || m.key == "format_version") continue;
      const std::string path = "meta." + m.key;
      // The schema rows of meta.title and meta.description list CAMPAIGN files too (CH10 10.1.7); 10.8.6 removes
      // both keys from H_cdef.
      if (m.key == "title" || m.key == "description") {
        leaf(path, path, m.value);
        continue;
      }
      if (schema_.find(path) != nullptr) {
        error("CFG_SECTION_NOT_ALLOWED", path, m.value, "this file kind or layer cannot hold the key (CH10 10.2.1)");
      } else {
        error("CFG_UNKNOWN_KEY", path, m.value, "key is not in the schema");
      }
    }
  }

  // ------------------------------------------------------------------------------------------------ leaves
  // Type, enumeration, range, length and pattern of a campaign-scope schema row. False when the value is unusable.
  bool leaf(const std::string& schema_path, const std::string& disp, TomlValue& v) {
    const cfg::Element* e = schema_.find(schema_path);
    if (e == nullptr) {
      error("CFG_UNKNOWN_KEY", disp, v, "key is not in the schema");
      return false;
    }
    const cfg::TypeCheckResult tc = cfg::check_type(e->type, v);
    switch (tc.issue) {
      case cfg::TypeIssue::kNone: break;
      case cfg::TypeIssue::kType: error("CFG_TYPE", disp, v, tc.detail); return false;
      case cfg::TypeIssue::kEnum: error("CFG_ENUM", disp, v, tc.detail); return false;
      case cfg::TypeIssue::kUnknownField: error("CFG_UNKNOWN_KEY", disp, v, tc.detail); return false;
    }
    bool ok = true;
    if ((v.is_int() || v.is_float()) && !e->range.contains(v)) {
      error("CFG_RANGE", disp, v, "value outside " + e->range.text());
      ok = false;
    }
    if (e->len.kind == cfg::LenSpec::Kind::kMinMax && v.is_array() && !(schema_path == "axis.values" && v.as_array().empty()) &&
        (v.as_array().size() < e->len.min || v.as_array().size() > e->len.max)) {
      error("CFG_RANGE", disp, v,
            "array length " + std::to_string(v.as_array().size()) + " outside " + std::to_string(e->len.min) + "-" +
                std::to_string(e->len.max));
      ok = false;
    }
    if (e->len.kind == cfg::LenSpec::Kind::kMinMax && v.is_string()) {
      // S0 checked UTF-8. Each non-continuation byte starts one Unicode scalar value.
      std::size_t n = 0;
      for (char c : v.as_string()) n += (static_cast<unsigned char>(c) & 0xC0) != 0x80 ? 1 : 0;
      if (n < e->len.min || n > e->len.max) {
        error("CFG_RANGE", disp, v,
              "string length " + std::to_string(n) + " outside " + std::to_string(e->len.min) + "-" +
                  std::to_string(e->len.max) + " characters");
        ok = false;
      }
    }
    if (e->pattern) {
      auto matches = [&](const std::string& s) {
        try {
          return std::regex_match(s, *e->pattern);
        } catch (const std::regex_error&) {
          return false;
        }
      };
      bool good = true;
      if (v.is_string()) good = matches(v.as_string());
      else if (v.is_array()) {
        for (const TomlValue& x : v.as_array())
          if (x.is_string() && !matches(x.as_string())) good = false;
      }
      if (!good) {
        error("CFG_RANGE", disp, v, "value does not match " + e->pattern_text);
        ok = false;
      }
    }
    return ok;
  }

  // A set-list (campaign.set, arm.set, exclude.match): an array of inline tables {key = <path>, value = <toml>}.
  std::vector<SetItem> set_list(const std::string& schema_path, const std::string& disp, TomlValue& v) {
    std::vector<SetItem> out;
    if (!leaf(schema_path, disp, v)) return out;
    for (std::size_t i = 0; i < v.as_array().size(); ++i) {
      TomlValue& el = v.as_array()[i];
      const std::string d = disp + "[" + std::to_string(i) + "]";
      if (!el.is_table()) {
        error("CFG_TYPE", d, el, "a set-list element is an inline table {key, value}");
        continue;
      }
      const TomlValue* key = el.find("key");
      const TomlValue* value = el.find("value");
      bool good = true;
      for (const serial::TomlMember& m : el.as_table()) {
        if (m.key != "key" && m.key != "value") {
          error("CFG_UNKNOWN_KEY", d + "." + m.key, m.value, "a set-list element has only key and value");
          good = false;
        }
      }
      if (key == nullptr || !key->is_string()) {
        error_novalue("CFG_TYPE", d + ".key", el.pos(), "a set-list element needs a string key");
        good = false;
      }
      if (value == nullptr) {
        error_novalue("CFG_TYPE", d + ".value", el.pos(), "a set-list element needs a value");
        good = false;
      }
      if (good) out.push_back(SetItem{key->as_string(), *value, el.pos()});
    }
    return out;
  }

  // ------------------------------------------------------------------------------------------------ sections
  template <class F>
  void each_table(serial::TomlMember& m, F&& f) {
    if (!m.value.is_array()) {
      error_novalue("CFG_TYPE", m.key, m.value.pos(), m.key + " is an array of tables ([[" + m.key + "]])");
      return;
    }
    for (std::size_t i = 0; i < m.value.as_array().size(); ++i) {
      TomlValue& el = m.value.as_array()[i];
      const std::string disp = m.key + "[" + std::to_string(i) + "]";
      if (!el.is_table()) {
        error("CFG_TYPE", disp, el, m.key + " elements are tables");
        continue;
      }
      f(el, disp);
    }
  }

  void unknown_members(TomlValue& t, const std::string& disp, std::initializer_list<std::string_view> names) {
    for (serial::TomlMember& m : t.as_table()) {
      if (std::find(names.begin(), names.end(), m.key) == names.end()) {
        error("CFG_UNKNOWN_KEY", disp + "." + m.key, m.value, "key is not in the schema");
      }
    }
  }

  void campaign(TomlValue& t) {
    if (!t.is_table()) {
      error_novalue("CFG_TYPE", "campaign", t.pos(), "[campaign] is a table");
      return;
    }
    unknown_members(t, "campaign", {"id", "base", "arm_role", "master_seed", "cell_kind", "run_index_base", "set"});
    auto required = [&](std::string_view name) -> TomlValue* {
      TomlValue* v = t.find(name);
      if (v == nullptr) error_novalue("CFG_REQUIRED", "campaign." + std::string(name), t.pos(), "key must be declared");
      return v;
    };
    if (TomlValue* v = required("id"); v != nullptr && leaf("campaign.id", "campaign.id", *v)) f_.id = v->as_string();
    if (TomlValue* v = required("base"); v != nullptr && leaf("campaign.base", "campaign.base", *v)) {
      f_.base = (f_.path.parent_path() / core::path_from_utf8(v->as_string())).lexically_normal();
      base_pos_ = v->pos();
      base_text_ = v->as_string();
      have_base_ = true;
    }
    if (TomlValue* v = t.find("arm_role"); v != nullptr && leaf("campaign.arm_role", "campaign.arm_role", *v)) {
      f_.arm_role = v->as_string() == "POLICY" ? ArmRole::kPolicy : ArmRole::kGeneral;
    }
    if (TomlValue* v = required("master_seed"); v != nullptr && leaf("campaign.master_seed", "campaign.master_seed", *v)) {
      f_.master_seed = v->as_int();
    }
    if (TomlValue* v = required("cell_kind"); v != nullptr && leaf("campaign.cell_kind", "campaign.cell_kind", *v)) {
      f_.cell_kind = v->as_string() == "LOOK" ? CellKind::kLook : CellKind::kDecision;
    }
    if (TomlValue* v = t.find("run_index_base"); v != nullptr &&
                                                  leaf("campaign.run_index_base", "campaign.run_index_base", *v)) {
      f_.run_index_base = v->as_int();
    }
    if (TomlValue* v = t.find("set")) f_.set = set_list("campaign.set", "campaign.set", *v);
  }

  void axis(TomlValue& t, const std::string& disp) {
    unknown_members(t, disp, {"key", "keys", "values", "name"});
    Axis a;
    a.pos = t.pos();
    TomlValue* key = t.find("key");
    TomlValue* keys = t.find("keys");
    bool good = true;
    if ((key == nullptr) == (keys == nullptr)) {
      error_novalue("CFG_CAMPAIGN", disp, t.pos(), "an axis declares exactly one of key and keys");
      good = false;
    } else if (key != nullptr) {
      if (leaf("axis.key", disp + ".key", *key)) a.keys.push_back(key->as_string());
      else good = false;
    } else if (leaf("axis.keys", disp + ".keys", *keys)) {
      for (const TomlValue& k : keys->as_array()) a.keys.push_back(k.as_string());
      a.zipped = true;
    } else {
      good = false;
    }
    TomlValue* values = t.find("values");
    if (values == nullptr) {
      error_novalue("CFG_REQUIRED", disp + ".values", t.pos(), "key must be declared");
      good = false;
    } else if (!leaf("axis.values", disp + ".values", *values)) {
      good = false;
    } else if (values->as_array().empty()) {
      error("CFG_CAMPAIGN", disp + ".values", *values, "an axis has at least one value");
      good = false;
    } else if (good) {
      for (std::size_t i = 0; i < values->as_array().size(); ++i) {
        const TomlValue& v = values->as_array()[i];
        if (!a.zipped) {
          a.values.push_back({v});
          continue;
        }
        if (!v.is_array() || v.as_array().size() != a.keys.size()) {
          error("CFG_CAMPAIGN", disp + ".values[" + std::to_string(i) + "]", v,
                "a zipped axis value is an array of " + std::to_string(a.keys.size()) + " values");
          good = false;
          continue;
        }
        a.values.push_back(v.as_array());
      }
    }
    if (TomlValue* n = t.find("name"); n != nullptr && leaf("axis.name", disp + ".name", *n)) {
      a.name = n->as_string();
    } else {
      for (std::size_t q = 0; q < a.keys.size(); ++q) a.name += (q == 0 ? "" : "+") + a.keys[q];
    }
    for (std::size_t i = 0; i < a.keys.size(); ++i) {
      const std::string& k = a.keys[i];
      std::string_view shared = shared_key(k);
      for (const auto& row : a.values) {
        if (!shared.empty()) break;
        shared = shared_key(k, &row[i]);
      }
      if (!shared.empty()) {
        error("CFG_CAMPAIGN", disp, key != nullptr ? *key : *keys,
              std::string(shared) +
                  " must be equal in every cell: only the base scenario, its presets and campaign.set may set it");
      }
    }
    if (good) f_.axes.push_back(std::move(a));
  }

  void arm(TomlValue& t, const std::string& disp) {
    unknown_members(t, disp, {"name", "set", "label"});
    Arm a;
    a.pos = t.pos();
    TomlValue* name = t.find("name");
    bool good = true;
    if (name == nullptr) {
      error_novalue("CFG_REQUIRED", disp + ".name", t.pos(), "key must be declared");
      good = false;
    } else if (!leaf("arm.name", disp + ".name", *name)) {
      good = false;
    } else {
      a.name = name->as_string();
      for (const Arm& other : f_.arms) {
        // 10.8.1: arm names are unique, otherwise CFG_RANGE.
        if (other.name == a.name) {
          error("CFG_RANGE", disp + ".name", *name, "arm name " + a.name + " is used twice");
          good = false;
        }
      }
    }
    if (TomlValue* l = t.find("label"); l != nullptr && leaf("arm.label", disp + ".label", *l)) a.label = l->as_string();
    if (TomlValue* s = t.find("set")) a.set = set_list("arm.set", disp + ".set", *s);
    for (const SetItem& it : a.set) {
      if (const auto shared = shared_key(it.key, &it.value); !shared.empty()) {
        error_at("CFG_CAMPAIGN", it, std::string(shared) +
                 " must be equal in every cell: only the base scenario, its presets and campaign.set may set it");
      }
    }
    if (good) f_.arms.push_back(std::move(a));
  }

  void error_at(std::string_view rule, const SetItem& it, std::string text) {
    log_.error(cfg::Stage::kS1, rule, at(it.pos), it.key, cfg::value_text(it.value), std::move(text));
  }

  void exclude(TomlValue& t, const std::string& disp) {
    unknown_members(t, disp, {"match"});
    Exclude x;
    TomlValue* m = t.find("match");
    if (m == nullptr) {
      error_novalue("CFG_REQUIRED", disp + ".match", t.pos(), "key must be declared");
      return;
    }
    x.match = set_list("exclude.match", disp + ".match", *m);
    f_.excludes.push_back(std::move(x));
  }

  void pair(TomlValue& t, const std::string& disp) {
    unknown_members(t, disp, {"hypothesis", "base", "arms", "metrics"});
    Pair p;
    p.pos = t.pos();
    p.where = disp;
    bool good = true;
    auto required = [&](std::string_view name) -> TomlValue* {
      TomlValue* v = t.find(name);
      if (v == nullptr) {
        error_novalue("CFG_REQUIRED", disp + "." + std::string(name), t.pos(), "key must be declared");
        good = false;
      }
      return v;
    };
    // CFG_CAMPAIGN covers "an out-of-range pair.* value under 10.8.1" (CH10 10.5.2); the schema rows give the same
    // ranges, so a pair value outside them is reported once, as CFG_CAMPAIGN, and not also as CFG_RANGE.
    if (TomlValue* v = required("hypothesis")) {
      if (!v->is_string()) {
        error("CFG_TYPE", disp + ".hypothesis", *v, "string key holds " + std::string(cfg::kind_name(*v)) + " value");
        good = false;
      } else {
        static const std::regex kHyp("^[A-Za-z0-9][A-Za-z0-9_.:+-]{0,63}$");
        if (!std::regex_match(v->as_string(), kHyp)) {
          error("CFG_CAMPAIGN", disp + ".hypothesis", *v, "value does not match ^[A-Za-z0-9][A-Za-z0-9_.:+-]{0,63}$");
          good = false;
        }
        p.hypothesis = v->as_string();
      }
    }
    if (TomlValue* v = required("base")) {
      if (!v->is_string()) {
        error("CFG_TYPE", disp + ".base", *v, "string key holds " + std::string(cfg::kind_name(*v)) + " value");
        good = false;
      } else {
        p.base = v->as_string();
      }
    }
    // 10.8.1: a repeated element of pair.arms or pair.metrics is S1 CFG_RANGE at the repeated element; an element
    // outside the allowed values is CFG_CAMPAIGN at that element.
    if (TomlValue* v = t.find("arms")) {
      if (!v->is_array() || !std::all_of(v->as_array().begin(), v->as_array().end(),
                                         [](const TomlValue& x) { return x.is_string(); })) {
        error("CFG_TYPE", disp + ".arms", *v, "array<string> key holds another value");
        good = false;
      } else {
        std::set<std::string> seen;
        for (std::size_t i = 0; i < v->as_array().size(); ++i) {
          const TomlValue& x = v->as_array()[i];
          p.arms.push_back(x.as_string());
          p.arm_pos.push_back(x.pos());
          if (!seen.insert(x.as_string()).second) {
            error("CFG_RANGE", disp + ".arms[" + std::to_string(i) + "]", x,
                  "arm " + x.as_string() + " is listed twice in pair.arms");
            good = false;
          }
        }
      }
    }
    if (TomlValue* v = required("metrics")) {
      if (!v->is_array() || !std::all_of(v->as_array().begin(), v->as_array().end(),
                                         [](const TomlValue& x) { return x.is_int(); })) {
        error("CFG_TYPE", disp + ".metrics", *v, "array<int64> key holds another value");
        good = false;
      } else {
        if (v->as_array().empty() || v->as_array().size() > 1000) {
          error("CFG_CAMPAIGN", disp + ".metrics", *v, "pair.metrics holds 1 - 1000 metric numbers");
          good = false;
        }
        std::set<std::int64_t> seen;
        for (std::size_t i = 0; i < v->as_array().size(); ++i) {
          const TomlValue& x = v->as_array()[i];
          const std::int64_t e = x.as_int();
          const std::string at = disp + ".metrics[" + std::to_string(i) + "]";
          p.metrics.push_back(e);
          if (!seen.insert(e).second) {
            error("CFG_RANGE", at, x, "metric " + std::to_string(e) + " is listed twice in pair.metrics");
            good = false;
          }
          if (const std::string_view why = pair_metric_refusal(e); !why.empty()) {
            error("CFG_CAMPAIGN", at, x, "metric " + std::to_string(e) + " cannot be paired: " + std::string(why));
            good = false;
          }
        }
      }
    }
    if (good) f_.pairs.push_back(std::move(p));
  }

  // ------------------------------------------------------------------------------------------------ campaign rules
  void cross_checks() {
    if (have_base_) {
      std::error_code ec;
      if (!fs::is_regular_file(f_.base, ec)) {
        TomlValue v = TomlValue::string(base_text_, base_pos_);
        error("CFG_CAMPAIGN", "campaign.base", v, "the base scenario file does not exist");
      }
    }
    // [[exclude]] keys: "arm" or an axis key of this campaign.
    for (const Exclude& x : f_.excludes) {
      for (const SetItem& it : x.match) {
        if (it.key == "arm") {
          if (!it.value.is_string()) error_at("CFG_CAMPAIGN", it, "the arm of an exclude is an arm name string");
          continue;
        }
        if (!find_axis_key(f_, it.key)) error_at("CFG_CAMPAIGN", it, "an exclude key is \"arm\" or an axis key of this campaign");
      }
    }
    // [[pair]] needs arms; base and the compared arms are arm names of this campaign (10.8.1).
    for (const Pair& p : f_.pairs) {
      if (f_.arms.empty()) {
        log_.error(cfg::Stage::kS1, "CFG_CAMPAIGN", at(p.pos), "pair.base", cfg::value_text(TomlValue::string(p.base)),
                   "a campaign without [[arm]] has no [[pair]]");
        continue;
      }
      const auto is_arm = [&](const std::string& n) {
        return std::any_of(f_.arms.begin(), f_.arms.end(), [&](const Arm& a) { return a.name == n; });
      };
      if (!is_arm(p.base)) {
        log_.error(cfg::Stage::kS1, "CFG_CAMPAIGN", at(p.pos), "pair.base", cfg::value_text(TomlValue::string(p.base)),
                   "pair.base is not an arm name of this campaign");
      }
      for (std::size_t k = 0; k < p.arms.size(); ++k) {
        const std::string& a = p.arms[k];
        if (is_arm(a) && a != p.base) continue;
        log_.error(cfg::Stage::kS1, "CFG_CAMPAIGN", at(p.arm_pos[k]), p.where + ".arms[" + std::to_string(k) + "]",
                   cfg::value_text(TomlValue::string(a)),
                   "pair.arms holds arm names of this campaign other than pair.base (" + a + ")");
      }
    }
    conflicts();
  }

  // CFG_CAMPAIGN_CONFLICT: a cell's L4 assignments must have distinct paths and disjoint settings. A path finds an
  // element by its present name, so two paths can reach one key when the cell renames the element. The assignment that
  // renames an element is therefore the only one of its cell for that element.
  void conflicts() {
    struct Use {
      std::string key;
      serial::SourcePos pos;
      std::string where;
      bool axis = false;
      std::set<std::string> leaves;
      std::set<std::string> renamed;   // the element of the key by each name that the assignment gives it
      void add(const TomlValue& value) {
        settings(key, value, leaves);
        if (std::string now = renamed_element(key, value); !now.empty()) renamed.insert(std::move(now));
      }
    };
    auto use = [](const SetItem& it, std::string where) {
      Use u{it.key, it.pos, std::move(where), false, {}, {}};
      u.add(it.value);
      return u;
    };
    std::vector<Use> common;
    for (const SetItem& it : f_.set) common.push_back(use(it, "campaign.set"));
    for (const Axis& a : f_.axes) {
      for (std::size_t i = 0; i < a.keys.size(); ++i) {
        Use u{a.keys[i], a.pos, "an axis", true, {}, {}};
        for (const auto& row : a.values) u.add(row[i]);
        common.push_back(std::move(u));
      }
    }
    // The message for a cell in which `name` renames the element that `other` sets, by the old or the new name. Empty
    // when it does not. An earlier rename that starts from the new name concerns another element, which gives it up.
    const auto renames = [](const Use& name, const Use& other, bool other_first) -> std::string {
      const std::string element = element_of(other.key);
      const bool by_old = !name.renamed.empty() && element == element_of(name.key);
      const bool by_new = name.renamed.contains(element) && (!other_first || other.renamed.empty());
      if (!by_old && !by_new) return {};
      return name.where + " renames " + element_of(name.key) + ", and " + other.where + " sets " + other.key +
             " of the same element in one cell. Remove " + name.key +
             " from the campaign and name the element in the base scenario.";
    };
    std::set<std::string> reported;
    auto check = [&](const std::vector<Use>& uses) {
      for (std::size_t i = 0; i < uses.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
          std::string path = uses[i].key, text;
          if (path != uses[j].key) {
            const auto& leaves = uses[i].leaves;
            const auto it = std::find_if(leaves.begin(), leaves.end(),
                                         [&](const std::string& p) { return uses[j].leaves.contains(p); });
            if (it != leaves.end()) {
              path = *it;
            } else {
              const bool j_first = uses[i].axis || !uses[j].axis;   // the order is campaign.set, the arm, the axes
              text = renames(uses[i], uses[j], j_first);
              if (text.empty()) text = renames(uses[j], uses[i], !j_first);
              if (text.empty()) continue;
            }
          }
          const std::string id = path + "@" + std::to_string(uses[i].pos.line) + ":" + std::to_string(uses[i].pos.column);
          if (!reported.insert(id).second) break;
          if (text.empty()) text = "the path is set by " + uses[j].where + " and by " + uses[i].where + " of one cell";
          log_.error(cfg::Stage::kS1, "CFG_CAMPAIGN_CONFLICT", at(uses[i].pos), path, "-", std::move(text));
          break;
        }
      }
    };
    if (f_.arms.empty()) check(common);
    for (const Arm& a : f_.arms) {
      std::vector<Use> uses = common;
      for (const SetItem& it : a.set) uses.push_back(use(it, "arm " + a.name));
      check(uses);
    }
  }

  const cfg::Schema& schema_;
  CampaignFile& f_;
  cfg::ValidationLog& log_;
  bool have_base_ = false;
  serial::SourcePos base_pos_;
  std::string base_text_;
};

std::string_view pair_metric_refusal(std::int64_t e) noexcept {
  const auto& rows = core::records::kCh11MetricRows;
  if (!std::any_of(rows.begin(), rows.end(),
                   [e](const core::records::SummaryRowDef& r) { return static_cast<std::int64_t>(r.e) == e; })) {
    return "it has no metric row of summary.csv (KM / AJ and count rows cannot be paired)";
  }
  if (e == 81) return "the low-elevation exposure fraction is policy-independent (CH11 11.10.10)";
  if (e == 88) return "the close-target look fraction is not paired (CH11 11.10.10)";
  return {};
}

// The value converted to the schema type of its path (CH10 10.1.1: an integer in a float64 place becomes the same
// real), then J and JCS: the comparison form of [[exclude]] (10.8.1).
std::string jcs_of(const cfg::Schema& schema, std::string_view path, const TomlValue& v) {
  TomlValue x = v;
  if (const auto p = cfg::parse_path(path)) {
    const cfg::SchemaMatch m = schema.match(p->plain());
    if (m.element != nullptr) (void)cfg::check_type(m.element->type, x);
  }
  std::string out;
  if (!serial::write_jcs(serial::to_json(x), out).ok()) return std::string();
  return out;
}

}  // namespace

std::string_view token(CellKind k) noexcept { return k == CellKind::kLook ? "LOOK" : "DECISION"; }

void check_command_line(const CampaignFile& f, std::span<const std::string> set_list, const cfg::Schema& schema,
                        cfg::ValidationLog& log) {
  struct Use {
    std::string where;
    std::set<std::string> keys;
  };
  std::vector<Use> uses;
  std::vector<std::pair<std::string, std::string>> renamed;  // an element by the name an axis or arm gives it, and by the old one
  const auto add = [&](Use& u, const std::string& key, const TomlValue& value) {
    settings(key, value, u.keys);
    std::string now = renamed_element(key, value);
    if (!now.empty()) renamed.emplace_back(std::move(now), element_of(key));
  };
  for (const Axis& a : f.axes) {
    Use u{"axis " + a.name, {}};
    for (std::size_t i = 0; i < a.keys.size(); ++i) {
      for (const auto& row : a.values) add(u, a.keys[i], row[i]);
    }
    uses.push_back(std::move(u));
  }
  for (const Arm& a : f.arms) {
    Use u{"arm " + a.name, {}};
    for (const SetItem& it : a.set) add(u, it.key, it.value);
    uses.push_back(std::move(u));
  }
  // One path is the other, or one lies below the other.
  const auto overlap = [](std::string_view x, std::string_view y) {
    if (x.size() > y.size()) std::swap(x, y);
    return y.starts_with(x) && (x.size() == y.size() || y[x.size()] == '.' || y[x.size()] == '[');
  };
  for (std::size_t q = 0; q < set_list.size(); ++q) {
    const cfg::ParsedSet ps = cfg::parse_set(set_list[q]);
    if (!ps.has_equals || !ps.issues.empty()) continue;
    const std::string& path = ps.assignment.path;
    std::set<std::string> keys;
    settings(path, ps.assignment.value, keys);
    // --allow-unknown-keys leaves out a key that the schema does not know.
    std::erase_if(keys, [&](const std::string& k) {
      const auto p = cfg::parse_path(k);
      return !p || (p->segments.front().name != "models" && schema.match(p->plain()).element == nullptr);
    });
    // An element is found by its name, so a new name would let a later --set reach a key of the campaign file.
    const bool rename = path.ends_with(kElementName);
    if (rename) keys = {element_of(path)};
    // --set finds an element by the name that the campaign file gave it, the keys above by its older ones.
    for (std::size_t before = 0; before != keys.size();) {
      before = keys.size();
      for (const auto& [now, old] : renamed) {
        for (const std::string& k : std::vector<std::string>(keys.begin(), keys.end())) {
          if (k.starts_with(now)) keys.insert(old + k.substr(now.size()));
        }
      }
    }
    for (const Use& u : uses) {
      const auto hit = std::find_if(keys.begin(), keys.end(), [&](const std::string& k) {
        return std::any_of(u.keys.begin(), u.keys.end(), [&](const std::string& o) { return overlap(k, o); });
      });
      if (hit == keys.end()) continue;
      const bool whole = !ps.assignment.value.is_table();
      log.error(cfg::Stage::kS1, "CFG_CAMPAIGN_CONFLICT", cfg::Source::cli(static_cast<std::int64_t>(q) + 1),
                whole ? path : *hit, whole ? cfg::value_text(ps.assignment.value) : "-",
                (rename ? "the element is named by " : "the path is set by ") + u.where +
                    " of this campaign. --set would give every cell the same value. Change the campaign file instead.");
      break;
    }
  }
}

CampaignFileResult read_campaign_file(const fs::path& file, const cfg::Schema& schema, const cfg::FileSource& files,
                                      const fs::path& deploy_root) {
  CampaignFileResult res;
  CampaignFile f;
  f.path = normal_abs(file);
  f.rel_path = cfg::relative_source_path(f.path, deploy_root, f.path.parent_path());
  const std::optional<std::string> bytes = files.read(f.path);
  cfg::Source src;
  src.rank = cfg::SourceRank::kCampaignFile;
  src.where = f.rel_path;
  if (!bytes) {
    // An unreadable campaign file gives CFG_TOML_SYNTAX at S0 (CH10 10.5.2).
    res.log.error(cfg::Stage::kS0, "CFG_TOML_SYNTAX", src, "-", "-", "the file cannot be read");
    return res;
  }
  f.file_sha256 = hash::to_hex(hash::sha256(*bytes));
  serial::TomlParseResult parsed = serial::parse_toml(*bytes);
  for (const serial::TomlIssue& i : parsed.issues) {
    cfg::Source s = src;
    if (i.pos.line > 0) {
      s.line = i.pos.line;
      s.column = i.pos.column;
    }
    res.log.error(cfg::Stage::kS0, i.rule, std::move(s), i.path.empty() ? "-" : i.path, "-", i.detail);
  }
  if (!parsed.ok()) {
    res.log.sort();
    return res;
  }
  f.tree = std::move(parsed.root);
  Reader(schema, f, res.log).run();
  res.log.sort();
  if (!res.log.has_error()) {
    // The tree is kept as read; S1 converted values only inside its own copies of them.
    res.file = std::move(f);
  }
  return res;
}

std::optional<std::int64_t> cell_count(const CampaignFile& f) noexcept {
  const std::size_t arms = f.arms.empty() ? 1 : f.arms.size();
  if (arms > static_cast<std::size_t>(kMaxCells)) return std::nullopt;
  auto n = static_cast<std::int64_t>(arms);
  for (const Axis& a : f.axes) {
    const std::size_t m = a.values.size();
    if (n != 0 && m > static_cast<std::size_t>(kMaxCells / n)) return std::nullopt;
    n *= static_cast<std::int64_t>(m);
  }
  return n;
}

std::int64_t cell_number(const CampaignFile& f, const CellPos& p) noexcept {
  std::int64_t nu = p.arm ? static_cast<std::int64_t>(*p.arm) : 0;
  for (std::size_t l = 0; l < f.axes.size(); ++l) {
    nu = nu * static_cast<std::int64_t>(f.axes[l].values.size()) + static_cast<std::int64_t>(p.index[l]);
  }
  return nu;
}

CellPos cell_pos(const CampaignFile& f, std::int64_t cell) {
  CellPos p;
  p.index.assign(f.axes.size(), 0);
  std::int64_t rest = cell;
  for (std::size_t l = f.axes.size(); l-- > 0;) {
    const auto n = static_cast<std::int64_t>(f.axes[l].values.size());
    p.index[l] = static_cast<std::size_t>(rest % n);
    rest /= n;
  }
  if (!f.arms.empty()) p.arm = static_cast<std::size_t>(rest);
  return p;
}

std::vector<cfg::Assignment> cell_values(const CampaignFile& f, std::int64_t cell) {
  const CellPos p = cell_pos(f, cell);
  std::vector<cfg::Assignment> out;
  for (const SetItem& it : f.set) out.push_back(cfg::Assignment{it.key, it.value});
  if (p.arm) {
    for (const SetItem& it : f.arms[*p.arm].set) out.push_back(cfg::Assignment{it.key, it.value});
  }
  for (std::size_t l = 0; l < f.axes.size(); ++l) {
    const Axis& a = f.axes[l];
    for (std::size_t q = 0; q < a.keys.size(); ++q) out.push_back(cfg::Assignment{a.keys[q], a.values[p.index[l]][q]});
  }
  return out;
}

bool excluded(const CampaignFile& f, const cfg::Schema& schema, std::int64_t cell) {
  if (f.excludes.empty()) return false;
  const CellPos p = cell_pos(f, cell);
  for (const Exclude& x : f.excludes) {
    bool all = !x.match.empty();
    for (const SetItem& it : x.match) {
      if (it.key == "arm") {
        all = all && p.arm && it.value.is_string() && f.arms[*p.arm].name == it.value.as_string();
        continue;
      }
      const auto ref = find_axis_key(f, it.key);
      if (!ref) {
        all = false;
        continue;
      }
      const TomlValue& v = f.axes[ref->axis].values[p.index[ref->axis]][ref->key];
      const std::string a = jcs_of(schema, it.key, it.value);
      all = all && !a.empty() && a == jcs_of(schema, it.key, v);
    }
    if (all) return true;
  }
  return false;
}

serial::Value cell_axis_values(const CampaignFile& f, std::int64_t cell) {
  const CellPos p = cell_pos(f, cell);
  serial::Value o = serial::Value::object();
  for (std::size_t l = 0; l < f.axes.size(); ++l) {
    const Axis& a = f.axes[l];
    for (std::size_t q = 0; q < a.keys.size(); ++q) o.set(a.keys[q], serial::to_json(a.values[p.index[l]][q]));
  }
  serial::sort_members(o.as_object());
  return o;
}

std::string run_id(std::string_view campaign_id, std::uint64_t cell, std::uint64_t run) {
  return log::campaign_run_folder(campaign_id, cell, static_cast<std::uint32_t>(run));
}

std::string definition_hash(const CampaignFile& f) {
  serial::Value j = serial::to_json(f.tree);
  constexpr std::string_view kDrop[] = {"meta.title", "meta.description", "axis.name", "arm.label"};
  serial::prune_paths(j, kDrop);
  return serial::jcs_sha256_hex(j);
}

bool t1_double_conditions(const CampaignFile& f, const serial::TomlValue& base_tree, bool any_cell_excluded) {
  // 1. The base scenario declares exactly one [[target]], of kind BLAIR-PRESET, and no target group.
  const TomlValue* targets = base_tree.find("target");
  const TomlValue* groups = base_tree.find("target_group");
  if (groups != nullptr && groups->is_array() && !groups->as_array().empty()) return false;
  if (targets == nullptr || !targets->is_array() || targets->as_array().size() != 1) return false;
  const TomlValue& t = targets->as_array().front();
  const TomlValue* kind = t.find("kind");
  if (kind == nullptr || !kind->is_string() || kind->as_string() != "BLAIR-PRESET") return false;
  const TomlValue* name = t.find("name");
  // 2. Exactly one axis key changes that target's preset; its values are T1 - T6, each once; no cell is excluded.
  std::optional<AxisKeyRef> found;
  for (std::size_t l = 0; l < f.axes.size(); ++l) {
    for (std::size_t q = 0; q < f.axes[l].keys.size(); ++q) {
      const auto p = cfg::parse_path(f.axes[l].keys[q]);
      if (!p || p->plain() != "target.preset") continue;
      const std::string& sel = p->segments.front().selector;
      if (!sel.empty() && (name == nullptr || !name->is_string() || name->as_string() != sel)) continue;
      if (found) return false;
      found = AxisKeyRef{l, q};
    }
  }
  if (!found) return false;
  std::set<std::string> seen;
  for (const auto& row : f.axes[found->axis].values) {
    const TomlValue& v = row[found->key];
    if (!v.is_string() || !seen.insert(v.as_string()).second) return false;
  }
  if (seen != std::set<std::string>{"T1", "T2", "T3", "T4", "T5", "T6"}) return false;
  return !any_cell_excluded;
}

std::optional<AxisKeyRef> find_axis_key(const CampaignFile& f, std::string_view path) {
  for (std::size_t l = 0; l < f.axes.size(); ++l)
    for (std::size_t q = 0; q < f.axes[l].keys.size(); ++q)
      if (f.axes[l].keys[q] == path) return AxisKeyRef{l, q};
  return std::nullopt;
}

}  // namespace sim::app::campaign
