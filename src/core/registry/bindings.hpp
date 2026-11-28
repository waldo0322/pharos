// SPDX-License-Identifier: MIT
// src/core/registry/bindings.hpp (sim_core). The registry side of the code binding table and of the startup
// self-check (CH02 2.8.3, 2.7a.2, Algorithm 2.4 SELF_CHECK).
//
// The binding table itself (sim::app::kBindings, src/app/bindings/model_bindings.cpp) maps (item ID, variant) to
// a function that sets a component option; it lives in sim_app with the run assembler. This header gives what the
// table is checked against: the set of (ID, variant) that need exactly one binding, and the bijection check, for a
// table of any element type that has the members id and variant (string views).
#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/registry/registry.hpp"

namespace sim::core::registry {

struct BindingKey {
  std::string_view id;
  std::string_view variant;
  friend bool operator==(const BindingKey&, const BindingKey&) = default;
};

// Byte order of (id, variant), the order of the binding table (CH02 2.8.3).
bool binding_less(const BindingKey& a, const BindingKey& b) noexcept;

// The (ID, variant) of every ACTIVE entry of the kinds the binding table holds (MDL items and INF items with more
// than one variant; ALG items are made by the plug-in registration table, single-variant INF items need no binding)
// whose variant has implemented = true, in byte order of (id, variant). Views into reg.
std::vector<BindingKey> required_bindings(const Registry& reg);

// CH02 2.8.3 self-check: the table is strictly increasing in (id, variant) byte order, every key is such a
// registry variant, and every such variant has exactly one key. Empty when it holds, else one English line per
// violation (the executable exits with code 1).
std::vector<std::string> check_bindings(const Registry& reg, std::span<const BindingKey> table);

template <class Binding>
std::vector<std::string> check_binding_table(const Registry& reg, std::span<const Binding> table) {
  std::vector<BindingKey> keys;
  keys.reserve(table.size());
  for (const Binding& b : table) keys.push_back(BindingKey{b.id, b.variant});
  return check_bindings(reg, keys);
}

// The registry part of the CH02 2.7a.2 self-check of the plug-in registration table: condition 1 (ALG ID byte order,
// strictly increasing) and every registered ID being an ACTIVE ALG entry of the registry. Conditions 2 - 7 compare
// plug-in metadata (PluginMeta, CH08 8.6.4) with the entry and belong to the plug-in host.
std::vector<std::string> check_registered_plugins(const Registry& reg, std::span<const std::string_view> alg_ids);

}  // namespace sim::core::registry
