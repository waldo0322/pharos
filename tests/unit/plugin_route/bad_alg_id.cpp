// SPDX-License-Identifier: MIT
// tests/unit/plugin_route/bad_alg_id.cpp: must not compile. The registration macro rejects an ALG ID with a lower-case
// name part (CH02 2.7a.1 valid_alg_id; TV-ARC-006 row 7, ALG-edf-v1, API 1.0: "Build fails (ALG ID syntax)").
#include <memory>

#include <pharos/plugin_api.hpp>

namespace bad_alg_id {

class Plugin final : public sim::plugin::IPlugin {
 public:
  static constexpr sim::plugin::ApiVersion kApiRequired{1, 0};
  static sim::plugin::MayChangeMask requires_may_change_of(const sim::plugin::ParamSet&) { return 0; }
  const sim::plugin::PluginMeta& meta() const override { return meta_; }
  void init(sim::plugin::InitContext&, const sim::plugin::ParamSet&) override {}

 private:
  sim::plugin::PluginMeta meta_{};
};

std::unique_ptr<Plugin> make() { return std::make_unique<Plugin>(); }

}  // namespace bad_alg_id

SIM_REGISTER_PLUGIN("ALG-edf-v1", bad_alg_id::make);
