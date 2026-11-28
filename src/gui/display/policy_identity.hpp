// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit"
#endif
#pragma once

#include "app/plugin_table.hpp"
#include "app/policy_comparison.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/display_text.hpp"
#include <charconv>

namespace sim::gui::display {

inline std::string component_label(std::string_view id, std::string_view fallback = {}) {
  if (id.empty()) return "Non-preemptive EDF (built-in)";
  if (id == "ALG-EDF-v1") return "Static revisit table";
  if (id == "ALG-DM-v1") return "Non-preemptive DM";
  if (id == "ALG-MWMR-v1") return "Maneuver-state revisit and priority dispatch";
  if (id == "ALG-WEDD-v1") return "Weighted earliest due date (WEDD)";
  if (id == "ALG-WMDD-v1") return "Weighted modified due date (WMDD)";
  if (id == "ALG-WB-v1") return "Watson–Blair revisit rule";
  if (id == "ALG-VKB-v1") return "Van Keuk–Blackman revisit rule";
  if (id == "ALG-TB-v1") return "Time-balance selection rule";
  if (id == "ALG-HPEDF-v1") return "HiPrEDF composite-rank selection rule";
  return std::string(fallback.empty() ? id : fallback);
}

inline std::string component_tooltip(std::string_view id, std::string_view description = {}) {
  if (id.empty()) return "Non-preemptive EDF: the ready job with the earliest absolute deadline runs to completion.";
  if (id == "ALG-DM-v1") return "Non-preemptive DM: the ready job with the shortest relative deadline runs to completion.";
  if (id == "ALG-EDF-v1") return "Static revisit table: a fixed range table supplies the revisit period and dwells per look.";
  const auto name = component_label(id);
  if (description.empty() || description == name) return name;
  return name + ": " + std::string(description);
}

inline std::string policy_layers(const RunStatic& run) {
  std::string text;
  bool dispatch = false;
  for (const auto& component : run.plugins) {
    std::string layers;
    for (unsigned layer = 0; layer != 3; ++layer) {
      if (!(component.layers & (1u << layer))) continue;
      if (!layers.empty()) layers += " + ";
      layers += "L" + std::to_string(layer + 1);
      dispatch |= layer == 1;
    }
    if (layers.empty()) continue;
    if (!text.empty()) text += " · ";
    const auto name = component.alg_id == "ALG-EDF-v1" ? "Static revisit table" :
        component_label(component.alg_id, component.short_name);
    text += name + " (" + layers + ")";
  }
  if (!dispatch && !text.empty()) text += " · Non-preemptive EDF (L2)";
  return text;
}

inline std::string policy_identity(const RunStatic& run) {
  std::array<control::PolicyOwnerName, 3> owners{};
  for (const auto& plugin : run.plugins) {
    for (std::size_t i = 0; i < owners.size(); ++i)
      if (plugin.layers & (1u << i)) owners[i] = {plugin.alg_id, plugin.short_name, true};
  }
  return owners[0].alg_id.empty() ? run.policy_name : app::display_policy_name(std::move(owners));
}

inline RunStatic recorded_policy(const serial::Value& m) {
  RunStatic policy;
  const auto text = [](const serial::Value& plugin, const char* key) {
    const auto* value = plugin.find(key);
    return value && value->is_string() ? value->as_string() : std::string{};
  };
  if (const auto* plugins = m.find("plugins"); plugins && plugins->is_array()) {
    for (const auto& plugin : plugins->as_array()) {
      PluginStatic component;
      component.alg_id = text(plugin, "alg_id");
      component.short_name = text(plugin, "short_name");
      const auto* roles = plugin.find("layers");
      if (!roles || !roles->is_array()) continue;
      for (const auto& role : roles->as_array()) {
        if (!role.is_string()) continue;
        const auto& token = role.as_string();
        if (token.size() == 2 && token[0] == 'L' && token[1] >= '1' && token[1] <= '3')
          component.layers |= 1u << (token[1] - '1');
      }
      if (component.layers) policy.plugins.push_back(std::move(component));
    }
  }
  return policy;
}

inline std::string policy_identity(const serial::Value& manifest) {
  const auto policy = recorded_policy(manifest);
  if (!policy.plugins.empty()) return policy_identity(policy);
  std::array<control::PolicyOwnerName, 3> owners{};
  const auto* plugins = manifest.find("plugins");
  for (std::size_t i = 0; i < owners.size(); ++i) {
    auto owner = app::campaign::role_owner(manifest, "L" + std::to_string(i + 1));
    if (!owner) continue;
    const auto& id = owner->find("alg_id")->as_string();
    for (const auto& plugin : plugins->as_array()) {
      const auto* key = plugin.find("alg_id");
      if (!key || !key->is_string() || key->as_string() != id) continue;
      const auto* name = plugin.find("short_name");
      owners[i] = {id, name && name->is_string() ? name->as_string() : id,
                   true};  // Display a component once even in a legacy recording.
      break;
    }
  }
  if (owners[0].alg_id.empty()) return {};  // Missing or ambiguous recorded ownership.
  return app::display_policy_name(std::move(owners));
}

inline std::optional<std::int64_t> recorded_duration(const serial::Value& manifest) {
  const auto* value = manifest.find("config");
  for (auto key : {"resolved", "run", "end_us"}) value = value ? value->find(key) : nullptr;
  if (!value) return {};
  if (value->is_int() && value->as_int() >= 0) return value->as_int();
  if (!value->is_string()) return {};
  const auto& s = value->as_string();
  std::int64_t us = 0;
  const auto result = std::from_chars(s.data(), s.data() + s.size(), us);
  if (result.ec == std::errc{} && result.ptr == s.data() + s.size() && us >= 0) return us;
  return {};
}

inline std::string run_identity(const RunStatic& run, std::string_view status = {}) {
  return gui::run_identity(run.scenario_id, policy_identity(run), std::to_string(run.master_seed),
                           std::to_string(run.run_index), run.t_end_us, run.log_level, status);
}

}  // namespace sim::gui::display
