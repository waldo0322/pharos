// SPDX-License-Identifier: MIT
// src/plugins/tb/tb.cpp (sim_plugins: sim_plugin_tb, SIM_PLUGIN_TU). ALG-TB-v1 (CH09 9.8), procedure of 9.8.2.
#include "plugins/tb/tb.hpp"

#include <array>
#include <stdexcept>
#include <string_view>
#include <tuple>

#include "core/time.hpp"   // time_add (sim_base)

namespace sim::plugins::tb {

namespace {

using plugin::ParamDecl;
using plugin::ParamScope;

// CH08 8.6.4 ParamDecl canonical strings of the CH09 9.8.2 rows (registry/alg.toml), key byte order.
constexpr std::array<ParamDecl, 3> kParams{{
    {"level_host", "int64", "", "\"2\"", "[0, 9]", ParamScope::PLUGIN},
    {"level_search", "int64", "", "\"0\"", "[0, 9]", ParamScope::PLUGIN},
    {"level_track", "int64", "", "\"1\"", "[0, 9]", ParamScope::PLUGIN},
}};

// CH08 8.6.4 PluginMeta::citations: the bibliography key of each registry citation, registry order, each once (the
// entry cites cayir2018performance twice).
constexpr std::array<std::string_view, 2> kCitations{{"cayir2018performance", "stafford1990multifunction"}};

}  // namespace

TbPlugin::TbPlugin()
    : meta_{
          .alg_id = "ALG-TB-v1",
          .variant = "CAYIR2018",   // the only variant
          .short_name = "TB",
          .layers = static_cast<plugin::LayerMask>(plugin::Layer::L2),
          .api_required = kApiRequired,
          .l2_mode = plugin::L2Mode::SELECT,
          .requires_may_change = 0,
          .decision_kinds = {},   // dispatch selection only (CH09 9.1.6)
          .counters = {},
          .params = kParams,
          .citations = kCitations,
          .uses_rng = false,
          .reads_class_meta = false,
          .admission_release_rule = "",
      } {}

void TbPlugin::init(plugin::InitContext& ctx, const plugin::ParamSet& params) {
  variant_ = std::string(ctx.alg_variant());   // valid only during init: keep a copy
  if (variant_ != "CAYIR2018") throw std::invalid_argument("ALG-TB-v1: unknown variant " + variant_);
  meta_.variant = variant_;
  // Keys with a registry default are always present: stage S2 fills them (CH10 10.1.4).
  level_host_ = params.get_int("level_host");
  level_track_ = params.get_int("level_track");
  level_search_ = params.get_int("level_search");
}

std::int64_t TbPlugin::level_of(const plugin::JobView& j) const {
  switch (j.kind) {
    case plugin::JobKind::TRACK: return level_track_;
    case plugin::JobKind::SEARCH: return level_search_;
    case plugin::JobKind::INIT:
    case plugin::JobKind::CONFIRM: break;
  }
  return level_host_;
}

std::optional<JobId> TbPlugin::select_next(plugin::L2SelectContext& ctx, std::span<const plugin::JobView> eligible,
                                           Time /*now*/) {
  // Deferred commit (9.1.5, ADR-0099): the job chosen by the previous call adds its revisit time to tau_due only if it
  // started; a pick that did not start (it lost its eligibility before the beam took it) does not count.
  if (last_) {
    const std::optional<plugin::JobView> jl = ctx.job(*last_);
    if (jl && jl->start_us != plugin::kNoTime && jl->kind == plugin::JobKind::TRACK) {
      const auto it = tau_due_.find(jl->track);
      if (it != tau_due_.end())   // EQ-09-054
        it->second = core::time_add(it->second, jl->deadline_us - jl->release_us);
    }
    last_.reset();
    last_track_ = 0;
  }
  // First sight of a track: tau_due = r of its first job (EQ-09-054).
  for (const plugin::JobView& j : eligible)
    if (j.kind == plugin::JobKind::TRACK) tau_due_.try_emplace(j.track, j.release_us);
  if (eligible.empty()) return std::nullopt;
  // EQ-09-055: argmin of (-level, tau_due, r, JobId); tau_due of a host or search job is its release. The largest
  // time balance t - tau_due (EQ-09-053) is the smallest tau_due, so the time of the call is not needed.
  const plugin::JobView* best = nullptr;
  std::int64_t best_neg_level = 0;
  Time best_tau = 0;
  for (const plugin::JobView& j : eligible) {
    const std::int64_t neg_level = -level_of(j);
    const Time tau = j.kind == plugin::JobKind::TRACK ? tau_due_.at(j.track) : j.release_us;
    if (best == nullptr || std::tie(neg_level, tau, j.release_us, j.id) <
                               std::tie(best_neg_level, best_tau, best->release_us, best->id)) {
      best = &j;
      best_neg_level = neg_level;
      best_tau = tau;
    }
  }
  last_ = best->id;
  last_track_ = best->kind == plugin::JobKind::TRACK ? best->track : TrackId{0};
  return best->id;
}

void TbPlugin::on_track_deleted(plugin::L2Context& /*ctx*/, TrackId id, EndReason /*reason*/) {
  tau_due_.erase(id);
  if (last_ && last_track_ == id) {
    last_.reset();
    last_track_ = 0;
  }
}

std::optional<Time> TbPlugin::due_of(TrackId id) const {
  const auto it = tau_due_.find(id);
  if (it == tau_due_.end()) return std::nullopt;
  return it->second;
}

std::unique_ptr<TbPlugin> make() { return std::make_unique<TbPlugin>(); }

}  // namespace sim::plugins::tb

SIM_REGISTER_PLUGIN("ALG-TB-v1", sim::plugins::tb::make);   // global namespace scope (CH02 2.7a.1)
