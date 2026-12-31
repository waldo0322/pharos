// SPDX-License-Identifier: MIT
// src/core/config/writer.cpp (sim_core). See writer.hpp.
#include "core/config/writer.hpp"

#include <algorithm>
#include <tuple>
#include <utility>
#include <vector>

namespace sim::core::config {
namespace {

using serial::TomlValue;

// CH10 10.2.1 section order; [test] is written only in a TEST run, the one run whose C holds it (rule 20).
constexpr std::string_view kSections[] = {
    "meta",          "run",    "site",       "geo",         "models",   "target_model", "radar",
    "radar_control", "search", "cue",        "tracker",     "track_mgmt", "track_class", "scenario",
    "policy",        "plugins", "alg",       "evaluation",  "oracle",   "logging",      "test",
    "target_group",  "target"};

void append_value(std::string& out, const TomlValue& v) {
  out.append(" = ");
  if (!serial::append_toml_value(out, v)) out.append("nan");  // unreachable: S0 refuses non-finite reals
  out.push_back('\n');
}

// Rule 2: header and direct values, then sub-tables depth first in key byte order (TomlTable keeps that order).
void write_table(std::string& out, const std::string& path, const TomlValue& t) {
  bool header = false;
  for (const serial::TomlMember& m : t.as_table()) {
    if (m.value.is_table()) continue;
    if (!header) {
      out.append("\n[");
      out.append(path);
      out.append("]\n");
      header = true;
    }
    serial::append_toml_key(out, m.key);
    append_value(out, m.value);
  }
  for (const serial::TomlMember& m : t.as_table()) {
    if (!m.value.is_table()) continue;
    std::string child = path + ".";
    serial::append_toml_key(child, m.key);
    write_table(out, child, m.value);
  }
}

// A value of an element. The unquoted path decides the order, `toml` is the path as the file spells it.
struct Leaf {
  std::string path;
  std::string toml;
  const TomlValue* value;
};

void element_leaves(const TomlValue& t, const std::string& path, const std::string& toml, std::vector<Leaf>& out) {
  for (const serial::TomlMember& m : t.as_table()) {
    Leaf leaf{path + m.key, toml, &m.value};
    serial::append_toml_key(leaf.toml, m.key);
    if (m.value.is_table() && !m.value.as_table().empty()) element_leaves(m.value, leaf.path + ".", leaf.toml + ".", out);
    else out.push_back(std::move(leaf));
  }
}

// Rule 3: one [[section]] per element, its values as element-relative dotted keys in path byte order.
void write_elements(std::string& out, std::string_view section, const TomlValue& arr) {
  for (const TomlValue& el : arr.as_array()) {
    out.append("\n[[");
    out.append(section);
    out.append("]]\n");
    if (!el.is_table()) continue;
    std::vector<Leaf> leaves;
    element_leaves(el, {}, {}, leaves);
    std::sort(leaves.begin(), leaves.end(),
              [](const Leaf& a, const Leaf& b) { return std::tie(a.path, a.toml) < std::tie(b.path, b.toml); });
    for (const Leaf& leaf : leaves) {
      out.append(leaf.toml);
      append_value(out, *leaf.value);
    }
  }
}

void write_section(std::string& out, std::string_view name, const TomlValue& v) {
  if ((name == "target" || name == "target_group") && v.is_array()) write_elements(out, name, v);
  else if (v.is_table()) write_table(out, std::string(name), v);
}

}  // namespace

std::string write_canonical(const TomlValue& tree, std::string_view version) {
  std::string out = "# resolved by PHAROS (resolved-file version ";
  out.append(version);
  out.append("); do not edit\n");
  for (std::string_view s : kSections) {
    if (const TomlValue* v = tree.find(s)) write_section(out, s, *v);
  }
  return out;
}

TomlValue config_file_tree(const TomlValue& c, std::string_view version) {
  TomlValue t = c;
  TomlValue* meta = t.find("meta");
  if (meta == nullptr || !meta->is_table()) meta = &t.set("meta", TomlValue());
  meta->set("resolution", TomlValue::string("CONFIG"));
  meta->set("generator", TomlValue::string(std::string(version)));
  return t;
}

}  // namespace sim::core::config
