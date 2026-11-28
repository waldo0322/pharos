// SPDX-License-Identifier: MIT
// src/plugins/vkb/vkb.cpp (sim_plugins: sim_plugin_vkb, SIM_PLUGIN_TU). ALG-VKB-v1 (CH09 9.6), procedure of 9.6.5.
#include "plugins/vkb/vkb.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string_view>

#include "core/num/int_bisect.hpp"   // INF-NUM-v1 N7 (CH03 3.10.8, sim_base)
#include "core/time.hpp"             // time_add (sim_base)

namespace sim::plugins::vkb {

namespace {

using plugin::ParamDecl;
using plugin::ParamScope;

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// CH08 8.6.4 ParamDecl canonical strings of the CH09 9.6.5 and 9.1.6 rows (registry/alg.toml), key byte order.
constexpr std::array<ParamDecl, 10> kParams{{
    {"analytic.sigma_mps2", "float64", "mps2", "", "(0, 1000]", ParamScope::PLUGIN},
    {"analytic.theta_s", "float64", "s", "", "(0, 1000]", ParamScope::PLUGIN},
    {"sn0_db", "float64", "db", "18", "[0, 40]", ParamScope::PLUGIN},
    {"snr_control", "enum{OFF, K-SELECT}", "", "\"OFF\"", "", ParamScope::PLUGIN},
    {"t_max_us", "int64", "us", "\"4000000\"", "[100000, 60000000]", ParamScope::PLUGIN},
    {"t_min_us", "int64", "us", "\"100000\"", "[100000, 10000000]", ParamScope::PLUGIN},
    {"v0", "float64", "", "0.3", "(0, 2]", ParamScope::PLUGIN},
    {"wcet_basis", "array<string>", "", "[\"\"]", "", ParamScope::PLUGIN},
    {"wcet_revisit_us", "int64", "us", "", "[0, 10000000]", ParamScope::PLUGIN},
    {"wcet_source", "array<enum{MEASURED, PUBLISHED, DESIGN}>", "", "[\"MEASURED\"]", "", ParamScope::PLUGIN},
}};

// CH08 8.6.4 PluginMeta::citations: the bibliography key of each registry citation, registry order, each once.
constexpr std::array<std::string_view, 2> kCitations{{"vankeuk1993phased", "cox2025split"}};

constexpr plugin::DecisionKindId kRevisitDecision = 0;   // VKB-REVISIT (CH09 9.1.6)

// Domain of the beamwidth table, +-60 deg (CH09 ALG-VKB-v1 domain, CH06 6.4.5).
constexpr double kBroadsideClipDeg = 60.0;

// 9.1.4: k = 0 asks for the declared dwell count of the track.
std::int8_t kq(std::int8_t k, std::int8_t k_decl) { return k == k_decl ? std::int8_t{0} : k; }

// A predicted broadside angle beyond the table domain is read at its edge (ADR-0098).
double clip_broadside(double x_rad) {
  const double edge = geo::deg_to_rad(kBroadsideClipDeg);
  return std::clamp(x_rad, -edge, edge);
}

// EQ-09-046 from one int_bisect call (CH03 3.10.8): the longest whole-microsecond interval in [T_min, T_max] that
// keeps the condition, T_min if it is already violated there, T_max if it is never violated (found = false).
template <class G>
Time revisit_root(G&& violated, Time t_min, Time t_max, bool& upper_clamp) {
  const num::IntBisectResult r = num::int_bisect(violated, t_min, t_max);
  // T_min <= T_max is checked in init and both are in the parameter ranges, so the precondition holds.
  if (r.status != num::Status::Ok) throw std::logic_error("ALG-VKB-v1: revisit interval bounds out of domain");
  upper_clamp = !r.found;
  if (!r.found) return t_max;
  return r.t == t_min ? t_min : r.t - 1;
}

}  // namespace

VkbPlugin::VkbPlugin()
    : decisions_{{{"VKB-REVISIT", 0}}},
      meta_{
          .alg_id = "ALG-VKB-v1",
          .variant = "COVARIANCE",   // registry default variant until init (CH08 8.6.5)
          .short_name = "VKB",
          .layers = static_cast<plugin::LayerMask>(plugin::Layer::L1),
          .api_required = kApiRequired,
          .l2_mode = plugin::L2Mode::KEY,   // not used: no L2
          .requires_may_change = 0,         // value of the registry defaults (snr_control = OFF); set by init
          .decision_kinds = decisions_,
          .counters = {},
          .params = kParams,
          .citations = kCitations,
          .uses_rng = false,
          .reads_class_meta = false,        // CH09 9.1.3
          .admission_release_rule = "",
      } {}

plugin::MayChangeMask VkbPlugin::requires_may_change_of(const plugin::ParamSet& params) {
  const bool k_select = params.has("snr_control") && params.get_string("snr_control") == "K-SELECT";
  return k_select ? static_cast<plugin::MayChangeMask>(plugin::MayChange::K) : plugin::MayChangeMask{0};
}

void VkbPlugin::init(plugin::InitContext& ctx, const plugin::ParamSet& params) {
  variant_ = std::string(ctx.alg_variant());   // valid only during init: keep a copy
  if (variant_ != "COVARIANCE" && variant_ != "ANALYTIC")
    throw std::invalid_argument("ALG-VKB-v1: unknown variant " + variant_);
  meta_.variant = variant_;
  analytic_ = variant_ == "ANALYTIC";
  // Keys with a registry default are always present: stage S2 fills them (CH10 10.1.4).
  v0_ = params.get_float("v0");
  t_min_us_ = params.get_int("t_min_us");
  t_max_us_ = params.get_int("t_max_us");
  k_select_ = params.get_string("snr_control") == "K-SELECT";
  sn0_db_ = params.get_float("sn0_db");
  // Domain T_rev,min <= T_rev,max (9.6); stage S2 refuses it first (CH10 10.5.2a X7).
  if (t_min_us_ > t_max_us_) throw std::invalid_argument("ALG-VKB-v1: t_min_us > t_max_us");
  if (analytic_) {
    // Declaration required with ANALYTIC (required_if); S2 rejects a run without them (CFG_REQUIRED).
    if (!params.has("analytic.sigma_mps2") || !params.has("analytic.theta_s"))
      throw std::invalid_argument("ALG-VKB-v1: ANALYTIC needs analytic.sigma_mps2 and analytic.theta_s");
    sigma_mps2_ = params.get_float("analytic.sigma_mps2");
    theta_s_ = params.get_float("analytic.theta_s");
  }
  // 9.1.6: the declared WCET is 0 when the key is not declared (ZERO, ADR-0031).
  decisions_[0].wcet_us = params.has("wcet_revisit_us") ? params.get_int("wcet_revisit_us") : 0;
  meta_.requires_may_change = requires_may_change_of(params);
}

double VkbPlugin::zeta(const plugin::RadarView& radar, const PosCovResult& p) {
  // D S_BE D with D = diag(1 / B^B(b), 1 / B^E(e - e_b)) and B^a = theta^a_1w / 2; S_BE is the bearing-elevation
  // block of s_rbe (no measurement noise, CH07 7.13.3).
  const double bb = 0.5 * radar.beamwidth_rad(0, false, clip_broadside(p.b_rad));
  const double be = 0.5 * radar.beamwidth_rad(1, false, clip_broadside(p.e_rad - radar.face_tilt_rad()));
  if (!(bb > 0.0) || !(be > 0.0)) return kNaN;
  const double a = p.s_rbe.m[1][1] / (bb * bb);
  const double c = p.s_rbe.m[2][2] / (be * be);
  const double b = p.s_rbe.m[1][2] / (bb * be);
  // Largest eigenvalue of a symmetric 2 x 2 matrix (as CH07 EQ-07-058).
  const double lambda_max = 0.5 * (a + c + std::sqrt((a - c) * (a - c) + 4.0 * b * b));
  return std::sqrt(lambda_max);
}

VkbPlugin::Analytic VkbPlugin::analytic(double range_m, double sigma_mps2, double theta_s, double b_rad,
                                        double sn0_lin, double pfa, double v0) {
  Analytic a{};
  a.snrt = (sn0_lin - std::log(pfa)) / (1.0 + 2.0 * v0 * v0);   // EQ-09-048
  a.sigma_rad = b_rad / std::sqrt(a.snrt);
  a.u = b_rad * v0 / a.sigma_rad;                                // EQ-09-047
  a.t_a_s = 0.4 * std::pow(range_m * a.sigma_rad * std::sqrt(theta_s) / sigma_mps2, 0.4) * std::pow(a.u, 2.4) /
            (1.0 + 0.5 * a.u * a.u);
  return a;
}

std::int8_t VkbPlugin::k_select(double snr1_db, double target_db, int k_max) {
  for (int k = 1; k <= k_max; ++k)
    if (snr1_db + 10.0 * std::log10(static_cast<double>(k)) >= target_db) return static_cast<std::int8_t>(k);
  return static_cast<std::int8_t>(k_max);
}

Time VkbPlugin::covariance_interval(const plugin::ReadContext& ctx, TrackId id, Time s_ref, bool& upper_clamp) const {
  const plugin::RadarView& radar = ctx.radar();
  // g(T) = [zeta(s_ref + T) > V_0] (EQ-09-046); the prediction runs from the last posterior of the track. A point
  // whose prediction status is not OK or whose zeta is not finite (a beamwidth that is not positive) counts as a
  // violation (9.6.2).
  auto violated = [&](Time t_rev) {
    const Time t = core::time_add(s_ref, t_rev);
    if (t < 0) return true;
    const PosCovResult p = ctx.predict_pos_cov(id, t);
    if (p.status != PlanStatus::OK) return true;
    const double z = zeta(radar, p);
    return !std::isfinite(z) || z > v0_;
  };
  return revisit_root(violated, t_min_us_, t_max_us_, upper_clamp);
}

Time VkbPlugin::analytic_interval(const plugin::ReadContext& ctx, const TrackView& v, Time s_ref) const {
  const plugin::RadarView& radar = ctx.radar();
  // SN_0 = 10^(SNR_k / 10) from the planned k_decl-dwell SNR at s_ref (ADR-0098); alg.vkb.sn0_db when the plan status
  // is not OK or the value is not finite (9.6.3, PRM-920).
  const SnrPlan plan = ctx.expected_snr_db(v.id, v.waveform_decl, v.k_decl, s_ref);
  const double sn0_db = plan.status == PlanStatus::OK && std::isfinite(plan.snrk_db) ? plan.snrk_db : sn0_db_;
  const double sn0_lin = std::pow(10.0, sn0_db / 10.0);
  const double b_rad = 0.5 * radar.beamwidth_rad(0, false, 0.0);   // broadside one-way half beamwidth
  // Domain (9.6): r <= 0 or a NaN T_A makes the plug-in throw; the host stops the run with E-PLG PLUGIN_EXCEPTION
  // (CH08 8.6b).
  if (!(v.range_upd_m > 0.0)) throw std::domain_error("ALG-VKB-v1: ANALYTIC needs a positive range estimate");
  const Analytic a = analytic(v.range_upd_m, sigma_mps2_, theta_s_, b_rad, sn0_lin, radar.pfa(), v0_);
  const double x_us = 1e6 * a.t_a_s;
  // T_rev = min(max(llround(1e6 T_A), T_rev,min), T_rev,max); llround is monotone, so the clamp ends are decided on
  // x_us first, which keeps llround inside the int64 range.
  if (std::isnan(x_us)) throw std::domain_error("ALG-VKB-v1: ANALYTIC interval is not a number");
  if (x_us >= static_cast<double>(t_max_us_)) return t_max_us_;
  if (x_us <= static_cast<double>(t_min_us_)) return t_min_us_;
  return std::clamp(static_cast<Time>(std::llround(x_us)), t_min_us_, t_max_us_);
}

VkbPlugin::Revisit VkbPlugin::revisit(const plugin::ReadContext& ctx, const TrackView& v, Time s_ref) const {
  Revisit out{0, v.k_decl, false};
  out.t_rev_us = analytic_ ? analytic_interval(ctx, v, s_ref) : covariance_interval(ctx, v.id, s_ref, out.upper_clamp);
  if (k_select_) {
    // EQ-09-049 at the predicted range of the next release s_ref + T_rev; k_decl when the plan status is not OK or the
    // value is not finite (9.6.4).
    const SnrPlan plan = ctx.expected_snr_db(v.id, v.waveform_decl, 1, core::time_add(s_ref, out.t_rev_us));
    if (plan.status == PlanStatus::OK && std::isfinite(plan.snr1_db))
      out.k = k_select(plan.snr1_db, sn0_db_, ctx.radar().max_dwells_per_look());
  }
  return out;
}

void VkbPlugin::decide_and_request(plugin::L1Context& ctx, const TrackView& v, Time s_ref, bool confirmation) {
  const Revisit rv = revisit(ctx, v, s_ref);   // the upper clamp records no W-NUMBOUND in a plug-in (CH03 3.10.8)
  (void)ctx.report_decision(kRevisitDecision);   // VKB-REVISIT, inside REVISIT (9.6.5)
  // EQ-09-001 / EQ-09-002: r = s_ref + T_rev, d = r + T_rev. Past the end of the time domain time_add gives -1,
  // which the host refuses as ERR_OUT_OF_RANGE.
  plugin::LookRequest req;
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
  req.k = kq(rv.k, v.k_decl);
  (void)ctx.request_look(req);   // a non-OK status is handled by the host (8.6b)
}

void VkbPlugin::on_track_confirmed(plugin::L1Context& ctx, const TrackView& v) {
  // EQ-09-001: s_ref = TrackView.t_last_look_us, the last own look of the track (its host looks, 9.1.4).
  decide_and_request(ctx, v, v.t_last_look_us, true);
}

void VkbPlugin::on_look_complete(plugin::L1Context& ctx, const LookOutcome& o, const plugin::JobView& /*job*/) {
  if (o.deleted) return;   // the track ended at this LOOK_END
  decide_and_request(ctx, o.view_after, o.t_start_us, false);   // EQ-09-002: s_q = start of the look that just ended
}

std::unique_ptr<VkbPlugin> make() { return std::make_unique<VkbPlugin>(); }

}  // namespace sim::plugins::vkb

SIM_REGISTER_PLUGIN("ALG-VKB-v1", sim::plugins::vkb::make);   // global namespace scope (CH02 2.7a.1)
