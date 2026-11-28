// SPDX-License-Identifier: MIT
// src/plugins/edf/edf.cpp (sim_plugins: sim_plugin_edf, SIM_PLUGIN_TU). ALG-EDF-v1 (CH09 9.2), procedure of 9.2.2.
#include "plugins/edf/edf.hpp"

#include <array>
#include <stdexcept>

#include "core/time.hpp"   // time_add (sim_base)

namespace sim::plugins::edf {

namespace {

using plugin::ParamDecl;
using plugin::ParamScope;

// CH08 8.6.4 ParamDecl canonical strings of the three CH09 9.2.3 rows, key byte order (TV-RRM-031). The element range
// of band_edges_m is the registry's ("[0, inf)", registry/alg.toml); its length and order rules are not ParamDecl
// fields (8.6.4).
constexpr std::array<ParamDecl, 3> kParams{{
    {"band_edges_m", "array<float64>", "m", "", "[0, inf)", ParamScope::CLASS},
    {"k", "array<int64>", "", "", "[1, 5]", ParamScope::CLASS},
    {"period_us", "array<int64>", "us", "", "[100000, 10000000]", ParamScope::CLASS},
}};

constexpr std::array<std::string_view, 1> kCitations{{"jeffay1991nonpreemptive"}};

std::string_view class_name(const ClassId& id) {   // NUL-terminated, at most 32 characters (CH02 2.4a)
  std::size_t n = 0;
  while (n < sizeof id.name && id.name[n] != '\0') ++n;
  return std::string_view(id.name, n);
}

}  // namespace

EdfPlugin::EdfPlugin()
    : meta_{
          .alg_id = "ALG-EDF-v1",
          .variant = "STATIC",   // registry default variant until init (CH08 8.6.5)
          .short_name = "EDF",
          .layers = static_cast<plugin::LayerMask>(plugin::Layer::L1),
          .api_required = kApiRequired,
          .l2_mode = plugin::L2Mode::KEY,   // not used: no L2
          .requires_may_change = 0,         // value of the registry defaults; set by init
          .decision_kinds = {},             // no decision kinds (CH09 9.1.6)
          .counters = {},
          .params = kParams,
          .citations = kCitations,
          .uses_rng = false,
          .reads_class_meta = true,         // TrackView.cls.id (CH09 9.1.3)
          .admission_release_rule = "",
      } {}

plugin::MayChangeMask EdfPlugin::requires_may_change_of(const plugin::ParamSet& params) {
  // CH09 9.1.3: K iff some class of the run has a band j with k_j != track_class.<class>.dwells (ParamSet::
  // class_dwells, CH02 2.7.2). A class without a band table has no k to compare (CFG_REQUIRED, CH09 9.2).
  for (std::string_view cls : params.class_names()) {
    if (!params.has("k", cls)) continue;
    const std::int64_t dwells = params.class_dwells(cls);
    for (std::int64_t v : params.get_int_array("k", cls))
      if (v != dwells) return static_cast<plugin::MayChangeMask>(plugin::MayChange::K);
  }
  return 0;
}

void EdfPlugin::init(plugin::InitContext& ctx, const plugin::ParamSet& params) {
  variant_ = std::string(ctx.alg_variant());   // valid only during init: keep a copy
  meta_.variant = variant_;
  for (std::string_view cls : params.class_names()) {
    if (!params.has("band_edges_m", cls)) continue;   // no table: E-CFG CFG_REQUIRED at validation (CH09 9.2)
    ClassTable t;
    for (double e : params.get_float_array("band_edges_m", cls)) t.edges.push_back(e);
    for (std::int64_t p : params.get_int_array("period_us", cls)) t.period_us.push_back(p);
    for (std::int64_t k : params.get_int_array("k", cls)) t.k.push_back(static_cast<std::int8_t>(k));
    classes_.emplace(std::string(cls), std::move(t));
  }
  meta_.requires_may_change = requires_may_change_of(params);
}

std::size_t EdfPlugin::band_of(const std::vector<double>& edges, double range_m) {
  // EQ-09-004: j(R) = max{ j : e_j <= R }; band j is [e_j, e_{j+1}).
  // SPEC-GAP: for R < e_0 = 0 or R = NaN the set is empty; band 0 is used.
  std::size_t j = 0;
  for (std::size_t i = 0; i < edges.size(); ++i)
    if (edges[i] <= range_m) j = i;
  return j;
}

const EdfPlugin::ClassTable& EdfPlugin::table_of(std::string_view cls) const {
  const auto it = classes_.find(cls);
  // A class without a table is rejected before the run (CFG_REQUIRED, CH10 10.2.4); reaching this is a defect, which
  // the host turns into E-PLG.
  if (it == classes_.end()) throw std::out_of_range("ALG-EDF-v1: no band table for the class of the track");
  return it->second;
}

void EdfPlugin::on_track_confirmed(plugin::L1Context& ctx, const TrackView& v) {
  const std::string cls(class_name(v.cls.id));
  const ClassTable& t = table_of(cls);
  const std::size_t b = band_of(t.edges, v.range_upd_m);   // EQ-09-004
  tracks_[v.id] = TrackState{cls, v.k_decl};
  const Time period = t.period_us[b];
  // EQ-09-001: r_1 = s_ref + T_1, s_ref = TrackView.t_last_look_us.
  // SPEC-GAP: t_last_look_us is -1 before the first look; a confirmed track has had its host looks, so this does not
  // happen in a run; the request time is used as s_ref then.
  const Time s_ref = v.t_last_look_us >= 0 ? v.t_last_look_us : ctx.now();
  // Past the end of the time domain time_add gives -1, which the host refuses as ERR_OUT_OF_RANGE (J4, J7).
  Time r = core::time_add(s_ref, period);
  Time d = core::time_add(r, period);
  // A hook that comes after the confirmation microsecond (the admission of the track was deferred): when the window
  // [r, d) has already passed, the first window starts now.
  if (v.t_confirmed_us >= 0 && ctx.now() > v.t_confirmed_us && d >= 0 && d <= ctx.now()) {
    r = ctx.now();
    d = core::time_add(r, period);
  }
  plugin::LookRequest req;
  req.track = v.id;
  req.mode = plugin::ReleaseMode::EXPLICIT;
  req.release_us = r;
  req.deadline_us = d;
  req.k = kq(t.k[b], v.k_decl);
  // x_1 = d_1 under SKIP (J7): latest_start = r + T - 1 = d - 1 (9.2.2, ADR-0092).
  req.latest_start_us = ctx.radar().overload_variant() == 1 ? (d >= 0 ? d - 1 : d) : plugin::kNoTime;
  (void)ctx.request_look(req);   // a non-OK status is handled by the host (8.6b)
}

void EdfPlugin::on_look_complete(plugin::L1Context& ctx, const LookOutcome& o, const plugin::JobView& /*job*/) {
  if (o.deleted) return;   // the track ended at this LOOK_END
  request_next(ctx, o.track_id, o.view_after.range_upd_m);
}

void EdfPlugin::on_job_discarded(plugin::L1Context& ctx, const plugin::JobView& job) {   // SKIP only
  const TrackView* v = ctx.track(job.track);
  if (v == nullptr) return;   // the host calls this hook only for visible tracks
  request_next(ctx, job.track, v->range_upd_m);
}

void EdfPlugin::on_track_deleted(plugin::L1Context& /*ctx*/, TrackId id, EndReason /*reason*/) { tracks_.erase(id); }

void EdfPlugin::request_next(plugin::L1Context& ctx, TrackId id, double range_m) {
  const auto it = tracks_.find(id);
  if (it == tracks_.end()) return;   // not a track of this plugin (cannot happen: L1 sees every visible track)
  const TrackState& s = it->second;
  const ClassTable& t = table_of(s.cls);
  // EQ-09-004 at every request (9.2.1). This is the one value EACH-LOOK of alg.edf.band_eval, an internal rule now
  // (CH12 12.7.7 calls it an internal constant; no configuration key, no other value).
  const std::size_t b = band_of(t.edges, range_m);
  plugin::LookRequest req;
  req.track = id;
  req.mode = plugin::ReleaseMode::PERIODIC;   // release and deadline by the host (CH08 Algorithm 8.2)
  req.period_us = t.period_us[b];
  req.k = kq(t.k[b], s.k_decl);
  (void)ctx.request_look(req);
}

std::unique_ptr<EdfPlugin> make() { return std::make_unique<EdfPlugin>(); }

}  // namespace sim::plugins::edf

SIM_REGISTER_PLUGIN("ALG-EDF-v1", sim::plugins::edf::make);   // global namespace scope (CH02 2.7a.1)
