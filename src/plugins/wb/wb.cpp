// SPDX-License-Identifier: MIT
// src/plugins/wb/wb.cpp (sim_plugins: sim_plugin_wb, SIM_PLUGIN_TU). ALG-WB-v1 (CH09 9.7), procedure of 9.7.4.
#include "plugins/wb/wb.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string_view>

#include "core/num/int_bisect.hpp"   // INF-NUM-v1 N7 (CH03 3.10.8, sim_base)
#include "core/time.hpp"             // time_add (sim_base)

namespace sim::plugins::wb {

namespace {

using plugin::ParamDecl;
using plugin::ParamScope;

// CH08 8.6.4 ParamDecl canonical strings of the CH09 9.7.4 and 9.1.6 rows (registry/alg.toml), key byte order.
constexpr std::array<ParamDecl, 9> kParams{{
    {"cv_prob_threshold", "float64", "", "0.5", "(0, 1)", ParamScope::PLUGIN},
    {"lambda", "float64", "", "1", "(0, 100]", ParamScope::PLUGIN},
    {"lambda_adj", "float64", "", "0.5", "(0, 100]", ParamScope::PLUGIN},
    {"lambda_rule", "enum{CONSTANT, CV-ADJUSTED}", "", "\"CONSTANT\"", "", ParamScope::PLUGIN},
    {"t_max_us", "int64", "us", "\"4000000\"", "[100000, 60000000]", ParamScope::PLUGIN},
    {"t_min_us", "int64", "us", "\"100000\"", "[100000, 10000000]", ParamScope::PLUGIN},
    {"wcet_basis", "array<string>", "", "[\"\"]", "", ParamScope::PLUGIN},
    {"wcet_revisit_us", "int64", "us", "", "[0, 10000000]", ParamScope::PLUGIN},
    {"wcet_source", "array<enum{MEASURED, PUBLISHED, DESIGN}>", "", "[\"MEASURED\"]", "", ParamScope::PLUGIN},
}};

// CH08 8.6.4 PluginMeta::citations: the bibliography key of each registry citation, registry order, each once.
constexpr std::array<std::string_view, 2> kCitations{{"watson1994tracking", "watson1993revisit"}};

constexpr plugin::DecisionKindId kRevisitDecision = 0;   // WB-REVISIT (CH09 9.1.6)

// EQ-09-046 from one int_bisect call (CH03 3.10.8), as ALG-VKB-v1.
template <class G>
Time revisit_root(G&& violated, Time t_min, Time t_max, bool& upper_clamp) {
  const num::IntBisectResult r = num::int_bisect(violated, t_min, t_max);
  // T_min <= T_max is checked in init and both are in the parameter ranges, so the precondition holds.
  if (r.status != num::Status::Ok) throw std::logic_error("ALG-WB-v1: revisit interval bounds out of domain");
  upper_clamp = !r.found;
  if (!r.found) return t_max;
  return r.t == t_min ? t_min : r.t - 1;
}

}  // namespace

WbPlugin::WbPlugin()
    : decisions_{{{"WB-REVISIT", 0}}},
      meta_{
          .alg_id = "ALG-WB-v1",
          .variant = "IMM-TRACE",   // the only variant
          .short_name = "WB",
          .layers = static_cast<plugin::LayerMask>(plugin::Layer::L1),
          .api_required = kApiRequired,
          .l2_mode = plugin::L2Mode::KEY,   // not used: no L2
          .requires_may_change = 0,
          .decision_kinds = decisions_,
          .counters = {},
          .params = kParams,
          .citations = kCitations,
          .uses_rng = false,
          .reads_class_meta = false,        // CH09 9.1.3
          .admission_release_rule = "",
      } {}

void WbPlugin::init(plugin::InitContext& ctx, const plugin::ParamSet& params) {
  variant_ = std::string(ctx.alg_variant());   // valid only during init: keep a copy
  if (variant_ != "IMM-TRACE") throw std::invalid_argument("ALG-WB-v1: unknown variant " + variant_);
  meta_.variant = variant_;
  // Keys with a registry default are always present: stage S2 fills them (CH10 10.1.4).
  lambda0_ = params.get_float("lambda");
  cv_adjusted_ = params.get_string("lambda_rule") == "CV-ADJUSTED";
  lambda_adj_ = params.get_float("lambda_adj");
  cv_prob_threshold_ = params.get_float("cv_prob_threshold");
  t_min_us_ = params.get_int("t_min_us");
  t_max_us_ = params.get_int("t_max_us");
  // T_rev,min <= T_rev,max; stage S2 refuses it first (CH10 10.5.2a X7).
  if (t_min_us_ > t_max_us_) throw std::invalid_argument("ALG-WB-v1: t_min_us > t_max_us");
  // 9.1.6: the declared WCET is 0 when the key is not declared (ZERO, ADR-0031).
  decisions_[0].wcet_us = params.has("wcet_revisit_us") ? params.get_int("wcet_revisit_us") : 0;
  meta_.requires_may_change = requires_may_change_of(params);
}

double WbPlugin::lambda_of(const TrackView& v) const {
  if (!cv_adjusted_) return lambda0_;
  // mu_CV: posterior probability of the mode named CV. Every mode set of MDL-TRK-IMM-v1 has a CV mode (CH07 7.4.1);
  // a NaN probability compares false and keeps lambda_WB,0.
  double mu_cv = std::numeric_limits<double>::quiet_NaN();
  for (std::uint8_t j = 0; j < v.n_modes && j < 3; ++j)
    if (v.mode_names[j] == ModeId::CV) mu_cv = v.mu[j];
  return mu_cv < cv_prob_threshold_ ? lambda_adj_ : lambda0_;   // equality keeps lambda_WB,0 [A]
}

double WbPlugin::threshold(double lambda, const MeasLast& m) {
  return lambda * (m.sigma_r_m * m.sigma_r_m +
                   m.range_m * m.range_m * (m.sigma_b_rad * m.sigma_b_rad + m.sigma_e_rad * m.sigma_e_rad));
}

WbPlugin::Revisit WbPlugin::revisit(const plugin::ReadContext& ctx, const TrackView& v, Time s_ref) const {
  // 9.7.2: the last own-look measurement used in an update; a confirmed track always has one from its host looks
  // (PRM-921), so a missing record is a defect, which the host turns into E-PLG.
  if (!v.meas_last) throw std::logic_error("ALG-WB-v1: the track has no measurement record (TrackView.meas_last)");
  Revisit out{0, threshold(lambda_of(v), *v.meas_last), false};
  // g(T) = [Tr P_pos(s_ref + T) > Tr P_th] (EQ-09-051), trace summed in the order E, N, U (9.7.4). A point whose
  // prediction status is not OK or whose trace is not finite counts as a violation (9.7.1).
  auto violated = [&](Time t_rev) {
    const Time t = core::time_add(s_ref, t_rev);
    if (t < 0) return true;
    const PosCovResult p = ctx.predict_pos_cov(v.id, t);
    if (p.status != PlanStatus::OK) return true;
    const double trace = p.p_cov_m2.m[0][0] + p.p_cov_m2.m[1][1] + p.p_cov_m2.m[2][2];
    return !std::isfinite(trace) || trace > out.threshold_m2;
  };
  out.t_rev_us = revisit_root(violated, t_min_us_, t_max_us_, out.upper_clamp);
  return out;
}

void WbPlugin::decide_and_request(plugin::L1Context& ctx, const TrackView& v, Time s_ref, bool confirmation) {
  const Revisit rv = revisit(ctx, v, s_ref);   // the upper clamp records no W-NUMBOUND in a plug-in (CH03 3.10.8)
  (void)ctx.report_decision(kRevisitDecision);   // WB-REVISIT, inside REVISIT (9.7.4)
  plugin::LookRequest req;   // EQ-09-001 / EQ-09-002 with k = k_decl (k = 0, 9.1.4)
  req.track = v.id;
  req.mode = plugin::ReleaseMode::EXPLICIT;
  req.release_us = core::time_add(s_ref, rv.t_rev_us);
  req.deadline_us = core::time_add(req.release_us, rv.t_rev_us);
  // A confirmation hook that comes after the confirmation microsecond (the admission of the track was deferred):
  // when the window [r, d) has already passed, the first window starts now. The interval is unchanged.
  if (confirmation && v.t_confirmed_us >= 0 && ctx.now() > v.t_confirmed_us && req.deadline_us >= 0 &&
      req.deadline_us <= ctx.now()) {
    req.release_us = ctx.now();
    req.deadline_us = core::time_add(req.release_us, rv.t_rev_us);
  }
  req.k = 0;
  (void)ctx.request_look(req);   // a non-OK status is handled by the host (8.6b)
}

void WbPlugin::on_track_confirmed(plugin::L1Context& ctx, const TrackView& v) {
  // EQ-09-001: s_ref = TrackView.t_last_look_us, the last own look of the track (its host looks, 9.1.4); mu and
  // meas_last of the confirmation view (9.7.1, 9.7.2).
  decide_and_request(ctx, v, v.t_last_look_us, true);
}

void WbPlugin::on_look_complete(plugin::L1Context& ctx, const LookOutcome& o, const plugin::JobView& /*job*/) {
  if (o.deleted) return;   // the track ended at this LOOK_END
  decide_and_request(ctx, o.view_after, o.t_start_us, false);   // EQ-09-002; mu = o.view_after.mu (9.7.1)
}

std::unique_ptr<WbPlugin> make() { return std::make_unique<WbPlugin>(); }

}  // namespace sim::plugins::wb

SIM_REGISTER_PLUGIN("ALG-WB-v1", sim::plugins::wb::make);   // global namespace scope (CH02 2.7a.1)
