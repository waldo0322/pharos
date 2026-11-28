// SPDX-License-Identifier: MIT
// src/plugins/wedd/wedd.cpp (sim_plugins: sim_plugin_wedd, SIM_PLUGIN_TU). ALG-WEDD-v1, procedure WKEY of CH09 9.3.5
// with rule = WEDD and mode = alg.wedd.negative.
#include "plugins/wedd/wedd.hpp"

#include <array>
#include <string_view>

namespace sim::plugins::wedd {

namespace {

using plugin::ParamDecl;
using plugin::ParamScope;

// CH08 8.6.4 ParamDecl canonical strings of the CH09 9.3.6 row (registry/alg.toml, alg.wedd.negative).
constexpr std::array<ParamDecl, 1> kParams{{
    {"negative", "enum{SIGN-AWARE, PLAIN}", "", "\"SIGN-AWARE\"", "", ParamScope::PLUGIN},
}};

// CH08 8.6.4 PluginMeta::citations: the bibliography key of each registry citation, registry order, each once.
constexpr std::array<std::string_view, 1> kCitations{{"kanet2004weighted"}};

}  // namespace

double WeddPlugin::kappa(Time deadline_us, double weight, Time now, Negative mode) noexcept {
  const Time x_us = deadline_us - now;   // exact in int64: both times are in [0, 2^62)
  const double x = static_cast<double>(x_us);
  if (mode == Negative::PLAIN || x_us >= 0) return x / weight;   // w > 0 (EQ-09-009)
  return x * weight;                                              // SIGN-AWARE, deadline passed
}

WeddPlugin::WeddPlugin()
    : meta_{
          .alg_id = "ALG-WEDD-v1",
          .variant = "PERIODIC",   // registry default variant until init (CH08 8.6.5); the only one (9.3.4)
          .short_name = "WEDD",
          .layers = static_cast<plugin::LayerMask>(plugin::Layer::L2),
          .api_required = kApiRequired,
          .l2_mode = plugin::L2Mode::KEY,
          .requires_may_change = 0,
          .decision_kinds = {},   // the key is no decision kind (CH09 9.1.6)
          .counters = {},
          .params = kParams,
          .citations = kCitations,
          .uses_rng = false,
          .reads_class_meta = false,   // the weight comes from JobView.weight only (CH09 9.1.3)
          .admission_release_rule = "",
      } {}

void WeddPlugin::init(plugin::InitContext& ctx, const plugin::ParamSet& params) {
  variant_ = std::string(ctx.alg_variant());   // valid only during init: keep a copy
  meta_.variant = variant_;
  // Stage S2 fills the registry default, so the key is present in a run; S1 has checked the enumeration.
  negative_ = params.has("negative") && params.get_string("negative") == "PLAIN" ? Negative::PLAIN
                                                                                   : Negative::SIGN_AWARE;
}

plugin::DispatchKey WeddPlugin::key(const plugin::ReadContext& /*ctx*/, const plugin::JobView& job, Time now) const {
  return plugin::DispatchKey{kappa(job.deadline_us, job.weight, now, negative_), 0.0};   // host appends (d, r, JobId)
}

std::unique_ptr<WeddPlugin> make() { return std::make_unique<WeddPlugin>(); }

}  // namespace sim::plugins::wedd

SIM_REGISTER_PLUGIN("ALG-WEDD-v1", sim::plugins::wedd::make);   // global namespace scope (CH02 2.7a.1)
