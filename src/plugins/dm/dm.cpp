// SPDX-License-Identifier: MIT
// src/plugins/dm/dm.cpp (sim_plugins: sim_plugin_dm, SIM_PLUGIN_TU). ALG-DM-v1, procedure of CH09 9.3a.4.
#include "plugins/dm/dm.hpp"

#include <array>
#include <string_view>

namespace sim::plugins::dm {

namespace {

// CH08 8.6.4 PluginMeta::citations: the bibliography key of each registry citation, registry order, each once.
constexpr std::array<std::string_view, 1> kCitations{{"leung1982complexity"}};

}  // namespace

double DmPlugin::kappa(Time deadline_us, Time release_req_us) noexcept {
  // The requested release, not the clamped one: a clamp delays the release only and must not raise the priority
  // (9.3a.1, ADR-9021). D_J >= 0 by CH08 J4 and the host release rules.
  return static_cast<double>(deadline_us - release_req_us);
}

DmPlugin::DmPlugin()
    : meta_{
          .alg_id = "ALG-DM-v1",
          .variant = "INVERSE-DEADLINE",   // registry default variant until init (CH08 8.6.5); the only one
          .short_name = "DM",
          .layers = static_cast<plugin::LayerMask>(plugin::Layer::L2),
          .api_required = kApiRequired,
          .l2_mode = plugin::L2Mode::KEY,
          .requires_may_change = 0,
          .decision_kinds = {},   // the key is no decision kind (CH09 9.1.6)
          .counters = {},
          .params = {},           // no parameters; no key in alg.dm.* (9.3a.4)
          .citations = kCitations,
          .uses_rng = false,
          .reads_class_meta = false,
          .admission_release_rule = "",
      } {}

void DmPlugin::init(plugin::InitContext& ctx, const plugin::ParamSet& /*params*/) {
  variant_ = std::string(ctx.alg_variant());   // valid only during init: keep a copy
  meta_.variant = variant_;
}

plugin::DispatchKey DmPlugin::key(const plugin::ReadContext& /*ctx*/, const plugin::JobView& job, Time /*now*/) const {
  return plugin::DispatchKey{kappa(job.deadline_us, job.release_req_us), 0.0};   // host appends (d, r, JobId)
}

std::unique_ptr<DmPlugin> make() { return std::make_unique<DmPlugin>(); }

}  // namespace sim::plugins::dm

SIM_REGISTER_PLUGIN("ALG-DM-v1", sim::plugins::dm::make);   // global namespace scope (CH02 2.7a.1)
