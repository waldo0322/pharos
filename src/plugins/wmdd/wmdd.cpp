// SPDX-License-Identifier: MIT
// src/plugins/wmdd/wmdd.cpp (sim_plugins: sim_plugin_wmdd, SIM_PLUGIN_TU). ALG-WMDD-v1, procedure WKEY of CH09 9.3.5
// with rule = WMDD.
#include "plugins/wmdd/wmdd.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace sim::plugins::wmdd {

namespace {

// CH08 8.6.4 PluginMeta::citations: the bibliography key of each registry citation, registry order, each once.
constexpr std::array<std::string_view, 2> kCitations{{"kanet2004weighted", "jeong2023beam"}};

}  // namespace

double WmddPlugin::kappa(Time exec_us, Time deadline_us, double weight, Time now) noexcept {
  const Time x_us = std::max(exec_us, deadline_us - now);   // exact in int64: both times are in [0, 2^62)
  return static_cast<double>(x_us) / weight;                 // w > 0 (EQ-09-009); x_us >= C_J > 0
}

WmddPlugin::WmddPlugin()
    : meta_{
          .alg_id = "ALG-WMDD-v1",
          .variant = "PERIODIC",   // registry default variant until init (CH08 8.6.5); the only one (9.3.4)
          .short_name = "WMDD",
          .layers = static_cast<plugin::LayerMask>(plugin::Layer::L2),
          .api_required = kApiRequired,
          .l2_mode = plugin::L2Mode::KEY,
          .requires_may_change = 0,
          .decision_kinds = {},   // the key is no decision kind (CH09 9.1.6)
          .counters = {},
          .params = {},           // no parameters (9.3.6)
          .citations = kCitations,
          .uses_rng = false,
          .reads_class_meta = false,   // the weight comes from JobView.weight only (CH09 9.1.3)
          .admission_release_rule = "",
      } {}

void WmddPlugin::init(plugin::InitContext& ctx, const plugin::ParamSet& /*params*/) {
  variant_ = std::string(ctx.alg_variant());   // valid only during init: keep a copy
  meta_.variant = variant_;
}

plugin::DispatchKey WmddPlugin::key(const plugin::ReadContext& /*ctx*/, const plugin::JobView& job, Time now) const {
  return plugin::DispatchKey{kappa(job.exec_us, job.deadline_us, job.weight, now), 0.0};   // host appends (d, r, JobId)
}

std::unique_ptr<WmddPlugin> make() { return std::make_unique<WmddPlugin>(); }

}  // namespace sim::plugins::wmdd

SIM_REGISTER_PLUGIN("ALG-WMDD-v1", sim::plugins::wmdd::make);   // global namespace scope (CH02 2.7a.1)
