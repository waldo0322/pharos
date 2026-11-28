// SPDX-License-Identifier: MIT
// src/app/shared_data.hpp (sim_app). SharedData of CH02 2.4.5: what a run reads and never changes, built before the
// run (process scope) or before the campaign's workers start (campaign scope, CH02 2.4.6 lifetime table).
//
// Process scope: the embedded registry and configuration schema, the plug-in registration table, the deployment
// root of the preset search (CH10 10.1.2) and the constants of the executable that the manifest records.
// Campaign scope: the resolved configuration of the worker's cell with its S0 - S2 messages (CH03 Algorithm 3.9), so
// that a worker does not resolve again.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

#include <pharos/plugin_api.hpp>

#include "core/config/messages.hpp"
#include "core/config/plugin_views.hpp"
#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "world/scenario/env.hpp"

namespace sim::app {

class SharedData {
 public:
  // One campaign cell after stages S0 - S2: C and the messages in the order of CH10 10.5.1, and the static-period
  // tables of campaign.base for the load estimate of stage S3 (CH10 10.5.4: world::scenario::base_edf_tables of the
  // base; empty when the base declares none, and then no load is estimated).
  struct CellConfig {
    core::config::ResolvedConfig config;
    core::config::ValidationLog log;
    world::scenario::EdfTables base_edf;
  };

  // schema, registry and the registration table outlive this object and every run.
  SharedData(const core::config::Schema& schema, const core::registry::Registry& registry,
             core::config::RegistrationTable plugins, std::filesystem::path deploy_root, std::string spec_version)
      : schema_(schema),
        registry_(registry),
        plugins_(plugins),
        deploy_root_(std::move(deploy_root)),
        spec_version_(std::move(spec_version)) {}

  [[nodiscard]] const core::config::Schema& schema() const noexcept { return schema_; }
  [[nodiscard]] const core::registry::Registry& registry() const noexcept { return registry_; }
  [[nodiscard]] core::config::RegistrationTable plugins() const noexcept { return plugins_; }
  [[nodiscard]] const std::filesystem::path& deploy_root() const noexcept { return deploy_root_; }
  [[nodiscard]] const std::string& spec_version() const noexcept { return spec_version_; }   // tool.spec_version

  // The registration of an ALG ID in the build's table; nullptr if it is not registered.
  [[nodiscard]] const plugin::detail::Registration* find_plugin(std::string_view alg_id) const noexcept {
    for (const plugin::detail::Registration* r : plugins_)
      if (r != nullptr && r->alg_id == alg_id) return r;
    return nullptr;
  }

  // Campaign scope. Null for a single run (stages S0 - S2 run inside run_one).
  const CellConfig* cell = nullptr;
  // Constants of the executable (CH02 Algorithm 2.4): the return value of _set_FMA3_enable(0) saved by the entry
  // point and the SHA-256 of the executable file (manifest env.fma3_enable_ret, build.exe_sha256).
  int fma3_enable_ret = 0;
  std::string exe_sha256;

 private:
  const core::config::Schema& schema_;
  const core::registry::Registry& registry_;
  core::config::RegistrationTable plugins_;
  std::filesystem::path deploy_root_;
  std::string spec_version_;
};

}  // namespace sim::app
