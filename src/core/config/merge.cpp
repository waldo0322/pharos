// SPDX-License-Identifier: MIT
// src/core/config/merge.cpp (sim_core). See layers.hpp.
#include <charconv>

#include "core/config/layers.hpp"
#include "core/config/values.hpp"

namespace sim::core::config {
namespace {

using serial::TomlValue;

bool is_element_section(std::string_view s) noexcept { return s == "target" || s == "target_group"; }

void forget(Origins& o, const std::string& key) {
  auto it = o.lower_bound(key);
  while (it != o.end() && it->first.compare(0, key.size(), key) == 0) {
    const std::string_view rest = std::string_view(it->first).substr(key.size());
    if (rest.empty() || rest.front() == '.' || rest.front() == '[') it = o.erase(it);
    else ++it;
  }
}

void record_value(Origins& o, const std::string& key, const TomlValue& v, const Layer& layer) {
  if (v.is_table()) {
    if (!key.empty()) o[key] = layer.at(v.pos());  // the table itself: the source of its undeclared keys
    for (const serial::TomlMember& m : v.as_table()) record_value(o, join_key(key, m.key), m.value, layer);
    return;
  }
  o[key] = layer.at(v.pos());
}

void record(Origins& o, const std::string& key, const TomlValue& v, const Layer& layer) {
  forget(o, key);
  record_value(o, key, v, layer);
}

void merge_into(TomlValue& dst, const std::string& prefix, const TomlValue& src, const Layer& layer, Origins& o) {
  for (const serial::TomlMember& m : src.as_table()) {
    const std::string key = join_key(prefix, m.key);
    TomlValue* existing = dst.find(m.key);
    if (m.value.is_table() && existing != nullptr && existing->is_table()) {
      merge_into(*existing, key, m.value, layer, o);
    } else {
      dst.set(m.key, m.value);
      record(o, key, m.value, layer);
    }
  }
}

void record_elements(Origins& o, std::string_view section, const TomlValue& arr, const Layer& layer) {
  forget(o, std::string(section));
  if (!arr.is_array()) return;
  for (std::size_t i = 0; i < arr.as_array().size(); ++i) {
    const TomlValue& el = arr.as_array()[i];
    const std::string key = element_key(section, i);
    if (el.is_table()) {
      o[key] = layer.at(el.pos());
      for (const serial::TomlMember& m : el.as_table()) record_value(o, join_key(key, m.key), m.value, layer);
    }
  }
}

}  // namespace

Source Layer::at(serial::SourcePos p) const {
  Source s = source;
  if (is_file() && p.line > 0) {
    s.line = p.line;
    s.column = p.column;
  }
  return s;
}

Source Merged::source_of(std::string_view key) const {
  // CH10 10.5.3 <source>: where the value was set last; a value no layer set is a default, "registry". A caller
  // that wants a table's position (CFG_REQUIRED of a class or element key) passes the table's key.
  const auto it = origins.find(key);
  return it != origins.end() ? it->second : Source::registry();
}

std::string join_key(std::string_view prefix, std::string_view name) {
  std::string s(prefix);
  if (!s.empty()) s.push_back('.');
  s.append(name);
  return s;
}

std::string element_key(std::string_view section, std::size_t i, std::string_view field) {
  std::string s(section);
  s.push_back('[');
  s.append(std::to_string(i));
  s.push_back(']');
  if (!field.empty()) {
    s.push_back('.');
    s.append(field);
  }
  return s;
}

std::string display_path(const TomlValue& tree, std::string_view key) {
  const auto br = key.find('[');
  if (br == std::string_view::npos || !is_element_section(key.substr(0, br))) return std::string(key);
  const auto close = key.find(']', br);
  if (close == std::string_view::npos) return std::string(key);
  std::size_t index = 0;
  const auto [p, ec] = std::from_chars(key.data() + br + 1, key.data() + close, index);
  if (ec != std::errc() || p != key.data() + close) return std::string(key);
  const std::string_view section = key.substr(0, br);
  // SPEC-GAP: 10.5.3 writes target paths with the element's name; an element without a valid name is written by
  // its index (a selector starts with a letter, so the two cannot clash).
  std::string label = std::to_string(index);
  if (const TomlValue* arr = tree.find(section); arr != nullptr && arr->is_array() && index < arr->as_array().size()) {
    const TomlValue* name = arr->as_array()[index].find("name");
    if (name != nullptr && name->is_string() && parse_path("x[" + name->as_string() + "]")) label = name->as_string();
  }
  return std::string(section) + "[" + label + "]" + std::string(key.substr(close + 1));
}

void merge_file(Merged& d, const Layer& layer) {
  for (const serial::TomlMember& m : layer.tree.as_table()) {
    if (m.key == "meta" || is_element_section(m.key)) {
      if (layer.role != LayerRole::kScenario) continue;
      d.tree.set(m.key, m.value);
      if (m.key == "meta") record(d.origins, m.key, m.value, layer);
      else record_elements(d.origins, m.key, m.value, layer);
      continue;
    }
    TomlValue* existing = d.tree.find(m.key);
    if (m.value.is_table() && existing != nullptr && existing->is_table()) {
      merge_into(*existing, m.key, m.value, layer, d.origins);
    } else {
      d.tree.set(m.key, m.value);
      record(d.origins, m.key, m.value, layer);
    }
  }
}

void merge_assignment(Merged& d, const Layer& layer, const Assignment& a, ValidationLog& log) {
  auto fail = [&](std::string text) {
    log.error(Stage::kS2, "CFG_PATH", layer.source, a.path, value_text(a.value), std::move(text));
  };
  std::string why;
  const auto path = parse_path(a.path, &why);
  if (!path) return fail("path does not follow the grammar: " + why);
  TomlValue* cur = &d.tree;
  std::string key;
  const std::size_t n = path->segments.size();
  for (std::size_t i = 0; i < n; ++i) {
    const PathSegment& seg = path->segments[i];
    const bool last = i + 1 == n;
    if (!seg.selector.empty()) {
      if (i != 0 || !is_element_section(seg.name)) return fail("a selector applies only to target and target_group");
      TomlValue* arr = cur->find(seg.name);
      std::size_t found = 0, index = 0;
      if (arr != nullptr && arr->is_array()) {
        for (std::size_t k = 0; k < arr->as_array().size(); ++k) {
          const TomlValue* nm = arr->as_array()[k].find("name");
          if (nm != nullptr && nm->is_string() && nm->as_string() == seg.selector) {
            if (found++ == 0) index = k;
          }
        }
      }
      if (found == 0) return fail("no " + seg.name + " element is named " + seg.selector);
      if (found > 1) return fail(std::to_string(found) + " " + seg.name + " elements are named " + seg.selector);
      if (last) return fail("a path cannot replace a whole " + seg.name + " element");
      cur = &arr->as_array()[index];
      key = element_key(seg.name, index);
      continue;
    }
    if (i == 0 && is_element_section(seg.name)) {
      return fail("elements of " + seg.name + " are chosen with a selector; layers 4 and 5 add no element");
    }
    const std::string next_key = join_key(key, seg.name);
    if (last) {
      TomlValue* existing = cur->find(seg.name);
      if (a.value.is_table() && existing != nullptr && existing->is_table()) {
        merge_into(*existing, next_key, a.value, layer, d.origins);
      } else {
        cur->set(seg.name, a.value);
        record(d.origins, next_key, a.value, layer);
      }
      return;
    }
    TomlValue* next = cur->find(seg.name);
    if (next == nullptr) {
      next = &cur->set(seg.name, TomlValue());
      d.origins[next_key] = layer.source;   // the table this layer creates on the way
    }
    if (!next->is_table()) return fail("the path passes through the value " + display_path(d.tree, next_key));
    cur = next;
    key = next_key;
  }
}

}  // namespace sim::core::config
