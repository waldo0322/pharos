// SPDX-License-Identifier: MIT
#include <algorithm>
#include <map>
#include <memory>
#include <string>

#include <pharos/plugin_api.hpp>

namespace demo_l1 {
namespace pl = sim::plugin;

class TwoRate final : public pl::IPlugin, public pl::IRevisitPolicy {
 public:
  static constexpr pl::ApiVersion kApiRequired{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};
  static pl::MayChangeMask requires_may_change_of(const pl::ParamSet&) { return 0; }

  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext& ctx, const pl::ParamSet&) override {
    variant_ = ctx.alg_variant();
    meta_.variant = variant_;
  }
  pl::IRevisitPolicy* l1() override { return this; }

  void on_track_confirmed(pl::L1Context& ctx, const sim::TrackView& track) override {
    period_[track.id] = kSlowUs;
    request(ctx, track.id, kSlowUs);
  }

  void on_look_complete(pl::L1Context& ctx, const sim::LookOutcome& look, const pl::JobView&) override {
    if (look.deleted) return;
    auto it = period_.find(look.track_id);
    if (it == period_.end()) return;
    it->second = look.detected ? kSlowUs : kFastUs;
    request(ctx, look.track_id, it->second);
  }

  void on_job_discarded(pl::L1Context& ctx, const pl::JobView& job) override {
    // The job expires without a look, so the track keeps its period.
    const auto it = period_.find(job.track);
    if (it != period_.end()) request(ctx, job.track, it->second);
  }

  void on_track_deleted(pl::L1Context&, sim::TrackId id, sim::EndReason) override { period_.erase(id); }

 private:
  static constexpr sim::Time kSlowUs = 1'000'000;
  static constexpr sim::Time kFastUs = 250'000;

  static void request(pl::L1Context& ctx, sim::TrackId id, sim::Time period) {
    if (ctx.pending_job(id)) return;  // The host can already have a relook pending.
    pl::LookRequest req;
    req.track = id;
    req.mode = pl::ReleaseMode::PERIODIC;
    req.period_us = std::max(period, ctx.radar().min_revisit_us());
    (void)ctx.request_look(req);  // The host computes release and deadline and uses the declared dwell count.
  }

  std::map<sim::TrackId, sim::Time> period_;
  std::string variant_;
  pl::PluginMeta meta_{.alg_id = "ALG-EXT-DEMO-L1-v1", .variant = "STANDARD", .short_name = "DEMOL1",
                       .layers = static_cast<pl::LayerMask>(pl::Layer::L1), .api_required = kApiRequired,
                       .requires_may_change = 0, .decision_kinds = {}, .counters = {}, .params = {},
                       .citations = {}, .uses_rng = false, .reads_class_meta = false, .admission_release_rule = ""};
};

std::unique_ptr<TwoRate> make() { return std::make_unique<TwoRate>(); }
}  // namespace demo_l1

SIM_REGISTER_PLUGIN("ALG-EXT-DEMO-L1-v1", demo_l1::make);
