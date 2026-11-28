// SPDX-License-Identifier: MIT
#include "gui/editor/doc_writer.hpp"

#include <algorithm>
#include <utility>

namespace sim::gui::editor {
namespace {

using serial::TomlValue;
namespace cfg = sim::core::config;

// CH10 10.2.1 section order without the two arrays of tables.
constexpr std::string_view kTableSections[] = {
    "meta",  "run",           "site",   "geo",  "models",  "target_model", "radar",       "radar_control",
    "search", "cue",          "tracker", "track_mgmt", "track_class", "scenario", "policy",    "plugins",
    "alg",   "evaluation",    "oracle", "logging", "test"};

bool known_section(std::string_view s) {
  if (s == "target" || s == "target_group") return true;
  return std::find(std::begin(kTableSections), std::end(kTableSections), s) != std::end(kTableSections);
}

// A path is known when it or one of its prefixes is a schema element, or when it is a table of the schema.
bool known_path(const cfg::Schema& schema, std::string_view path) {
  if (schema.is_table(path)) return true;
  std::size_t end = path.size();
  while (true) {
    if (schema.match(path.substr(0, end)).element != nullptr) return true;
    const auto dot = path.rfind('.', end - 1);
    if (dot == std::string_view::npos || dot == 0) return false;
    end = dot;
  }
}

void append_key_path(std::string& out, std::string_view dotted) {
  std::size_t start = 0;
  while (true) {
    const auto dot = dotted.find('.', start);
    serial::append_toml_key(out, dotted.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start));
    if (dot == std::string_view::npos) return;
    out.push_back('.');
    start = dot + 1;
  }
}

void append_line(std::string& out, std::string_view key, const TomlValue& v) {
  append_key_path(out, key);
  out.append(" = ");
  if (!serial::append_toml_value(out, v)) out.append("nan");  // unreachable: S0 refuses non-finite reals
  out.push_back('\n');
}

class Writer {
 public:
  Writer(const cfg::Schema& schema, std::string* out, std::vector<std::string>* unknown)
      : schema_(schema), out_(out), unknown_(unknown) {}

  void document(const TomlValue& root) {
    if (out_ != nullptr) out_->append("# saved by PHAROS ").append(version_).append("\n");
    // TOML puts top-level values before the first header; such keys are never schema keys.
    for (const serial::TomlMember& m : root.as_table()) {
      if (m.value.is_table() || (m.value.is_array() && (m.key == "target" || m.key == "target_group"))) continue;
      note_unknown(m.key);
      if (out_ != nullptr) append_line(*out_, m.key, m.value);
    }
    for (std::string_view s : kTableSections) {
      if (const TomlValue* v = root.find(s); v != nullptr && v->is_table()) table(std::string(s), *v);
    }
    for (const serial::TomlMember& m : root.as_table()) {  // unknown sections, name (byte) order
      if (m.value.is_table() && !known_section(m.key)) table(m.key, m.value);
    }
    for (std::string_view s : {std::string_view("target_group"), std::string_view("target")}) {
      const TomlValue* v = root.find(s);
      if (v == nullptr) continue;
      if (v->is_array()) elements(s, *v);
      else if (v->is_table()) table(std::string(s), *v);
    }
  }

  void set_version(std::string_view v) { version_ = v; }

 private:
  void note_unknown(std::string path) {
    if (unknown_ != nullptr) unknown_->push_back(std::move(path));
  }

  // Rule 2 with the 13.3.3 placement of unknown keys: header and direct values (known, then unknown, each in byte
  // order), then the sub-tables depth first (known, then unknown).
  void table(const std::string& path, const TomlValue& t) {
    std::vector<const serial::TomlMember*> known_values, unknown_values, known_tables, unknown_tables;
    for (const serial::TomlMember& m : t.as_table()) {
      if (path == "meta" && m.key == "resolution") continue;  // 13.3.3: meta.resolution is not written
      const std::string p = path + "." + m.key;
      const bool known = known_path(schema_, p);
      if (m.value.is_table() && !m.value.as_table().empty()) (known ? known_tables : unknown_tables).push_back(&m);
      else (known ? known_values : unknown_values).push_back(&m);
    }
    if (!known_values.empty() || !unknown_values.empty()) {
      if (out_ != nullptr) {
        out_->append("\n[");
        append_key_path(*out_, path);
        out_->append("]\n");
      }
      for (const serial::TomlMember* m : known_values) {
        if (out_ != nullptr) append_line(*out_, m->key, m->value);
      }
      for (const serial::TomlMember* m : unknown_values) {
        note_unknown(path + "." + m->key);
        if (out_ != nullptr) append_line(*out_, m->key, m->value);
      }
    }
    for (const serial::TomlMember* m : known_tables) table(path + "." + m->key, m->value);
    for (const serial::TomlMember* m : unknown_tables) table(path + "." + m->key, m->value);
  }

  static void leaves(const TomlValue& t, const std::string& prefix,
                     std::vector<std::pair<std::string, const TomlValue*>>& out) {
    for (const serial::TomlMember& m : t.as_table()) {
      const std::string key = prefix.empty() ? m.key : prefix + "." + m.key;
      if (m.value.is_table() && !m.value.as_table().empty()) leaves(m.value, key, out);
      else out.emplace_back(key, &m.value);
    }
  }

  // Rule 3: one header per element, element-relative dotted keys in path byte order (unknown fields last).
  void elements(std::string_view section, const TomlValue& arr) {
    std::vector<std::size_t> order(arr.as_array().size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    if (section == "target") {  // TargetId order (EQ-10-006): declared ids when every target has one, else file order
      bool all_ids = !order.empty();
      for (const TomlValue& el : arr.as_array()) {
        const TomlValue* id = el.is_table() ? el.find("id") : nullptr;
        all_ids = all_ids && id != nullptr && id->is_int();
      }
      if (all_ids) {
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
          return arr.as_array()[a].find("id")->as_int() < arr.as_array()[b].find("id")->as_int();
        });
      }
    }
    for (std::size_t i : order) {
      const TomlValue& el = arr.as_array()[i];
      if (out_ != nullptr) {
        out_->append("\n[[");
        out_->append(section);
        out_->append("]]\n");
      }
      if (!el.is_table()) continue;
      std::vector<std::pair<std::string, const TomlValue*>> all;
      leaves(el, {}, all);
      std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
      std::vector<const std::pair<std::string, const TomlValue*>*> unknown;
      for (const auto& kv : all) {
        if (!known_path(schema_, std::string(section) + "." + kv.first)) {
          unknown.push_back(&kv);
          continue;
        }
        if (out_ != nullptr) append_line(*out_, kv.first, *kv.second);
      }
      for (const auto* kv : unknown) {
        note_unknown(std::string(section) + "[" + std::to_string(i) + "]." + kv->first);
        if (out_ != nullptr) append_line(*out_, kv->first, *kv->second);
      }
    }
  }

  const cfg::Schema& schema_;
  std::string* out_;
  std::vector<std::string>* unknown_;
  std::string_view version_;
};

}  // namespace

std::string save_text(const TomlValue& layer, const cfg::Schema& schema, std::string_view version) {
  std::string out;
  Writer w(schema, &out, nullptr);
  w.set_version(version);
  w.document(layer);
  return out;
}

std::vector<std::string> unknown_keys(const TomlValue& layer, const cfg::Schema& schema) {
  std::vector<std::string> out;
  Writer w(schema, nullptr, &out);
  w.document(layer);
  return out;
}

}  // namespace sim::gui::editor
