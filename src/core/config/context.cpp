// SPDX-License-Identifier: MIT
// src/core/config/context.cpp (sim_core). See context.hpp.
#include "core/config/context.hpp"

#include "core/config/values.hpp"

namespace sim::core::config {
namespace {

using serial::TomlValue;

// Default conditions refer to fields of the same element; this bounds the recursion of field_value. The registry
// forbids cycles of key atoms (CH10 10.1.6a), so real conditions stay far below it.
constexpr int kMaxDepth = 16;

bool has_prefix(std::string_view s, std::string_view p) noexcept { return s.substr(0, p.size()) == p; }

std::span<const TomlValue> array_of(const TomlValue& tree, std::string_view key) {
  const TomlValue* a = tree.find(key);
  if (a == nullptr || !a->is_array()) return {};
  return a->as_array();
}

}  // namespace

bool kind_is_aircraft(std::string_view kind) noexcept {
  return kind == "BLAIR-PRESET" || kind == "AIRCRAFT-SEGMENTS" || kind == "AIRCRAFT-RANDOM" || kind == "AIRCRAFT-ARC";
}

TreeContext::TreeContext(const TomlValue& tree, const Schema& schema, const VariantMap& variants)
    : tree_(tree), schema_(schema), variants_(variants) {}

TreeContext TreeContext::for_element(std::string_view section, const TomlValue& element) const {
  TreeContext c(tree_, schema_, variants_);
  c.section_ = section;
  c.element_ = &element;
  return c;
}

std::string_view TreeContext::variant_of(std::string_view item_id) const {
  const auto it = variants_.find(item_id);
  return it == variants_.end() ? std::string_view() : std::string_view(it->second);
}

bool TreeContext::plugin_listed(std::string_view alg_id) const {
  const TomlValue* list = global_value("policy.plugins");
  if (list == nullptr || !list->is_array()) return false;
  for (const TomlValue& v : list->as_array()) {
    if (v.is_string() && v.as_string() == alg_id) return true;
  }
  return false;
}

bool TreeContext::has_aircraft() const {
  for (const TomlValue& t : array_of(tree_, "target")) {
    const TomlValue* k = t.find("kind");
    if (k != nullptr && k->is_string() && kind_is_aircraft(k->as_string())) return true;
  }
  for (const TomlValue& g : array_of(tree_, "target_group")) {
    const TomlValue* k = g.find("kind");
    if (k != nullptr && k->is_string() && k->as_string() == "AIRCRAFT") return true;
  }
  return false;
}

bool TreeContext::has_kind(std::string_view kind) const {
  for (const TomlValue& t : array_of(tree_, "target")) {
    const TomlValue* k = t.find("kind");
    if (k != nullptr && k->is_string() && k->as_string() == kind) return true;
  }
  return false;
}

bool TreeContext::has_group() const { return !array_of(tree_, "target_group").empty(); }

std::int64_t TreeContext::explicit_count() const { return static_cast<std::int64_t>(array_of(tree_, "target").size()); }

bool TreeContext::evaluate(const registry::Cond& c) const { return registry::evaluate(c, *this); }

const TomlValue* TreeContext::global_value(std::string_view path) const {
  if (const TomlValue* v = tree_.find_path(path)) return v;
  const SchemaMatch m = schema_.match(path);
  if (m.element == nullptr) return nullptr;
  if (depth_ < kMaxDepth) {
    ++depth_;
    TreeContext top(tree_, schema_, variants_);
    top.depth_ = depth_;
    for (const ConditionalValue& cv : m.element->default_if) {
      if (top.evaluate(cv.when)) {
        --depth_;
        return &cv.value;
      }
    }
    --depth_;
  }
  const auto& d = m.cls.empty() ? m.element->default_value : m.element->class_default(m.cls);
  return d ? &*d : nullptr;
}

const TomlValue* TreeContext::field_value(std::string_view section, const TomlValue& element,
                                          std::string_view field) const {
  if (const TomlValue* v = element.find_path(field)) return v;
  const SchemaMatch m = schema_.match(std::string(section) + "." + std::string(field));
  if (m.element == nullptr) return nullptr;
  if (depth_ < kMaxDepth) {
    ++depth_;
    TreeContext ec = for_element(section, element);
    ec.depth_ = depth_;
    for (const ConditionalValue& cv : m.element->default_if) {
      if (ec.evaluate(cv.when)) {
        --depth_;
        return &cv.value;
      }
    }
    --depth_;
  }
  return m.element->default_value ? &*m.element->default_value : nullptr;
}

bool TreeContext::key_equals(std::string_view path, std::string_view value) const {
  const bool target = has_prefix(path, "target.");
  const bool group = has_prefix(path, "target_group.");
  if (element_ != nullptr && !target && !group) {
    const TomlValue* v = field_value(section_, *element_, path);
    return v != nullptr && value_matches(*v, value);
  }
  if (target || group) {
    const std::string_view section = target ? "target" : "target_group";
    const std::string_view field = path.substr(section.size() + 1);
    for (const TomlValue& el : array_of(tree_, section)) {
      const TomlValue* v = field_value(section, el, field);
      if (v != nullptr && value_matches(*v, value)) return true;
    }
    return false;
  }
  const TomlValue* v = global_value(path);
  return v != nullptr && value_matches(*v, value);
}

bool TreeContext::declared(std::string_view path) const {
  const bool target = has_prefix(path, "target.");
  const bool group = has_prefix(path, "target_group.");
  if (element_ != nullptr && !target && !group) return element_->find_path(path) != nullptr;
  if (target || group) {
    const std::string_view section = target ? "target" : "target_group";
    const std::string_view field = path.substr(section.size() + 1);
    for (const TomlValue& el : array_of(tree_, section)) {
      if (el.find_path(field) != nullptr) return true;
    }
    return false;
  }
  return tree_.find_path(path) != nullptr;
}

}  // namespace sim::core::config
