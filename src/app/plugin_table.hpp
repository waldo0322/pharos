// SPDX-License-Identifier: MIT
// src/app/plugin_table.hpp (sim_app). The plug-in registration table of this build (CH02 2.7a.1): one entry per
// sim_add_plugin call of the build (cmake/SimPlugins.cmake), in ALG ID byte order. The definition is the generated
// file generated/plugin_table.cpp of the build folder (cmake/gen_plugin_table.cmake).
// The function is in sim::app with the span type of the configuration resolver (core::config::RegistrationTable), where
// CH02 2.7a.1 writes sim::plugin::detail::registration_table() with the same span type.
// The naming metadata that a run reads before it has plug-in objects of its own is in plugin_naming.cpp.
#pragma once

#include <optional>
#include <string>

#include <pharos/plugin_api.hpp>

#include "core/config/plugin_views.hpp"
#include "control/policy_name.hpp"

namespace sim::app {

// Human-readable identities only. The recorder keeps the plug-in metadata verbatim.
inline std::string display_component_name(std::string_view id, std::string_view registered_name) {
  if (id == "ALG-EDF-v1") return "Static";
  if (id == "ALG-DM-v1") return "DM";
  return std::string(registered_name);
}
inline constexpr auto static_revisit_tip =
    "Static revisit table: revisit period and dwell count from a fixed range table (ALG-EDF-v1)";

inline std::string display_policy_name(std::array<control::PolicyOwnerName, 3> owners) {
  for (auto& owner : owners) owner.short_name = display_component_name(owner.alg_id, owner.short_name);
  return control::compose_policy_name(owners);
}

// The table; valid for the life of the process. Constructs no plug-in object.
[[nodiscard]] core::config::RegistrationTable registration_table() noexcept;

// The naming fields of a registered plug-in that are fixed at construction (CH08 8.6.5: short_name and layers; CH02
// 2.7a.2 reads them without init): what run.policy_name of CH08 8.6.2 needs at stage S2, before the plug-in host of
// the run constructs its objects (CH12 12.7.5: set before stage S3, kept by a run that S3 rejects).
struct RegisteredNaming {
  std::string short_name;
  plugin::LayerMask layers = 0;
  bool policy_interface = false;
};

// The naming of a registration, kept once per process for every later run. The startup self-check (CH02 2.7a.2,
// cli::self_check) keeps it from the object it constructs for each registration (keep_registered_naming); a
// registration that no self-check has seen (a test table) is read at its first lookup, from one object constructed
// without init. nullopt when that factory gives no object or throws. Thread-safe.
[[nodiscard]] std::optional<RegisteredNaming> registered_naming(const plugin::detail::Registration& reg);

// Keeps the naming of reg from meta, the metadata of an object that its factory made, unless a naming of reg is kept
// already. The startup self-check calls it, so that no run constructs a further object for the naming. When the store
// cannot grow, nothing is kept and the first lookup reads the naming instead.
void keep_registered_naming(const plugin::detail::Registration& reg, const plugin::PluginMeta& meta,
                            bool policy_interface) noexcept;

// The table itself; the generated registration_table() returns its table through this function (CH02 2.7a.1).
[[nodiscard]] core::config::RegistrationTable named_table(core::config::RegistrationTable table) noexcept;

}  // namespace sim::app
