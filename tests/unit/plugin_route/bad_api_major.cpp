// SPDX-License-Identifier: MIT
// tests/unit/plugin_route/bad_api_major.cpp: must not compile. The registration macro rejects a required API MAJOR
// other than the host's (CH02 2.7a.1, 2.7a.3; TV-ARC-006 row 4, ALG-WMDD-v1, API 2.0: "Build fails (static_assert,
// API MAJOR)").
#include <memory>

#include <pharos/plugin_api.hpp>

namespace bad_api_major {

class Plugin final : public sim::plugin::IPlugin {
 public:
  static constexpr sim::plugin::ApiVersion kApiRequired{2, 0};
  static sim::plugin::MayChangeMask requires_may_change_of(const sim::plugin::ParamSet&) { return 0; }
  const sim::plugin::PluginMeta& meta() const override { return meta_; }
  void init(sim::plugin::InitContext&, const sim::plugin::ParamSet&) override {}

 private:
  sim::plugin::PluginMeta meta_{};
};

std::unique_ptr<Plugin> make() { return std::make_unique<Plugin>(); }

}  // namespace bad_api_major

SIM_REGISTER_PLUGIN("ALG-WMDD-v1", bad_api_major::make);
