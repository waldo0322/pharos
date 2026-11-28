// SPDX-License-Identifier: MIT
// src/plugins/wedd/wedd.hpp (sim_plugins: sim_plugin_wedd). ALG-WEDD-v1 weighted earliest due date key (CH09 9.3):
// L2 only, l2_mode KEY; the dispatch key of a job is EQ-09-006 with the sign-aware weighting EQ-09-008 chosen by
// alg.wedd.negative, the host appends (d, r, JobId) (CH08 EQ-08-013). No state besides the parameter.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include <pharos/plugin_api.hpp>

namespace sim::plugins::wedd {

// alg.wedd.negative (9.3.6): SIGN-AWARE is the default; the value PLAIN is experimental (registry class
// EXPERIMENTAL, exploratory reason EXPERIMENTAL_VARIANT, CH10 10.1.6).
enum class Negative : std::uint8_t { SIGN_AWARE = 0, PLAIN = 1 };

class WeddPlugin final : public plugin::IPlugin, public plugin::IDispatchPolicy {
 public:
  // CH08 8.6.5: the lowest version with every hook used (key).
  static constexpr plugin::ApiVersion kApiRequired{1, 0};
  // CH09 9.1.3: ALG-WEDD-v1 uses no host-checked action.
  static plugin::MayChangeMask requires_may_change_of(const plugin::ParamSet& /*params*/) { return 0; }

  // EQ-09-006 with EQ-09-008: x = d_J - t in int64 us, converted once, then one division by w(J) (x >= 0 or PLAIN)
  // or one multiplication by w(J) (x < 0, SIGN-AWARE) (9.3.2). Unit: us.
  [[nodiscard]] static double kappa(Time deadline_us, double weight, Time now, Negative mode) noexcept;

  WeddPlugin();
  const plugin::PluginMeta& meta() const override { return meta_; }
  void init(plugin::InitContext& ctx, const plugin::ParamSet& params) override;
  plugin::IDispatchPolicy* l2() override { return this; }

  plugin::DispatchKey key(const plugin::ReadContext& ctx, const plugin::JobView& job, Time now) const override;

  [[nodiscard]] Negative negative() const noexcept { return negative_; }   // the run value after init

 private:
  std::string variant_;
  Negative negative_ = Negative::SIGN_AWARE;   // registry default
  plugin::PluginMeta meta_;
};

std::unique_ptr<WeddPlugin> make();

}  // namespace sim::plugins::wedd
