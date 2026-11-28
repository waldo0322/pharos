// SPDX-License-Identifier: MIT
// src/plugins/mwmr/mwmr.cpp (sim_plugins: sim_plugin_mwmr, SIM_PLUGIN_TU). ALG-MWMR-v1 (CH09 9.9), procedure of 9.9.2.
#include "plugins/mwmr/mwmr.hpp"

#include <limits>
#include <stdexcept>
#include <string_view>

#include "core/time.hpp"   // time_add, floor_div (sim_base)

namespace sim::plugins::mwmr {

namespace {

using plugin::ParamDecl;
using plugin::ParamScope;

// CH08 8.6.4 ParamDecl canonical strings of the CH09 9.9.2 and 9.1.6 rows (registry/alg.toml), key byte order.
constexpr std::array<ParamDecl, 14> kParams{{
    {"age_step_us", "int64", "us", "\"50000\"", "[1000, 1000000]", ParamScope::PLUGIN},
    {"maneuver_mode", "enum{CT, NON-CV}", "", "\"CT\"", "", ParamScope::PLUGIN},
    {"maneuver_prob_th", "float64", "", "0.6", "(0, 1)", ParamScope::PLUGIN},
    {"prio_confirm", "float64", "", "3000", "[0, 1e6]", ParamScope::PLUGIN},
    {"prio_search", "float64", "", "1000", "[0, 1e6]", ParamScope::PLUGIN},
    {"prio_search_step", "float64", "", "100", "[0, 1e6]", ParamScope::PLUGIN},
    {"prio_track_man", "float64", "", "2500", "[0, 1e6]", ParamScope::PLUGIN},
    {"prio_track_non", "float64", "", "1500", "[0, 1e6]", ParamScope::PLUGIN},
    {"revisit_man_us", "int64", "us", "\"250000\"", "[100000, 10000000]", ParamScope::PLUGIN},
    {"revisit_non_us", "int64", "us", "\"1250000\"", "[100000, 10000000]", ParamScope::PLUGIN},
    {"search_select", "enum{TRACK-FIRST, PRIORITY}", "", "\"TRACK-FIRST\"", "", ParamScope::PLUGIN},
    {"wcet_basis", "array<string>", "", "[\"\"]", "", ParamScope::PLUGIN},
    {"wcet_revisit_us", "int64", "us", "", "[0, 10000000]", ParamScope::PLUGIN},
    {"wcet_source", "array<enum{MEASURED, PUBLISHED, DESIGN}>", "", "[\"MEASURED\"]", "", ParamScope::PLUGIN},
}};

// CH08 8.6.4 PluginMeta::citations: the bibliography key of each registry citation, registry order, each once.
constexpr std::array<std::string_view, 1> kCitations{{"mw-managed-radar-example"}};

constexpr plugin::DecisionKindId kRevisitDecision = 0;   // MWMR-REVISIT (CH09 9.1.6)

// Posterior probability of the mode with the given name; NaN if the IMM has no such mode.
double mode_probability(const TrackView& v, ModeId name) {
  for (std::uint8_t j = 0; j < v.n_modes && j < 3; ++j)
    if (v.mode_names[j] == name) return v.mu[j];
  return std::numeric_limits<double>::quiet_NaN();
}

}  // namespace

MwmrPlugin::MwmrPlugin()
    : decisions_{{{"MWMR-REVISIT", 0}}},
      meta_{
          .alg_id = "ALG-MWMR-v1",
          .variant = "DOC",   // the only variant
          .short_name = "MWMR",
          .layers = static_cast<plugin::LayerMask>(static_cast<plugin::LayerMask>(plugin::Layer::L1) |
                                                   static_cast<plugin::LayerMask>(plugin::Layer::L2)),
          .api_required = kApiRequired,
          .l2_mode = plugin::L2Mode::SELECT,
          .requires_may_change = 0,
          .decision_kinds = decisions_,
          .counters = {},
          .params = kParams,
          .citations = kCitations,
          .uses_rng = false,
          .reads_class_meta = false,   // CH09 9.1.3
          .admission_release_rule = "",
      } {}

void MwmrPlugin::init(plugin::InitContext& ctx, const plugin::ParamSet& params) {
  variant_ = std::string(ctx.alg_variant());   // valid only during init: keep a copy
  if (variant_ != "DOC") throw std::invalid_argument("ALG-MWMR-v1: unknown variant " + variant_);
  meta_.variant = variant_;
  // Keys with a registry default are always present: stage S2 fills them (CH10 10.1.4).
  t_man_us_ = params.get_int("revisit_man_us");
  t_non_us_ = params.get_int("revisit_non_us");
  prob_th_ = params.get_float("maneuver_prob_th");
  non_cv_ = params.get_string("maneuver_mode") == "NON-CV";
  p_search_ = params.get_float("prio_search");
  p_confirm_ = params.get_float("prio_confirm");
  p_man_ = params.get_float("prio_track_man");
  p_non_ = params.get_float("prio_track_non");
  p_step_ = params.get_float("prio_search_step");
  age_step_us_ = params.get_int("age_step_us");
  track_first_ = params.get_string("search_select") == "TRACK-FIRST";
  if (age_step_us_ <= 0) throw std::invalid_argument("ALG-MWMR-v1: age_step_us must be positive");   // range [1000, ..]
  // 9.1.6: the declared WCET is 0 when the key is not declared (ZERO, ADR-0031).
  decisions_[0].wcet_us = params.has("wcet_revisit_us") ? params.get_int("wcet_revisit_us") : 0;
  meta_.requires_may_change = requires_may_change_of(params);
}

MwmrPlugin::TrackType MwmrPlugin::classify(const TrackView& v) const {
  // EQ-09-056: pi_man = mu_CT (CT) or 1 - mu_CV (NON-CV); manoeuvring iff pi_man > pi_th (strict). Stage S2 refuses a
  // run whose IMM mode set lacks the mode the rule reads (CH10 10.5.2 combination rule 19); a NaN probability
  // compares false, which is the non-manoeuvring type 9.9.2 gives a track without a decision.
  const double pi_man = non_cv_ ? 1.0 - mode_probability(v, ModeId::CV) : mode_probability(v, ModeId::CT);
  return pi_man > prob_th_ ? TrackType::MANEUVERING : TrackType::NON_MANEUVERING;
}

Time MwmrPlugin::interval_of(TrackType t) const { return t == TrackType::MANEUVERING ? t_man_us_ : t_non_us_; }

void MwmrPlugin::decide_and_request(plugin::L1Context& ctx, const TrackView& v, Time s_ref, bool confirmation) {
  const TrackType type = classify(v);   // posterior after the look (view_after) or at confirmation
  const Time t_rev = interval_of(type);
  (void)ctx.report_decision(kRevisitDecision);   // MWMR-REVISIT (9.1.6)
  // EQ-09-002 with r = s_ref + T_rev and d = r + T_rev (the deadline is for the lateness records only [A]).
  plugin::LookRequest req;
  req.track = v.id;
  req.mode = plugin::ReleaseMode::EXPLICIT;
  req.release_us = core::time_add(s_ref, t_rev);
  req.deadline_us = core::time_add(req.release_us, t_rev);
  // A confirmation hook that comes after the confirmation microsecond (the admission of the track was deferred):
  // when the window [r, d) has already passed, the first window starts now. The interval is unchanged.
  if (confirmation && v.t_confirmed_us >= 0 && ctx.now() > v.t_confirmed_us && req.deadline_us >= 0 &&
      req.deadline_us <= ctx.now()) {
    req.release_us = ctx.now();
    req.deadline_us = core::time_add(req.release_us, t_rev);
  }
  req.k = 0;
  const plugin::RequestResult res = ctx.request_look(req);   // a non-OK status is handled by the host (8.6b)
  TrackState& s = tracks_[v.id];
  s.job = res.status == plugin::ApiStatus::OK ? res.job : JobId{0};
  s.job_type = type;
  s.last_type = type;
}

void MwmrPlugin::on_track_confirmed(plugin::L1Context& ctx, const TrackView& v) {
  // EQ-09-001: s_ref = TrackView.t_last_look_us, the last own look of the track (its host looks, 9.1.4).
  decide_and_request(ctx, v, v.t_last_look_us, true);
}

void MwmrPlugin::on_look_complete(plugin::L1Context& ctx, const LookOutcome& o, const plugin::JobView& /*job*/) {
  if (o.deleted) return;   // the track ended at this LOOK_END
  decide_and_request(ctx, o.view_after, o.t_start_us, false);   // EQ-09-002: s_q = start of the look that just ended
}

void MwmrPlugin::on_track_deleted(plugin::L1Context& /*ctx*/, TrackId id, EndReason /*reason*/) { tracks_.erase(id); }

MwmrPlugin::TrackType MwmrPlugin::type_of_track_job(const plugin::JobView& j) const {
  // job_type of the requested job; else the last decision of the track (a relook job made without a request,
  // CH08 EQ-08-029); else non-manoeuvring (ADR-0100). A track has at most one requested job at a time (9.1.4), so
  // the job of the last request is the only job with a recorded type.
  const auto it = tracks_.find(j.track);
  if (it == tracks_.end()) return TrackType::NON_MANEUVERING;
  return j.id == it->second.job ? it->second.job_type : it->second.last_type;
}

double MwmrPlugin::priority(const plugin::JobView& j, Time now) const {
  switch (j.kind) {   // EQ-09-057
    case plugin::JobKind::TRACK:
      return type_of_track_job(j) == TrackType::MANEUVERING ? p_man_ : p_non_;
    case plugin::JobKind::INIT:
    case plugin::JobKind::CONFIRM: return p_confirm_;
    case plugin::JobKind::SEARCH: break;
  }
  // EQ-09-058: n_post = floor((t - r_J) / Delta_age), integer division.
  const std::int64_t n_post = core::floor_div(now - j.release_us, age_step_us_);
  return p_search_ + p_step_ * static_cast<double>(n_post);
}

std::optional<JobId> MwmrPlugin::select_next(plugin::L2SelectContext& /*ctx*/,
                                             std::span<const plugin::JobView> eligible, Time now) {
  // TRACK-FIRST: search jobs compete only when no track, initialisation or confirmation job is eligible.
  bool any_non_search = false;
  for (const plugin::JobView& j : eligible) any_non_search = any_non_search || j.kind != plugin::JobKind::SEARCH;
  const bool skip_search = track_first_ && any_non_search;
  // EQ-09-058: argmin of (-p(J), r_J, JobId).
  const plugin::JobView* best = nullptr;
  double best_p = 0.0;
  for (const plugin::JobView& j : eligible) {
    if (skip_search && j.kind == plugin::JobKind::SEARCH) continue;
    const double p = priority(j, now);
    const bool better = best == nullptr || p > best_p ||
                        (p == best_p && (j.release_us < best->release_us ||
                                         (j.release_us == best->release_us && j.id < best->id)));
    if (better) {
      best = &j;
      best_p = p;
    }
  }
  if (best == nullptr) return std::nullopt;   // empty eligible list
  return best->id;
}

std::unique_ptr<MwmrPlugin> make() { return std::make_unique<MwmrPlugin>(); }

}  // namespace sim::plugins::mwmr

SIM_REGISTER_PLUGIN("ALG-MWMR-v1", sim::plugins::mwmr::make);   // global namespace scope (CH02 2.7a.1)
