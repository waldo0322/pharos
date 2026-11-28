// SPDX-License-Identifier: MIT
// src/plugins/wmdd/wmdd.hpp (sim_plugins: sim_plugin_wmdd). ALG-WMDD-v1 weighted modified due date key (CH09 9.3):
// L2 only, l2_mode KEY; the dispatch key of a job is EQ-09-005, the host appends (d, r, JobId) (CH08 EQ-08-013).
// Stateless and without parameters (9.3.6).
#pragma once

#include <memory>
#include <string>

#include <pharos/plugin_api.hpp>

namespace sim::plugins::wmdd {

class WmddPlugin final : public plugin::IPlugin, public plugin::IDispatchPolicy {
 public:
  // CH08 8.6.5: the lowest version with every hook used (key).
  static constexpr plugin::ApiVersion kApiRequired{1, 0};
  // CH09 9.1.3: ALG-WMDD-v1 uses no host-checked action.
  static plugin::MayChangeMask requires_may_change_of(const plugin::ParamSet& /*params*/) { return 0; }

  // EQ-09-005: max(C_J, d_J - t) in int64 us, converted once, divided once by w(J) (9.3.2). Unit: us.
  [[nodiscard]] static double kappa(Time exec_us, Time deadline_us, double weight, Time now) noexcept;

  WmddPlugin();
  const plugin::PluginMeta& meta() const override { return meta_; }
  void init(plugin::InitContext& ctx, const plugin::ParamSet& params) override;
  plugin::IDispatchPolicy* l2() override { return this; }

  plugin::DispatchKey key(const plugin::ReadContext& ctx, const plugin::JobView& job, Time now) const override;

 private:
  std::string variant_;
  plugin::PluginMeta meta_;
};

std::unique_ptr<WmddPlugin> make();

}  // namespace sim::plugins::wmdd
