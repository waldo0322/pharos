// SPDX-License-Identifier: MIT
#include <cstddef>
#include <memory>
#include <string>

#include <pharos/plugin_api.hpp>

namespace demo_l3 {
namespace pl = sim::plugin;

class TrackCap final : public pl::IPlugin, public pl::IAdmissionPolicy {
 public:
  static constexpr pl::ApiVersion kApiRequired{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};
  static constexpr auto kReject = static_cast<pl::MayChangeMask>(pl::MayChange::REJECT);
  static pl::MayChangeMask requires_may_change_of(const pl::ParamSet&) { return kReject; }

  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext& ctx, const pl::ParamSet&) override {
    variant_ = ctx.alg_variant();
    meta_.variant = variant_;
  }
  pl::IAdmissionPolicy* l3() override { return this; }

  void on_track_confirmed(pl::L3Context& ctx, const sim::TrackView& track) override {
    // The list includes the offer. Returning without an action admits it.
    if (ctx.visible_tracks().size() > kMaxTracks) (void)ctx.reject(track.id);
  }

 private:
  static constexpr std::size_t kMaxTracks = 60;
  std::string variant_;
  pl::PluginMeta meta_{.alg_id = "ALG-EXT-DEMO-L3-v1", .variant = "STANDARD", .short_name = "DEMOL3",
                       .layers = static_cast<pl::LayerMask>(pl::Layer::L3), .api_required = kApiRequired,
                       .requires_may_change = kReject, .decision_kinds = {}, .counters = {}, .params = {},
                       .citations = {}, .uses_rng = false, .reads_class_meta = false,
                       .admission_release_rule = "A track leaves the count when it ends."};
};

std::unique_ptr<TrackCap> make() { return std::make_unique<TrackCap>(); }
}  // namespace demo_l3

SIM_REGISTER_PLUGIN("ALG-EXT-DEMO-L3-v1", demo_l3::make);
