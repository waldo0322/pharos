// SPDX-License-Identifier: MIT
// src/plugins/hpedf/hpedf.cpp (sim_plugins: sim_plugin_hpedf, SIM_PLUGIN_TU). ALG-HPEDF-v1, procedure of CH09 9.9a.5.
#include "plugins/hpedf/hpedf.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <string_view>
#include <tuple>

namespace sim::plugins::hpedf {

namespace {

using plugin::JobKind;
using plugin::ParamDecl;
using plugin::ParamScope;

// CH08 8.6.4 ParamDecl canonical strings of the CH09 9.9a.5 rows, key byte order (registry/alg.toml).
constexpr std::array<ParamDecl, 6> kParams{{
    {"k_permille", "int64", "", "\"800\"", "[0, 1000]", ParamScope::PLUGIN},
    {"miss_stable_looks", "int64", "", "\"3\"", "[0, 1000]", ParamScope::PLUGIN},
    {"prio_confirm", "int64", "", "\"4\"", "[0, 100]", ParamScope::PLUGIN},
    {"prio_miss", "int64", "", "\"3\"", "[0, 100]", ParamScope::PLUGIN},
    {"prio_search", "int64", "", "\"1\"", "[0, 100]", ParamScope::PLUGIN},
    {"prio_track", "int64", "", "\"2\"", "[0, 100]", ParamScope::PLUGIN},
}};

// CH08 8.6.4 PluginMeta::citations: the bibliography key of each registry citation, registry order, each once.
constexpr std::array<std::string_view, 1> kCitations{{"li2020task"}};

}  // namespace

HpedfParams HpedfPlugin::params_of(const plugin::ParamSet& params) {
  // Stage S2 fills the registry defaults, so every key is present in a run; S1 has checked the ranges.
  const auto get = [&params](std::string_view key, std::int64_t fallback) {
    return params.has(key) ? params.get_int(key) : fallback;
  };
  const HpedfParams d;
  HpedfParams p;
  p.chi = get("k_permille", d.chi);
  p.prio_confirm = get("prio_confirm", d.prio_confirm);
  p.prio_miss = get("prio_miss", d.prio_miss);
  p.prio_track = get("prio_track", d.prio_track);
  p.prio_search = get("prio_search", d.prio_search);
  p.miss_stable_looks = get("miss_stable_looks", d.miss_stable_looks);
  return p;
}

std::int64_t HpedfPlugin::type_priority(JobKind kind, std::int32_t consecutive_misses, std::int64_t started_looks,
                                        const HpedfParams& prm) noexcept {
  switch (kind) {
    case JobKind::INIT:
    case JobKind::CONFIRM: return prm.prio_confirm;
    case JobKind::SEARCH: return prm.prio_search;
    case JobKind::TRACK: break;
  }
  // Miss mode: a missed last look of a stable track (strictly more started TRACK looks than N^H_st, 9.9a.2).
  return consecutive_misses >= 1 && started_looks > prm.miss_stable_looks ? prm.prio_miss : prm.prio_track;
}

std::size_t HpedfPlugin::rank(std::span<RankEntry> entries, std::int64_t chi, std::vector<std::size_t>& order) {
  const std::size_t count = entries.size();
  const auto n_total = static_cast<std::int64_t>(count);
  order.resize(count);
  std::iota(order.begin(), order.end(), std::size_t{0});
  // NP-EDF order (d, r, JobId) (CH08 EQ-08-012): a total order, JobIds are unique. m = |R| - position.
  std::sort(order.begin(), order.end(), [&entries](std::size_t a, std::size_t b) {
    return std::tie(entries[a].deadline_us, entries[a].release_us, entries[a].id) <
           std::tie(entries[b].deadline_us, entries[b].release_us, entries[b].id);
  });
  for (std::size_t q = 0; q < count; ++q) entries[order[q]].m = n_total - static_cast<std::int64_t>(q);
  // (p ascending, NP-EDF position descending) = (p, m) ascending; m is unique, so the order is total.
  std::sort(order.begin(), order.end(), [&entries](std::size_t a, std::size_t b) {
    return std::tie(entries[a].p, entries[a].m) < std::tie(entries[b].p, entries[b].m);
  });
  for (std::size_t q = 0; q < count; ++q) entries[order[q]].n = static_cast<std::int64_t>(q) + 1;
  std::size_t best = 0;
  for (std::size_t i = 0; i < count; ++i) {
    RankEntry& e = entries[i];
    e.pi = chi * e.m + (1000 - chi) * e.n;   // pi <= 1000 |R|: exact in int64 (9.9a.3)
    // Largest pi; a tie goes to the earlier job in NP-EDF order, which is the one with the larger m.
    if (i == 0 || e.pi > entries[best].pi || (e.pi == entries[best].pi && e.m > entries[best].m)) best = i;
  }
  return best;
}

HpedfPlugin::HpedfPlugin()
    : meta_{
          .alg_id = "ALG-HPEDF-v1",
          .variant = "CONTINUOUS",   // registry default variant until init (CH08 8.6.5); the only one (9.9a)
          .short_name = "HPEDF",
          .layers = static_cast<plugin::LayerMask>(plugin::Layer::L2),
          .api_required = kApiRequired,
          .l2_mode = plugin::L2Mode::SELECT,   // ranks depend on the whole eligible set (9.1.2)
          .requires_may_change = 0,
          .decision_kinds = {},   // the selection is no decision kind (CH09 9.1.6)
          .counters = {},
          .params = kParams,
          .citations = kCitations,
          .uses_rng = false,
          .reads_class_meta = false,   // reads TrackView.consecutive_misses, not TrackView.cls (CH09 9.1.3)
          .admission_release_rule = "",
      } {}

void HpedfPlugin::init(plugin::InitContext& ctx, const plugin::ParamSet& params) {
  variant_ = std::string(ctx.alg_variant());   // valid only during init: keep a copy
  meta_.variant = variant_;
  prm_ = params_of(params);
}

std::int64_t HpedfPlugin::priority_of(const plugin::ReadContext& ctx, const plugin::JobView& job) const {
  if (job.kind != JobKind::TRACK) return type_priority(job.kind, 0, 0, prm_);
  // A track's unstarted jobs are cancelled when it ends (CH08 Algorithm 8.18), so the view exists; without one the
  // job is of the tracking mode (9.9a.5 TYPE_PRIO).
  const TrackView* v = ctx.track(job.track);
  const auto it = ntrk_.find(job.track);   // entered for every eligible TRACK job before the ranking
  return type_priority(JobKind::TRACK, v != nullptr ? v->consecutive_misses : 0, it != ntrk_.end() ? it->second : 0,
                       prm_);
}

std::optional<JobId> HpedfPlugin::select_next(plugin::L2SelectContext& ctx, std::span<const plugin::JobView> eligible,
                                              Time /*now*/) {
  // (1) Deferred commit of the previous pick (EQ-09-064, 9.1.5): it counts only if it started, so a held job that
  // lost its eligibility (CH08 Algorithm 8.4) is not counted.
  if (last_) {
    const std::optional<plugin::JobView> jl = ctx.job(last_->id);
    if (jl && jl->start_us != plugin::kNoTime && jl->kind == JobKind::TRACK) {
      if (const auto it = ntrk_.find(jl->track); it != ntrk_.end()) ++it->second;
    }
    last_.reset();
  }
  // (2) A track's first eligible TRACK job starts its count at 0.
  for (const plugin::JobView& j : eligible)
    if (j.kind == JobKind::TRACK) ntrk_.try_emplace(j.track, 0);
  if (eligible.empty()) return std::nullopt;   // the host calls with a non-empty set only (CH08 8.6a.2)
  // (3) Ranks over R(t) in the host's order (ascending JobId); entries_[i] is eligible[i].
  entries_.clear();
  for (const plugin::JobView& j : eligible)
    entries_.push_back(RankEntry{.id = j.id, .deadline_us = j.deadline_us, .release_us = j.release_us,
                                 .p = priority_of(ctx, j)});
  const std::size_t best = rank(entries_, prm_.chi, order_);
  last_ = Last{eligible[best].id, eligible[best].track};
  return eligible[best].id;
}

void HpedfPlugin::on_track_deleted(plugin::L2Context& /*ctx*/, TrackId id, EndReason /*reason*/) {
  ntrk_.erase(id);
  if (last_ && last_->track == id) last_.reset();
}

std::optional<std::int64_t> HpedfPlugin::started_looks(TrackId id) const {
  const auto it = ntrk_.find(id);
  if (it == ntrk_.end()) return std::nullopt;
  return it->second;
}

std::unique_ptr<HpedfPlugin> make() { return std::make_unique<HpedfPlugin>(); }

}  // namespace sim::plugins::hpedf

SIM_REGISTER_PLUGIN("ALG-HPEDF-v1", sim::plugins::hpedf::make);   // global namespace scope (CH02 2.7a.1)
