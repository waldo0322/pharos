// SPDX-License-Identifier: MIT
// src/app/bindings/model_bindings.hpp (sim_app). The code binding table of CH02 2.8.3: (item ID, variant) -> the
// function that sets the options this variant selects, in every unit configuration that reads them. One row for
// every implemented variant of every model item and of every infrastructure item with more than one variant;
// algorithm items are made by the plug-in registration table instead.
#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/registry/registry.hpp"

namespace sim::app {

struct UnitConfigs;

struct ModelBinding {
  std::string_view id;
  std::string_view variant;
  void (*apply)(UnitConfigs&);   // never null; a variant that selects no option has an empty function
};

// The table, strictly increasing in (id, variant) byte order.
[[nodiscard]] std::span<const ModelBinding> model_bindings() noexcept;
[[nodiscard]] const ModelBinding* find_model_binding(std::string_view id, std::string_view variant) noexcept;

// The startup self-check of CH02 2.8.3 against a registry: empty when the table and the registry's implemented
// variants correspond one to one, else one English line per violation.
[[nodiscard]] std::vector<std::string> check_model_bindings(const core::registry::Registry& reg);

}  // namespace sim::app
