// SPDX-License-Identifier: MIT
// A test policy that revises all pending deadlines, sheds one admitted track, and resolves one
// deferred offer at each beam end with both kinds of work. The first offer exercises the time limit.
#include <cstddef>
#include <memory>

#include <pharos/plugin_api.hpp>

namespace {
using namespace sim;
namespace pl = sim::plugin;

class PatternPolicy final : public pl::IPlugin, public pl::IPolicy {
 public:
  static constexpr pl::ApiVersion kApiRequired{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};
  static pl::MayChangeMask requires_may_change_of(const pl::ParamSet&) { return permissions; }
  const pl::PluginMeta& meta() const override { return meta_; }
  pl::IPolicy* policy() override { return this; }
  void init(pl::InitContext&, const pl::ParamSet&) override {}

  void on_track_confirmed(pl::PolicyContext& ctx, const TrackView& view) override {
    ++offers_;
    if (offers_ == 1) {
      timeout_track_ = view.id;
      ctx.defer_admission(view.id);
    } else if (offers_ > 3 && offers_ % 3 != 0) {
      // Interleave offers and new admitted jobs, so both actions recur in the short fixture.
      ctx.defer_admission(view.id);
    } else {
      ctx.admit(view.id);
      request(ctx, view.id);
    }
  }

  void on_look_end(pl::PolicyContext& ctx, const pl::JobView& beam, const LookOutcome*) override {
    // Each pending job belongs to an admitted track. Keep the first one as the drop candidate.
    TrackId candidate = 0;
    TrackId offer = 0;
    for (const TrackId id : ctx.visible_tracks()) {
      if (!offer && id != timeout_track_ && ctx.admission_state(id) == pl::AdmissionState::DEFERRED) offer = id;
      if (const auto job = ctx.pending_job(id)) {
        ctx.update_pending(id, {.deadline_us = job->deadline_us + 1});
        if (!candidate) candidate = id;
      }
    }
    if (candidate && offer) {
      ctx.drop(candidate);
      if (reject_next_) {
        ctx.reject(offer);
      } else {
        ctx.admit(offer);
        request(ctx, offer);
      }
      reject_next_ = !reject_next_;
    }
    if (beam.kind == pl::JobKind::TRACK && ctx.admission_state(beam.track) == pl::AdmissionState::ADMITTED)
      request(ctx, beam.track);
  }

 private:
  static void request(pl::PolicyContext& ctx, TrackId id) {
    ctx.request_look({.track = id, .mode = pl::ReleaseMode::EXPLICIT,
                      .release_us = ctx.now() + 100'000, .deadline_us = ctx.now() + 200'000});
  }
  static constexpr auto permissions = static_cast<pl::MayChangeMask>(pl::MayChange::SHED) |
                                      static_cast<pl::MayChangeMask>(pl::MayChange::REJECT);
  std::size_t offers_ = 0;
  TrackId timeout_track_ = 0;
  bool reject_next_ = true;
  pl::PluginMeta meta_{.alg_id = "ALG-EXT-PATTERN-v1", .variant = "STANDARD", .short_name = "Pattern",
                       .layers = static_cast<pl::LayerMask>(pl::Layer::L1) | static_cast<pl::LayerMask>(pl::Layer::L3),
                       .api_required = kApiRequired, .l2_mode = pl::L2Mode::KEY, .requires_may_change = permissions,
                       .events = pl::PolicyEvent::TRACK_CONFIRMED | pl::PolicyEvent::LOOK_END};
};
}  // namespace

std::unique_ptr<PatternPolicy> make_pattern_policy() { return std::make_unique<PatternPolicy>(); }
SIM_REGISTER_PLUGIN("ALG-EXT-PATTERN-v1", make_pattern_policy);
