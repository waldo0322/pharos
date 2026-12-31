// SPDX-License-Identifier: MIT
// src/app/plugin_naming.cpp (sim_app). The registered naming of plugin_table.hpp.
#include "app/plugin_table.hpp"

#include <map>
#include <memory>
#include <mutex>
#include <utility>

#include <pharos/plugin_api.hpp>

#include "app/platform/platform.hpp"

namespace sim::app {

namespace {

// The naming kept so far, by registration; an entry never changes once made.
struct NamingStore {
  std::mutex mutex;
  std::map<const plugin::detail::Registration*, std::optional<RegisteredNaming>> by_reg;
};

NamingStore& naming_store() {
  static NamingStore s;
  return s;
}

std::optional<RegisteredNaming> read_naming(const plugin::detail::Registration& reg) noexcept {
  try {
    if (reg.factory == nullptr) return std::nullopt;
    const std::unique_ptr<plugin::IPlugin> obj = reg.factory();
    if (obj == nullptr) return std::nullopt;
    const plugin::PluginMeta& m = obj->meta();
    return RegisteredNaming{std::string(m.short_name), m.layers, obj->policy() != nullptr};
  } catch (...) {
    return std::nullopt;
  }
}

}  // namespace

std::optional<RegisteredNaming> registered_naming(const plugin::detail::Registration& reg) {
  NamingStore& s = naming_store();
  const std::lock_guard<std::mutex> lock(s.mutex);
  auto it = s.by_reg.find(&reg);
  if (it == s.by_reg.end()) {
    const auto mxcsr = platform::read_mxcsr();
    auto naming = read_naming(reg);
    platform::restore_mxcsr(mxcsr);
    it = s.by_reg.emplace(&reg, std::move(naming)).first;
  }
  return it->second;
}

void keep_registered_naming(const plugin::detail::Registration& reg, const plugin::PluginMeta& meta,
                            bool policy_interface) noexcept {
  try {
    NamingStore& s = naming_store();
    const std::lock_guard<std::mutex> lock(s.mutex);
    s.by_reg.try_emplace(&reg, RegisteredNaming{std::string(meta.short_name), meta.layers, policy_interface});
  } catch (...) {
    // nothing kept: the first lookup reads the naming
  }
}

core::config::RegistrationTable named_table(core::config::RegistrationTable table) noexcept { return table; }

}  // namespace sim::app
