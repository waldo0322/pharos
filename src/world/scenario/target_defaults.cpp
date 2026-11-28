// SPDX-License-Identifier: MIT
// src/world/scenario/target_defaults.cpp (sim_world). See target_defaults.hpp.
#include "world/scenario/target_defaults.hpp"

#include <string>
#include <string_view>

#include "core/config/fill.hpp"
#include "world/scenario/tree_access.hpp"

namespace sim::world::scenario {

namespace cfg = core::config;
using serial::TomlValue;

TargetDefaults::TargetDefaults(const cfg::Schema& schema, const cfg::ResolvedConfig& c) : schema_(schema), c_(c) {}

std::optional<TomlValue> TargetDefaults::passed(const TomlValue& group, std::string_view field) const {
  if (const TomlValue* v = group.find_path(field); v != nullptr) return *v;
  const cfg::Element* e = schema_.find("target." + std::string(field));
  if (e == nullptr) return std::nullopt;
  return cfg::member_default(*e, group, cfg::TreeContext(c_.tree, schema_, c_.variants));
}

void TargetDefaults::apply(TomlValue& el) const {
  constexpr std::string_view kPrefix = "target.";
  const TomlValue declared = el;
  const cfg::TreeContext tree(c_.tree, schema_, c_.variants);
  const cfg::TreeContext ec = tree.for_element("target", declared);
  for (const cfg::Element& e : schema_.elements()) {
    if (e.scope != cfg::Scope::kTarget || std::string_view(e.path).substr(0, kPrefix.size()) != kPrefix) continue;
    const std::string_view f = std::string_view(e.path).substr(kPrefix.size());
    if (declared.find_path(f) != nullptr) continue;
    if (!cfg::key_active(e, tree, c_.used_items, c_.variants)) continue;
    // The default_for rule of fill: the first default_if that holds for the element, else the plain default.
    const TomlValue* v = nullptr;
    for (const cfg::ConditionalValue& cv : e.default_if) {
      if (ec.evaluate(cv.when)) {
        v = &cv.value;
        break;
      }
    }
    if (v == nullptr && e.default_value) v = &*e.default_value;
    if (v != nullptr) detail::set_path(el, f, *v);
  }
}

}  // namespace sim::world::scenario
