// SPDX-License-Identifier: MIT
// src/plugins/ext_classfp/ext_classfp.cpp -- example L2 policy that dispatches by class weight
// Fixed priority by class weight: among the eligible jobs the host starts the one with the largest
// JobView::weight; jobs of equal weight keep the host tie rule (d, r, JobId), that is NP-EDF order.
#include <memory>
#include <string>
#include <string_view>
#include "pharos/plugin_api.hpp"

namespace ext_classfp {

using sim::Time;
using sim::plugin::ApiVersion;
using sim::plugin::DispatchKey;
using sim::plugin::IDispatchPolicy;
using sim::plugin::InitContext;
using sim::plugin::IPlugin;
using sim::plugin::JobView;
using sim::plugin::L2Mode;
using sim::plugin::Layer;
using sim::plugin::LayerMask;
using sim::plugin::MayChangeMask;
using sim::plugin::ParamSet;
using sim::plugin::PluginMeta;
using sim::plugin::ReadContext;

class ClassFixedPriority final : public IPlugin, public IDispatchPolicy {
 public:
  static constexpr ApiVersion kApiRequired{1, 0};  // key() exists since API 1.0 (CH08 8.6.5)

  // Pure function of the resolved parameters (CH08 8.6.3):
  // the plugin needs no K, SHED or REJECT permission.
  static MayChangeMask requires_may_change_of(const ParamSet&) { return 0; }

  const PluginMeta& meta() const override { return meta_; }

  void init(InitContext& ctx, const ParamSet&) override {
    variant_ = std::string(ctx.alg_variant());  // the view is valid only during init: keep a copy
    meta_.variant = variant_;                    // (init) field, copied by the host after init (CH08 8.6.5)
  }

// @begin dispatch
  IDispatchPolicy* l2() override { return this; }

  // Smaller key first (CH08 EQ-08-013). The host appends (d, r, JobId) to (k0, k1).
  DispatchKey key(const ReadContext&, const JobView& job, Time) const override {
    return DispatchKey{-job.weight, 0.0};  // weight in (0, 100]: higher class weight first
  }
// @end

 private:
  std::string variant_;
  PluginMeta meta_{
      .alg_id = "ALG-EXT-CLASSFP-v1",
      .variant = "STANDARD",  // registry default variant until init() (CH08 8.6.5)
      .short_name = "CLASSFP",
      .layers = static_cast<LayerMask>(Layer::L2),
      .api_required = kApiRequired,
      .l2_mode = L2Mode::KEY,
      .requires_may_change = 0,
      .decision_kinds = {},  // no decision kinds: nothing to report to MDL-RRM-DECOVH-v1
      .counters = {},
      .params = {},          // no alg.ext_classfp.* keys
      .citations = {},
      .uses_rng = false,
      .reads_class_meta = false,  // reads JobView::weight only, as the weighted keys of CH09 9.3
      .admission_release_rule = "",
  };
};

std::unique_ptr<ClassFixedPriority> make() { return std::make_unique<ClassFixedPriority>(); }

}  // namespace ext_classfp

SIM_REGISTER_PLUGIN("ALG-EXT-CLASSFP-v1", ext_classfp::make);  // global namespace scope (CH02 2.7a.1)
