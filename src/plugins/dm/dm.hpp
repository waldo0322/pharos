// SPDX-License-Identifier: MIT
// src/plugins/dm/dm.hpp (sim_plugins: sim_plugin_dm). ALG-DM-v1 non-preemptive deadline-monotonic fixed-priority key
// (CH09 9.3a): L2 only, l2_mode KEY; the dispatch key of a job is its relative deadline from the requested release,
// EQ-09-060, the host appends (d, r, JobId) (CH08 EQ-08-013). Stateless and without parameters (9.3a.4).
#pragma once

#include <memory>
#include <string>

#include <pharos/plugin_api.hpp>

namespace sim::plugins::dm {

class DmPlugin final : public plugin::IPlugin, public plugin::IDispatchPolicy {
 public:
  // CH08 8.6.5: the lowest version with every hook used (key).
  static constexpr plugin::ApiVersion kApiRequired{1, 0};
  // CH09 9.1.3: ALG-DM-v1 uses no host-checked action.
  static plugin::MayChangeMask requires_may_change_of(const plugin::ParamSet& /*params*/) { return 0; }

  // EQ-09-060: D_J = d_J - r_req_J in int64 us, converted once (exact for D_J < 2^53 us, 9.3a.2). Independent of t.
  [[nodiscard]] static double kappa(Time deadline_us, Time release_req_us) noexcept;

  DmPlugin();
  const plugin::PluginMeta& meta() const override { return meta_; }
  void init(plugin::InitContext& ctx, const plugin::ParamSet& params) override;
  plugin::IDispatchPolicy* l2() override { return this; }

  plugin::DispatchKey key(const plugin::ReadContext& ctx, const plugin::JobView& job, Time now) const override;

 private:
  std::string variant_;
  plugin::PluginMeta meta_;
};

std::unique_ptr<DmPlugin> make();

}  // namespace sim::plugins::dm
