// SPDX-License-Identifier: MIT
// src/plugins/_template/template.cpp -- extension policy template (CH02 2.7a.5)
// Implement the selected hooks below and describe their rule in this folder's README.md.
// src/plugins/ext_classfp/ contains a complete L2 example.
// Determinism contract (CH02 2.7.3): no global mutable state, threads, clocks, file or network I/O, environment
// reads, <random> or std::rand; random numbers only from ctx.rng(index), with uses_rng = true in the metadata.
#include <cstdint>
#include <memory>
#include <string>

#include "pharos/plugin_api.hpp"

namespace ext_template {

using sim::EndReason;
using sim::TrackId;
// @begin L1 L3
using sim::LookOutcome;
using sim::TrackView;
// @end
using sim::plugin::ApiVersion;
// @begin L2
using sim::Time;
using sim::plugin::DispatchKey;
using sim::plugin::IDispatchPolicy;
using sim::plugin::L2Context;
using sim::plugin::L2Mode;
using sim::plugin::ReadContext;
// @end
using sim::plugin::FinalizeContext;
using sim::plugin::InitContext;
using sim::plugin::IPlugin;
// @begin L1
using sim::plugin::IRevisitPolicy;
using sim::plugin::L1Context;
// @end
// @begin L3
using sim::plugin::IAdmissionPolicy;
using sim::plugin::L3Context;
// @end
using sim::plugin::JobView;
using sim::plugin::Layer;
using sim::plugin::LayerMask;
using sim::plugin::MayChangeMask;
using sim::plugin::ParamSet;
using sim::plugin::PluginMeta;

class TemplatePolicy final : public IPlugin, public IRevisitPolicy, public IDispatchPolicy, public IAdmissionPolicy {
 public:
  // The lowest plugin API version that has every hook and action the policy uses (CH08 8.6.5).
  static constexpr ApiVersion kApiRequired{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};

  // Return the K, SHED and REJECT bits needed for these parameters (CH08 8.6.3). Keep this function pure.
  // Before init, meta().requires_may_change must match the result for registry defaults. The host checks this at startup.
  // For the run's settings the host checks the result against radar_control.policy_may_change before the run
  // and against meta().requires_may_change after init.
  static MayChangeMask requires_may_change_of(const ParamSet&) { return 0; }

  const PluginMeta& meta() const override { return meta_; }

  void init(InitContext& ctx, const ParamSet&) override {
    variant_ = std::string(ctx.alg_variant());  // the view is valid only during init: keep a copy
    meta_.variant = variant_;                    // (init) field, copied by the host after init (CH08 8.6.5)
    // Read the parameters alg.<s>.<key> of the registry entry here and copy them into members (CH02 2.7.2).
  }

// @begin L1
  IRevisitPolicy* l1() override { return this; }
  // Request the first look in on_track_confirmed and the next in on_look_complete (CH08 8.6a.1).
  // Use on_job_discarded to replace an unstarted tracking job that expires while the track is visible.
  // A latest_start_us limit can expire a job.
  void on_track_confirmed(L1Context&, const TrackView&) override {}
  void on_look_complete(L1Context&, const LookOutcome&, const JobView&) override {}
  void on_job_discarded(L1Context&, const JobView&) override {}
  void on_track_deleted(L1Context&, TrackId, EndReason) override {}
  void on_timer(L1Context&, std::uint64_t) override {}
// @end
// @begin dispatch
  IDispatchPolicy* l2() override { return this; }
  // L2 dispatch, KEY mode (CH08 8.4, EQ-08-013): smaller key first; the host appends (d, r, JobId). The same key for
  // every job gives the host NP-EDF order. For SELECT mode override select_next instead and set l2_mode to SELECT.
  DispatchKey key(const ReadContext&, const JobView&, Time) const override { return DispatchKey{0.0, 0.0}; }
  void on_beam_idle(L2Context&, Time) override {}
  void on_frame(L2Context&, std::uint64_t) override {}
  void on_timer(L2Context&, std::uint64_t) override {}
  void on_track_deleted(L2Context&, TrackId, EndReason) override {}
// @end
// @begin L3
  IAdmissionPolicy* l3() override { return this; }
  // Reject a track only in its on_track_confirmed callback (CH08 8.6a.1).
  // Declare SHED in requires_may_change_of for drops and REJECT for rejections.
  void on_track_confirmed(L3Context&, const TrackView&) override {}
  void on_look_complete(L3Context&, const LookOutcome&, const JobView&) override {}
  void on_frame(L3Context&, std::uint64_t) override {}
  void on_timer(L3Context&, std::uint64_t) override {}
  void on_track_deleted(L3Context&, TrackId, EndReason) override {}
// @end

  void finalize(FinalizeContext&) override {}

 private:
  std::string variant_;
  PluginMeta meta_{
      .alg_id = "ALG-EXT-TEMPLATE-v1",
      .variant = "STANDARD",  // registry default variant until init() (CH08 8.6.5)
      .short_name = "TEMPLATE",
      .layers = static_cast<LayerMask>(Layer::L1) | static_cast<LayerMask>(Layer::L2) | static_cast<LayerMask>(Layer::L3),
      .api_required = kApiRequired,
// @begin L2
      .l2_mode = L2Mode::KEY,
// @end
      .requires_may_change = 0,
      .decision_kinds = {},  // Each decision kind declares its name and worst-case execution time in microseconds (CH08 8.13).
      .counters = {},        // CounterDecl{name, integer} per counter
      .params = {},          // copies of the registry parameters in canonical notation, key byte order (CH08 8.6.4)
      .citations = {},       // bibliography keys of the registry entry's citations
      .uses_rng = false,
      .reads_class_meta = false,
      .admission_release_rule = "",  // L3 admission test only: printable ASCII, at most 200 bytes (CH08 8.15.4)
  };
};

std::unique_ptr<TemplatePolicy> make() { return std::make_unique<TemplatePolicy>(); }

}  // namespace ext_template

SIM_REGISTER_PLUGIN("ALG-EXT-TEMPLATE-v1", ext_template::make);  // global namespace scope (CH02 2.7a.1)
