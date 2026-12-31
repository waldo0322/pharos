// SPDX-License-Identifier: MIT
// src/control/plugin_host/contexts.hpp (sim_control, internal). The host implementations of ReadContext and the layer
// contexts of CH08 8.6.4 (CH02 2.7.1 contexts.cpp). A context object lives for one plugin call; it knows the calling
// plugin and its layer, so reads are filtered by what that layer may see (8.6.4) and actions are checked by the host.
#pragma once

#include <pharos/plugin_api.hpp>

#include "control/plugin_host/host.hpp"

namespace sim::control::plugin_host {

template <class Base>
class ReadCtx : public Base {
 public:
  ReadCtx(PluginHost& host, std::size_t plugin, plugin::Layer layer) : h_(host), plugin_(plugin), layer_(layer) {}

  Time now() const override { return h_.now(); }
  const plugin::RadarView& radar() const override { return h_.radar(); }
  const plugin::TimelineView& timeline() const override { return h_.timeline(); }
  const TrackView* track(TrackId id) const override { return h_.read_track(layer_, id); }
  std::span<const TrackId> visible_tracks() const override { return h_.read_visible(layer_); }
  std::optional<plugin::JobView> pending_job(TrackId id) const override { return h_.read_pending(layer_, id); }
  std::optional<plugin::JobView> job(JobId id) const override { return h_.read_job(id); }
  PredictResult predict_state(TrackId id, Time t) const override { return h_.read_predict(layer_, id, t); }
  PosCovResult predict_pos_cov(TrackId id, Time t) const override { return h_.read_pos_cov(layer_, id, t); }
  Vec<3> accel_estimate(TrackId id, Time t) const override { return h_.read_accel(layer_, id, t); }
  SnrPlan expected_snr_db(TrackId id, std::int8_t wf, std::int8_t k, Time t) const override {
    return h_.read_snr(layer_, id, wf, k, t);
  }
  double plan_pd(TrackId id, std::int8_t wf, std::int8_t k, Time t, std::uint8_t basis) const override {
    return h_.read_plan_pd(layer_, id, wf, k, t, basis);
  }
  plugin::RngStream rng(std::uint64_t index) const override { return h_.make_rng(plugin_, index); }
  plugin::OracleResult oracle_accel(TrackId id, Time t) const override { return h_.read_oracle(layer_, id, t); }

 protected:
  PluginHost& h_;
  std::size_t plugin_;
  plugin::Layer layer_;
};

class L1Ctx final : public ReadCtx<plugin::L1Context> {
 public:
  using ReadCtx::ReadCtx;
  plugin::RequestResult request_look(const plugin::LookRequest& r) override { return h_.act_request_look(r); }
  plugin::ApiStatus update_pending(TrackId id, const plugin::PendingUpdate& u) override {
    return h_.act_update_pending(id, u);
  }
  plugin::LookPreview preview(const plugin::LookRequest& r) const override { return h_.read_preview(r); }
  plugin::LookPreview preview_update(JobId id, const plugin::PendingUpdate& u) const override {
    return h_.read_preview_update(id, u);
  }
  plugin::ApiStatus cancel_pending(TrackId id) override { return h_.act_cancel_pending(id); }
  plugin::ApiStatus set_timer(Time delay_us, std::uint64_t tag) override {
    return h_.act_set_timer(plugin::Layer::L1, delay_us, tag, false);
  }
  plugin::ApiStatus report_decision(plugin::DecisionKindId k) override { return h_.act_report_decision(k); }
  plugin::ApiStatus count(plugin::CounterId c, double v) override { return h_.act_count(c, v); }
};

class L2Ctx final : public ReadCtx<plugin::L2Context> {
 public:
  using ReadCtx::ReadCtx;
  plugin::ApiStatus submit_plan(std::span<const plugin::PlanEntry> e) override { return h_.act_submit_plan(e); }
  plugin::ApiStatus set_timer(Time delay_us, std::uint64_t tag) override {
    return h_.act_set_timer(plugin::Layer::L2, delay_us, tag, false);
  }
  plugin::ApiStatus report_decision(plugin::DecisionKindId k) override { return h_.act_report_decision(k); }
  plugin::ApiStatus count(plugin::CounterId c, double v) override { return h_.act_count(c, v); }
};

class L2SelCtx final : public ReadCtx<plugin::L2SelectContext> {
 public:
  using ReadCtx::ReadCtx;
  plugin::ApiStatus count(plugin::CounterId c, double v) override { return h_.act_count(c, v); }
};

class L2KeyCtx final : public ReadCtx<plugin::ReadContext> {   // argument of the const L2 key()
 public:
  using ReadCtx::ReadCtx;
};

class L3Ctx final : public ReadCtx<plugin::L3Context> {
 public:
  using ReadCtx::ReadCtx;
  plugin::ApiStatus reject(TrackId id) override { return h_.act_reject(id); }
  plugin::ApiStatus drop(TrackId id) override { return h_.act_drop(id); }
  plugin::ApiStatus set_timer(Time delay_us, std::uint64_t tag) override {
    return h_.act_set_timer(plugin::Layer::L3, delay_us, tag, false);
  }
  plugin::ApiStatus report_decision(plugin::DecisionKindId k) override { return h_.act_report_decision(k); }
  plugin::ApiStatus count(plugin::CounterId c, double v) override { return h_.act_count(c, v); }
};

// The one context of the policy interface (IPolicy): the actions of every role, checked against the roles the plug-in
// owns (actions.cpp). Reads are those of L3 when the plug-in owns L3 (it also sees the track being confirmed and the
// tracks whose admission it deferred), else those of L1.
class PolicyCtx final : public ReadCtx<plugin::PolicyContext> {
 public:
  using ReadCtx::ReadCtx;
  plugin::LayerMask roles() const override { return h_.roles_of(plugin_); }
  plugin::AdmissionState admission_state(TrackId id) const override { return h_.read_admission(layer_, id); }
  plugin::RequestResult request_look(const plugin::LookRequest& r) override { return h_.pol_request_look(r); }
  plugin::ApiStatus update_pending(TrackId id, const plugin::PendingUpdate& u) override {
    return h_.pol_update_pending(id, u);
  }
  plugin::LookPreview preview(const plugin::LookRequest& r) const override { return h_.pol_preview(r); }
  plugin::LookPreview preview_update(JobId id, const plugin::PendingUpdate& u) const override {
    return h_.pol_preview_update(id, u);
  }
  plugin::ApiStatus cancel_pending(TrackId id) override { return h_.pol_cancel_pending(id); }
  plugin::ApiStatus submit_plan(std::span<const plugin::PlanEntry> e) override { return h_.pol_submit_plan(e); }
  plugin::ApiStatus defer_admission(TrackId id) override { return h_.pol_defer(id); }
  plugin::ApiStatus admit(TrackId id) override { return h_.pol_admit(id); }
  plugin::ApiStatus reject(TrackId id) override { return h_.pol_reject(id); }
  plugin::ApiStatus drop(TrackId id) override { return h_.pol_drop(id); }
  plugin::ApiStatus set_timer(Time delay_us, std::uint64_t tag) override { return h_.pol_set_timer(delay_us, tag); }
  plugin::ApiStatus report_decision(plugin::DecisionKindId k) override { return h_.act_report_decision(k); }
  plugin::ApiStatus count(plugin::CounterId c, double v) override { return h_.act_count(c, v); }
};

// Initialization and finalization use L1 visibility for reads (CH08 8.6.4).
class InitCtx final : public ReadCtx<plugin::InitContext> {
 public:
  InitCtx(PluginHost& host, std::size_t plugin, std::string_view variant)
      : ReadCtx(host, plugin, plugin::Layer::L1), variant_(variant) {}
  plugin::ApiStatus set_timer(plugin::Layer layer, Time delay_us, std::uint64_t tag) override {
    return h_.act_set_timer(layer, delay_us, tag, true);
  }
  std::string_view alg_variant() const override { return variant_; }

 private:
  std::string_view variant_;
};

class FinCtx final : public ReadCtx<plugin::FinalizeContext> {
 public:
  FinCtx(PluginHost& host, std::size_t plugin) : ReadCtx(host, plugin, plugin::Layer::L1) {}
  plugin::ApiStatus count(plugin::CounterId c, double v) override { return h_.act_count(c, v); }
};

}  // namespace sim::control::plugin_host
