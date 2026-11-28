// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

#include "core/registry/ids.hpp"
#include "core/serial/json.hpp"

namespace sim::app::campaign {

// The recorded owner of a role, in a form suitable for comparing runs from different builds.
// Role and event lists describe sets. Arrays inside the owner's parameters retain their order.
inline std::optional<serial::Value> role_owner(const serial::Value& manifest, std::string_view role) {
  using serial::Value;
  const Value* plugins = manifest.find("plugins");
  const Value* config = manifest.find("config");
  const Value* resolved = config ? config->find("resolved") : nullptr;
  if (!plugins || !plugins->is_array() || !resolved || !resolved->is_object()) return std::nullopt;

  const auto token_set = [](const Value* list) -> std::optional<serial::Array> {
    if (!list || !list->is_array()) return std::nullopt;
    auto tokens = list->as_array();
    if (!std::all_of(tokens.begin(), tokens.end(), [](const Value& v) { return v.is_string(); })) return std::nullopt;
    std::sort(tokens.begin(), tokens.end(), [](const Value& a, const Value& b) { return a.as_string() < b.as_string(); });
    return tokens;
  };
  std::optional<Value> owner;
  for (const Value& plugin : plugins->as_array()) {
    auto layers = token_set(plugin.find("layers"));
    if (!layers) return std::nullopt;
    if (std::none_of(layers->begin(), layers->end(), [&](const Value& v) { return v.as_string() == role; })) continue;
    const Value* id = plugin.find("alg_id");
    const Value* variant = plugin.find("variant");
    if (owner || !id || !id->is_string() || !variant || !variant->is_string() || variant->as_string().empty())
      return std::nullopt;
    const auto key = core::registry::short_name(id->as_string());
    if (key.empty()) return std::nullopt;
    const Value* alg = resolved->find("alg");
    if (alg && !alg->is_object()) return std::nullopt;
    const Value* params = alg ? alg->find(key) : nullptr;
    if (params && !params->is_object()) return std::nullopt;

    owner = Value::object();
    owner->set("alg_id", *id);
    owner->set("variant", *variant);
    owner->set("layers", Value::array(std::move(*layers)));
    owner->set("params", params ? *params : Value::object());
    if (const Value* interface_name = plugin.find("interface")) {
      if (!interface_name->is_string()) return std::nullopt;
      owner->set("interface", *interface_name);
    }
    if (const Value* list = plugin.find("events")) {
      auto events = token_set(list);
      if (!events) return std::nullopt;
      owner->set("events", Value::array(std::move(*events)));
    }
  }
  return owner;
}

}  // namespace sim::app::campaign
