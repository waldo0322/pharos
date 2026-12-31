// SPDX-License-Identifier: MIT
// src/eval/evaluator.cpp (sim_eval). CH11 11.0.3 call routing, the coverage layer (EQ-11-001, EQ-11-002, EQ-11-056),
// the evaluation instants of MDL-EVL-SAMPLE-v1 (11.3), binding, primary track, MISASSOC and swap counting (11.2), the
// sample collection of MDL-EVL-ACC-v1 (11.6), the wasted resources of EQ-11-016, GOSPA (11.9), the look-level metrics
// 88 and 89 (11.10.10) and the outputs of 11.12 at the run end.

#include "eval/evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include <pharos/geo.hpp>

#include "core/errors.hpp"
#include "core/failure.hpp"
#include "core/records/codes.hpp"
#include "core/time.hpp"
#include "eval/realtime.hpp"

namespace sim::eval {

namespace rec = core::records;
using plugin::JobKind;
using plugin::JobState;
using R = core::TerminationReason;

struct Evaluator::TargetRt {
  EvalTargetInfo info;
  world::Lifetime life;
  rec::TargetClass cls;
  double rcs_spawn;
  TargetJudge judge;
  rec::TruthEndReason end_reason = rec::TruthEndReason::NONE;
  std::int64_t n_grid_cov = 0, n_lowelev = 0;
  std::vector<UpdateSample> upd;
  std::vector<PointingSample> pts;
  std::vector<GridSample> grid;
  std::unordered_map<Time, double> man_norm;           // ||a-dagger|| at a grid instant (h_M > 0); lookups only
  Time t_del = -1;                                      // termination of the primary track (EQ-11-016)
  TerminationReason del_reason{};
  Time vis_run = -1;                                    // start of the current run of V false (EQ-11-016 t_vis)
  Time t_vis = -1;
  bool tick_alive = false;                              // truth of the current grid instant
  world::TruthStateEnu tick_truth{};
};

struct Evaluator::TrackRt {
  struct Pending {                                      // the update group of one LOOK_END (11.0.3 last table)
    Time proc_us;
    Time t_post;
    Vec<6> x;
    Mat<6, 6> p;
    Vec<3> accel;                                       // a-hat at t_post queried in the last update's processing
    std::vector<double> nis;
  };
  struct Look {                                         // the last dispatched look (check_before_pointing)
    Time t0, t_s;
    bool has_est;
    Vec<3> est_p, est_v;
    std::optional<bool> pre_ok;
    bool has_pe;
    PointingError pe;
    bool close;                                         // close-target look of metric 88 (CH11 11.10.10)
  };
  struct Own {                                          // the last own-look update (looks.csv posterior)
    JobId job;
    Time t_post;
    Vec<6> x;
    Mat<6, 6> p;
  };

  TrackId id = 0;
  world::TargetId bound = world::kNoTarget;            // pi(c), EQ-11-003 (PROVENANCE)
  bool confirmed = false;
  Time t_conf = -1;
  bool live = true;
  Time t_end = -1;                                      // check_at_termination time; -1: alive at SCENARIO_END
  TerminationReason end_reason{};
  bool l3_rejected = false;
  bool deferred = false;                                // admission deferred and not decided (PolicyAction DEFER, ADMIT)
  SwapState swap;
  std::vector<Time> post;                               // posterior times after confirmation
  bool warned_rmin = false, warned_clamp = false;
  Time neespd_t_post = -1;
  std::optional<Pending> pending;
  std::optional<Look> look;
  std::optional<Own> own;
  double sse_err_pos = 0.0, sse_err_vel = 0.0;          // tracks.csv rmse_pos_m, rmse_vel_mps
  std::int64_t n_err = 0;
  std::uint64_t pred_call = 0;                          // prediction cache: call counter and time of pred
  Time pred_t = -1;
  PredictResult pred{};
};

// What a look of the primary confirmed track decides at its start t_s, waiting for the instant t_s (CH11 11.3): the
// PREPOINT evaluation instant and the V observation of EQ-11-016 (T^V_c holds t_s). With t_sw > 0 the evaluator sees
// the dispatch at t_0 < t_s, before the grid instants in (t_0, t_s), so both are applied at t_s in time order.
struct Evaluator::PendingPrepoint {
  Time t_s;
  TrackId c;
  world::TargetId i;
  bool instant;           // a PREPOINT instant: GRID-PREDWELL-EVENT and not test.eval.prepoint_off
  bool in_cov;
  rec::CovReason cov;
  bool visible;           // V at t_s; false when the truth is within 1 m of the site
  bool has_f1;            // f1 computed (the truth at t_s is 1 m or more from the site)
  LostResult f1;
};

namespace {

Vec<3> pos_of(const Vec<6>& x) { return Vec<3>{{x.v[0], x.v[1], x.v[2]}}; }
Vec<3> vel_of(const Vec<6>& x) { return Vec<3>{{x.v[3], x.v[4], x.v[5]}}; }
Vec<3> diff(const Vec<3>& a, const Vec<3>& b) {
  return Vec<3>{{a.v[0] - b.v[0], a.v[1] - b.v[1], a.v[2] - b.v[2]}};
}

rec::TrackEndReason end_code(TerminationReason r) { return static_cast<rec::TrackEndReason>(static_cast<int>(r)); }

// Track ends after which Lambda^vis is defined: operational deletion, shed, predicted coverage exit (EQ-11-016).
bool vis_reason(TerminationReason r) { return r != R::REJECT && r != R::INIT_FAIL; }

// C_J = k_J t_d,J + t_sw of one look (CH03 EQ-03-010); an overflow ends the run (E-RES TIME_OVERFLOW).
Time look_time_us(const JobRecordView& j, const EvaluatorConfig& cfg, Time now) {
  return core::time_add_or_abort(core::time_mul_or_abort(j.k, j.dwell_us, now), cfg.t_sw_us, now);
}

}  // namespace

Evaluator::Evaluator(const EvaluatorConfig& cfg, const world::ITargetSim& targets,
                     const core::IPredictService& predict, core::IRecordSink& bus)
    : cfg_(cfg),
      targets_(targets),
      predict_(predict),
      out_(bus),
      judge_params_{cfg.sample, cfg.covexit_rule, cfg.covexit_grace_us, cfg.t_cm_us, cfg.t_end_us},
      lost_params_(lost_params(cfg)),
      misassoc_count_(cfg.misassoc_count),
      law_(cfg.bw_source, kBwText0Deg),
      pattern_(cfg.pattern, cfg.angle_arg, cfg.pattern_norm, cfg.geo.site, 0, cfg.pattern_params) {
  tg_.reserve(cfg_.targets.size());
  for (const EvalTargetInfo& info : cfg_.targets) {
    const world::Lifetime life = targets_.lifetime(info.id);
    const world::TruthState s = targets_.query(info.id, life.t_spawn_us);
    tg_.push_back(std::make_unique<TargetRt>(TargetRt{info, life, static_cast<rec::TargetClass>(s.cls), s.rcs_mean_m2,
                                                      TargetJudge(info.id, judge_params_, *this)}));
  }
}

Evaluator::~Evaluator() = default;

void Evaluator::eval_event(const rec::EvalEventRec& ev) { out_.event(ev); }

Evaluator::TargetRt* Evaluator::target(world::TargetId i) {
  const auto it = std::lower_bound(tg_.begin(), tg_.end(), i,
                                   [](const std::unique_ptr<TargetRt>& g, world::TargetId v) { return g->info.id < v; });
  return it != tg_.end() && (*it)->info.id == i ? it->get() : nullptr;
}
const Evaluator::TargetRt* Evaluator::target(world::TargetId i) const {
  return const_cast<Evaluator*>(this)->target(i);
}
Evaluator::TrackRt* Evaluator::track(TrackId c) {
  return c >= 1 && c <= tr_.size() && tr_[c - 1] ? tr_[c - 1].get() : nullptr;
}
const Evaluator::TrackRt* Evaluator::track(TrackId c) const { return const_cast<Evaluator*>(this)->track(c); }

std::optional<world::TruthStateEnu> Evaluator::truth(const TargetRt& g, Time t) const {
  if (t < g.life.t_spawn_us || t >= g.life.t_stop_us) return std::nullopt;
  return targets_.query_enu(g.info.id, t);
}

const PredictResult* Evaluator::predicted(TrackId c, Time t) {
  TrackRt* tr = track(c);
  if (tr == nullptr || !tr->live) return nullptr;
  if (tr->pred_call != call_ || tr->pred_t != t) {
    tr->pred_call = call_;
    tr->pred_t = t;
    tr->pred = predict_live(c, t);
  }
  return &tr->pred;
}

// CH11 11.0.3: a live track (TRACK_INIT record up to check_at_termination) without an OK prediction or an acceleration
// estimate is an implementation fault; the run ends with E-RES INTERNAL, source EVALUATOR.
PredictResult Evaluator::predict_live(TrackId c, Time t) const {
  const std::optional<PredictResult> res = predict_.predict(c, t);
  if (!res || res->status != PlanStatus::OK)
    core::abort_run_from(core::Source::EVALUATOR, core::ErrorClass::RES, now_, "INTERNAL",
                         "evaluator: no prediction of live track {} at {}", c, t);
  return *res;
}

Vec<3> Evaluator::accel_live(TrackId c, Time t) const {
  const std::optional<Vec<3>> res = predict_.accel(c, t);
  if (!res)
    core::abort_run_from(core::Source::EVALUATOR, core::ErrorClass::RES, now_, "INTERNAL",
                         "evaluator: no acceleration estimate of live track {} at {}", c, t);
  return *res;
}

geo::Coverage Evaluator::coverage(const Vec<3>& p) const { return geo::coverage(cfg_.geo, p, cfg_.tau_e_s, 0.0); }

LostResult Evaluator::judge_lost(TrackRt& tr, Time t, const Vec<3>& truth_p, const Vec<3>& est_p) {
  const LostResult r = classify(angle_errors(cfg_.geo.site, truth_p, est_p, law_), lost_params_);
  if (r.err.r_min && !tr.warned_rmin) {
    tr.warned_rmin = true;
    out_.warn("W-EVLRMIN", t, tr.bound, tr.id);
  }
  if (r.err.clamped && !tr.warned_clamp) {
    tr.warned_clamp = true;
    out_.warn("W-EVLBWCLAMP", t, tr.bound, tr.id);
  }
  return r;
}

// V of EQ-11-014 at an instant of T^V_c (EQ-11-016): the grid instants, look starts and the deletion of the primary.
// No coverage test precedes these instants; a truth within 1 m of the site gives V false and no lost test (CH11 11.4
// domain), so the evaluator raises no E-NUM.
bool Evaluator::visible(TrackRt& tr, Time t, const Vec<3>& truth_p, const Vec<3>& est_p) {
  return !near_site(truth_p) && judge_lost(tr, t, truth_p, est_p).visible;
}

double Evaluator::a_dag_norm(const world::TruthStateEnu& s) const {
  return std::sqrt(sq_norm(s.a_enu_mps2));   // a-dagger = a (EQ-11-022)
}

std::array<bool, kMaxManeuverThresholds> Evaluator::maneuver(TargetRt& g, Time t, double norm_t) {
  std::array<bool, kMaxManeuverThresholds> f{};
  const std::size_t n = std::min(cfg_.maneuver_thr_mps2.size(), kMaxManeuverThresholds);
  for (std::size_t k = 0; k < n; ++k) {   // EQ-11-022
    const double th = cfg_.maneuver_thr_mps2[k];
    f[k] = norm_t > th;
    if (f[k] || cfg_.maneuver_hold_us <= 0) continue;
    const Time lo = t - cfg_.maneuver_hold_us;   // grid instants tau in [t - h_M, t]
    for (Time tau = core::grid_ceil(lo < 0 ? 0 : lo, 0, kEvalGridUs); tau <= t;
         tau = core::time_add_or_abort(tau, kEvalGridUs, now_)) {
      auto it = g.man_norm.find(tau);
      if (it == g.man_norm.end()) {
        const std::optional<world::TruthStateEnu> s = truth(g, tau);
        it = g.man_norm.emplace(tau, s ? a_dag_norm(*s) : 0.0).first;
      }
      if (it->second > th) {
        f[k] = true;
        break;
      }
    }
  }
  return f;
}

bool Evaluator::close_target(world::TargetId bound, Time t_s, const DwellAim& aim) const {
  const LookCell cell =
      look_cell(cfg_.geo.site, aim.r_hat_m, aim.b_hat_rad, aim.e_hat_rad, lost_params_.vis_range_m, law_);
  geo::GeoConfig look_geo = cfg_.geo;
  look_geo.td_s = to_seconds(aim.dwell_us);   // the receive window of this look
  for (const std::unique_ptr<TargetRt>& g : tg_) {
    if (g->info.id == bound) continue;
    const std::optional<world::TruthStateEnu> s = truth(*g, t_s);
    if (!s) continue;
    // The range condition of the cell alone excludes most targets.
    if (std::fabs(slant_range(s->p_enu_m) - cell.r_hat_m) > cell.gate_half_m) continue;
    // chi_j(t_s) before the angles: a truth within 1 m of the site is outside the coverage and has no direction
    // (CH04 4.5.3).
    if (geo::coverage(look_geo, s->p_enu_m, cfg_.tau_e_s, 0.0).inside && in_look_cell(cfg_.geo.site, s->p_enu_m, cell))
      return true;
  }
  return false;
}

void Evaluator::observe_visibility(TargetRt& g, Time t, bool v) {
  if (v) g.vis_run = -1;
  else if (g.vis_run < 0) g.vis_run = t;
}

// ---------------------------------------------------------------------------------------------------------------------
// Call entry: pending work that is due before this call.

void Evaluator::begin_call(Time now) {
  now_ = now;
  ++call_;
}

void Evaluator::enter(Time now, bool apply_same_us) {
  begin_call(now);
  flush_updates();
  apply_prepoints(now, apply_same_us);
}

void Evaluator::apply_prepoints(Time limit, bool inclusive) {
  // CH11 11.3: calls that advance evaluation apply overdue checks on entry. TRACK_UPDATE leaves other
  // tracks' pending updates in place. on_sidecar, on_clamp, DEFER and ADMIT do not advance evaluation.
  // Apply checks due at the current instant after the grid tick or at dispatch in check_before_pointing.
  // With t_sw = 0 this includes the new look. At T_end only END is judged (EQ-11-006).
  std::size_t k = 0;
  while (k < prepoints_.size()) {
    const PendingPrepoint p = prepoints_[k];
    if (p.t_s < limit || (inclusive && p.t_s == limit)) {
      prepoints_.erase(prepoints_.begin() + static_cast<std::ptrdiff_t>(k));
      apply_prepoint(p);
    } else {
      ++k;
    }
  }
}

void Evaluator::apply_prepoint(const PendingPrepoint& p) {
  TargetRt* g = target(p.i);
  TrackRt* tr = track(p.c);
  if (g == nullptr || tr == nullptr) return;
  if (p.instant) {
    const bool judged = p.in_cov && p.has_f1 && g->judge.primary() == p.c &&
                        g->judge.wants_estimate(p.t_s, InstantKind::PREPOINT, p.c);
    const Time now = now_ > p.t_s ? now_ : p.t_s;
    g->judge.instant(Instant{p.t_s, now, InstantKind::PREPOINT, p.c, R{}, p.in_cov, p.cov, p.has_f1 ? &p.f1 : nullptr});
    if (tr->look && tr->look->t_s == p.t_s && judged) tr->look->pre_ok = !p.f1.lost;
  }
  // EQ-11-016: t_s in T^V_c while the track is the live primary (an end before t_s froze t_vis already).
  if (tr->live && g->judge.primary() == p.c) observe_visibility(*g, p.t_s, p.visible);
}

void Evaluator::flush_updates() {
  for (const std::unique_ptr<TrackRt>& tr : tr_)
    if (tr && tr->pending) flush_update(*tr);
}

// One updated look of track c (11.0.3): the accuracy sample of EQ-11-019 / EQ-11-021 for a primary track, and the
// UPDATE judgement of POST-UPDATE.
void Evaluator::flush_update(TrackRt& tr) {
  const TrackRt::Pending u = std::move(*tr.pending);
  tr.pending.reset();
  TargetRt* g = target(tr.bound);
  if (g == nullptr || g->judge.primary() != tr.id || u.proc_us <= g->judge.t_conf()) return;
  const std::optional<world::TruthStateEnu> s = truth(*g, u.t_post);
  if (!s) return;
  if (cfg_.sample == SampleVariant::POST_UPDATE) {
    const geo::Coverage cov = coverage(s->p_enu_m);
    std::optional<LostResult> f1;
    if (cov.inside && g->judge.wants_estimate(u.t_post, InstantKind::UPDATE, tr.id))
      f1 = judge_lost(tr, u.proc_us, s->p_enu_m, pos_of(u.x));
    g->judge.instant(Instant{u.t_post, u.proc_us, InstantKind::UPDATE, tr.id, R{}, cov.inside,
                             cov_reason_of(cov.reason), f1 ? &*f1 : nullptr});
  }
  UpdateSample smp{};
  smp.t_l = u.t_post;
  smp.proc_us = u.proc_us;
  smp.e_p = diff(pos_of(u.x), s->p_enu_m);
  smp.e_v = diff(vel_of(u.x), s->v_enu_mps);
  const Vec<3>& ad = s->a_enu_mps2;   // a-dagger = a (EQ-11-022)
  // The mode-implied acceleration queried in the processing of the look's last update (EQ-11-019).
  smp.e_a = diff(u.accel, ad);
  smp.man = maneuver(*g, u.t_post, std::sqrt(sq_norm(ad)));
  const Nees n = nees(smp.e_p, smp.e_v, u.p);
  smp.nees_ok = n.ok;
  smp.nees3 = n.eta3 / 3.0;
  smp.nees6 = n.eta6 / 6.0;
  // W-NEESPD once per track and posterior time: the metric sample and the looks.csv NEES use the same posterior (11.6).
  if (!n.ok && tr.neespd_t_post != u.t_post) {
    tr.neespd_t_post = u.t_post;
    out_.warn("W-NEESPD", u.proc_us, tr.bound, tr.id);
  }
  smp.nis = u.nis;
  g->upd.push_back(std::move(smp));
}

// ---------------------------------------------------------------------------------------------------------------------
// IEvaluator inputs.

void Evaluator::on_truth_spawn(world::TargetId, Time t) {
  // Targets are registered at construction (every scenario target); TRUTH_SPAWN changes no evaluator state.
  enter(t, false);
}

void Evaluator::on_cue(const world::CueEvent& ev) {
  enter(ev.t_us, false);
  cue_target_[ev.cue.cue_id] = ev.target;
  TargetRt* g = target(ev.target);
  if (g == nullptr) return;
  const std::optional<world::TruthStateEnu> s = truth(*g, ev.t_us);
  const bool in = s && coverage(s->p_enu_m).inside;
  if (!g->judge.cue(ev.t_us, in)) out_.warn("W-CUEOUTCOV", ev.t_us, ev.target, 0);
}

void Evaluator::on_sidecar(const world::TruthSidecar& s) {
  for (const world::TruthDet& d : s.det) {
    if (d.id == 0) continue;
    if (provenance_.size() < d.id) provenance_.resize(static_cast<std::size_t>(d.id), world::kNoTarget);
    provenance_[static_cast<std::size_t>(d.id - 1)] = d.provenance;
  }
  if (norow_) {   // EQ-11-020: the look's first dwell has no row of the target (n_norow)
    bool row = false;
    for (const world::TruthRow& r : s.rows)
      if (r.key.idx == 0 && r.target == norow_->target) row = true;
    if (TargetRt* g = target(norow_->target); g != nullptr && norow_->sample < g->pts.size())
      g->pts[norow_->sample].norow = !row;
    norow_.reset();
  }
}

void Evaluator::close_exposure(TargetRt& g, Time t, rec::OutReason why) {
  if (g.judge.exposure_end(t, why) == rec::Sub::NO_CUE) out_.warn("W-UNCUED", t, g.info.id, 0);
}

void Evaluator::on_eval_tick(Time t) {
  enter(t, false);
  if (t >= cfg_.t_end_us) return;   // T_end flushes updates and applies overdue checks but takes no grid sample (11.3)
  ++n_grid_ticks_;
  // (1) target loop in TargetId order: coverage entry, GRID instant, coverage end, GRACE hold decision.
  for (const std::unique_ptr<TargetRt>& gp : tg_) {
    TargetRt& g = *gp;
    TargetJudge& j = g.judge;
    const std::optional<world::TruthStateEnu> s = truth(g, t);
    g.tick_alive = s.has_value();
    if (s) g.tick_truth = *s;
    if (s && !j.exposure_ended()) {
      const geo::Coverage cov = coverage(s->p_enu_m);
      const rec::CovReason tok = cov_reason_of(cov.reason);
      if (j.state() == JudgeState::PRE && cov.inside) j.coverage_entry(t);
      if (j.is_open()) {
        std::optional<LostResult> f1;
        if (cov.inside && j.wants_estimate(t, InstantKind::GRID, 0))
          if (const PredictResult* x = predicted(j.primary(), t))
            f1 = judge_lost(*track(j.primary()), t, s->p_enu_m, pos_of(x->x_pred));
        j.instant(Instant{t, t, InstantKind::GRID, 0, R{}, cov.inside, tok, f1 ? &*f1 : nullptr});
      }
      if (j.t_in() >= 0 && t > j.t_in() && !cov.inside) close_exposure(g, t, out_reason_of(tok));
      if (j.t_in() >= 0 && t >= j.t_in() && !j.exposure_ended()) {   // EQ-11-056 on G n [t_in, t_out^G)
        ++g.n_grid_cov;
        if (low_elevation(geo::enu_to_rbe(cfg_.geo.site, s->p_enu_m).e_rad, cfg_.geo.site.tilt_rad, law_))
          ++g.n_lowelev;
      }
    }
    j.hold_tick(t);
    // V on the grid instants of the primary track while it lives (EQ-11-016 T^V_c), after the target closed too.
    if (s && j.primary() != 0) {
      TrackRt* tr = track(j.primary());
      if (tr != nullptr && tr->live && t >= tr->t_conf)
        if (const PredictResult* x = predicted(j.primary(), t))
          observe_visibility(g, t, visible(*tr, t, s->p_enu_m, pos_of(x->x_pred)));
    }
  }
  // Y(t) after the target loop: targets inside the coverage layer's evaluation interval.
  std::vector<TargetRt*> y;
  for (const std::unique_ptr<TargetRt>& g : tg_)
    if (g->judge.t_in() >= 0 && !g->judge.exposure_ended() && g->tick_alive) y.push_back(g.get());
  // (2) swap counting (Algorithm 11.2), tracks in TrackId order. d_N is never below its range term (EQ-11-013), and a
  // track is assigned only to a target with d_N < A_th, so a target whose range term reaches A_th is left out. Two
  // targets are always compared: the assigned one, because its d_N decides divergence, and the first of Y(t), because
  // the comparison also gives the once-per-track warnings of the estimate.
  std::vector<double> y_range;
  y_range.reserve(y.size());
  for (const TargetRt* g : y) y_range.push_back(slant_range(g->tick_truth.p_enu_m));
  std::vector<SwapCandidate> cand;
  for (const TrackId c : confirmed_live_) {
    const PredictResult* x = predicted(c, t);
    if (x == nullptr) continue;
    TrackRt& tr = *track(c);
    const Vec<3> est_p = pos_of(x->x_pred);
    const double r_hat = slant_range(est_p);
    cand.clear();
    for (std::size_t k = 0; k < y.size(); ++k) {
      const TargetRt& g = *y[k];
      if (k > 0 && g.info.id != tr.swap.a &&
          std::fabs(y_range[k] - r_hat) / lost_params_.range_crit_m >= cfg_.assign_thr)
        continue;
      cand.push_back(SwapCandidate{g.info.id, judge_lost(tr, t, g.tick_truth.p_enu_m, est_p).dn});
    }
    const SwapStep st = tam_swap_step(tr.swap, cand, cfg_.assign_thr, cfg_.diverge_thr);
    if (st.swapped) {
      rec::EvalEventRec ev{};
      ev.t_us = t;
      ev.t_evt_us = t;
      ev.kind = rec::EvalKind::EVAL_SWAP;
      ev.target_id = st.from;
      ev.track_id = c;
      ev.swap_to = st.to;
      out_.event(ev);
    }
  }
  // (3) grid accuracy samples of OPEN targets (EQ-11-052, EQ-11-053).
  for (const std::unique_ptr<TargetRt>& gp : tg_) {
    TargetRt& g = *gp;
    const TargetJudge& j = g.judge;
    if (!j.is_open() || j.primary() == 0 || t < j.t_a() || !g.tick_alive) continue;
    const PredictResult* x = predicted(j.primary(), t);
    if (x == nullptr) continue;   // the primary has ended
    const Vec<3> ah = accel_live(j.primary(), t);
    const world::TruthStateEnu& s = g.tick_truth;
    const Vec<3>& ad = s.a_enu_mps2;   // a-dagger = a (EQ-11-022)
    GridSample gs{};
    gs.t = t;
    gs.track = j.primary();
    gs.e2_pos = sq_norm(diff(pos_of(x->x_pred), s.p_enu_m));
    gs.e2_vel = sq_norm(diff(vel_of(x->x_pred), s.v_enu_mps));
    gs.e2_acc = sq_norm(diff(ah, ad));
    gs.a_hat_norm = std::sqrt(sq_norm(ah));
    gs.kappa1 = !cfg_.maneuver_thr_mps2.empty() && maneuver(g, t, std::sqrt(sq_norm(ad)))[0];
    g.grid.push_back(gs);
  }
  // (4) GOSPA (EQ-11-038).
  if (cfg_.gospa_enable) {
    std::vector<Vec<3>> xs, ys;
    for (const TrackId c : confirmed_live_)
      if (const PredictResult* x = predicted(c, t)) xs.push_back(pos_of(x->x_pred));
    for (const TargetRt* g : y) ys.push_back(g->tick_truth.p_enu_m);
    GospaValue gv{};
    core::require_ok(gospa(xs, ys, cfg_.gospa_c_m, gv, munkres_ws_), "gospa", t, core::Source::EVALUATOR);
    out_.gospa_row(t, gv);
    gospa_sum_[0] = gospa_sum_[0] + gv.gospa;
    gospa_sum_[1] = gospa_sum_[1] + gv.loc;
    gospa_sum_[2] = gospa_sum_[2] + gv.miss;
    gospa_sum_[3] = gospa_sum_[3] + gv.false_;
  }
  apply_prepoints(t, true);
}

// Called for every look whose job has a track (TRACK, INIT, CONFIRM): every such look
// gets the aim columns of looks.csv (CH12 12.5.2). Only an own TRACK look of the primary confirmed track is judged,
// sampled and warned about (CH11 11.0.3).
void Evaluator::check_before_pointing(TrackId c, Time t0, const PredictResult& x, const DwellAim& aim) {
  enter(t0, true);
  TrackRt* tr = track(c);
  if (tr == nullptr) return;
  const Time t_s = core::time_add_or_abort(t0, cfg_.t_sw_us, t0);
  TrackRt::Look look{t0, t_s, false, {}, {}, std::nullopt, false, {}, close_target(tr->bound, t_s, aim)};
  // EQ-11-008: the combined prediction at t_s, independent of the pointing variant.
  if (cfg_.pointing == PointingVariant::LOOK_START) {
    if (x.status == PlanStatus::OK) {
      look.has_est = true;
      look.est_p = pos_of(x.x_pred);
      look.est_v = vel_of(x.x_pred);
    }
  } else if (tr->live) {
    const PredictResult p = predict_live(c, t_s);
    look.has_est = true;
    look.est_p = pos_of(p.x_pred);
    look.est_v = vel_of(p.x_pred);
  }
  TargetRt* g = target(tr->bound);
  const std::optional<world::TruthStateEnu> s = g != nullptr ? truth(*g, t_s) : std::nullopt;
  // No coverage test precedes the pointing error of EQ-11-020; a truth within 1 m of the site gives no pointing error
  // and no sample (CH11 11.4 domain).
  const bool truth_far = s && !near_site(s->p_enu_m);
  if (truth_far) {
    look.has_pe = true;
    look.pe = pointing_error(cfg_.geo.site, s->p_enu_m, aim.r_hat_m, aim.b_hat_rad, aim.e_hat_rad, law_, pattern_);
  }
  tr->look = look;
  // The call has no job-kind argument: an own look of a confirmed track is a TRACK look, host INIT and CONFIRM looks
  // address unconfirmed tracks (CH11 11.0.3, CH08 MDL-RRM-HOSTJOB-v1).
  if (g == nullptr || !s || !tr->confirmed || g->judge.primary() != c) return;
  if (look.has_pe) {
    if (look.pe.clamped && !tr->warned_clamp) {
      tr->warned_clamp = true;
      out_.warn("W-EVLBWCLAMP", t0, tr->bound, c);
    }
    g->pts.push_back(PointingSample{t_s, look.pe.eps_r_m, look.pe.eps_x_m, look.pe.nu, look.pe.ploss_db, false});
    norow_ = NorowPending{g->info.id, g->pts.size() - 1};
  }
  if (look.has_est) {   // the PREPOINT instant and the V of t_s, applied at t_s (PendingPrepoint)
    const geo::Coverage cov = coverage(s->p_enu_m);
    PendingPrepoint p{t_s, c, g->info.id, cfg_.sample == SampleVariant::GRID_PREDWELL_EVENT && !cfg_.prepoint_off,
                      cov.inside, cov_reason_of(cov.reason), false, false, LostResult{}};
    if (truth_far) {
      p.f1 = judge_lost(*tr, t0, s->p_enu_m, look.est_p);
      p.has_f1 = true;
      p.visible = p.f1.visible;
    }
    prepoints_.push_back(p);
  }
  if (cfg_.t_sw_us == 0) apply_prepoints(t0, true);   // dispatch follows every event of us t0 (CH03 Algorithm 3.3b)
}

void Evaluator::on_track_record(const TrackRecordView& r) {
  if (r.kind != core::TrackRecordKind::TRACK_UPDATE) enter(r.t_us, false);
  switch (r.kind) {
    case core::TrackRecordKind::TRACK_INIT: {
      if (tr_.size() < r.track_id) tr_.resize(r.track_id);
      auto t = std::make_unique<TrackRt>();
      t->id = r.track_id;
      if (r.cause == rec::InitCause::CUE) {   // EQ-11-003 PROVENANCE, CUE-LS: the cue's target
        if (const auto it = cue_target_.find(static_cast<std::uint32_t>(r.source_id)); it != cue_target_.end())
          t->bound = it->second;
      }
      tr_[r.track_id - 1] = std::move(t);
      ++n_tracks_;
      break;
    }
    case core::TrackRecordKind::TRACK_CONFIRM: {
      TrackRt* trk = track(r.track_id);
      if (trk == nullptr) return;
      trk->confirmed = true;
      trk->t_conf = r.t_us;
      confirmed_live_.insert(std::lower_bound(confirmed_live_.begin(), confirmed_live_.end(), trk->id), trk->id);
      if (TargetRt* g = target(trk->bound)) {
        const TrackId before = g->judge.primary();
        g->judge.confirm(trk->id, r.t_us);
        if (before == 0 && g->judge.primary() == trk->id) g->vis_run = -1;
      }
      break;
    }
    case core::TrackRecordKind::TRACK_UPDATE: {
      TrackRt* trk = track(r.track_id);
      if (trk == nullptr) return;
      if (trk->pending && trk->pending->proc_us != r.proc_us) flush_update(*trk);
      begin_call(r.proc_us);
      apply_prepoints(r.proc_us, false);
      if (trk->confirmed && (trk->post.empty() || trk->post.back() < r.t_post_us)) trk->post.push_back(r.t_post_us);
      if (!r.opportunistic) trk->own = TrackRt::Own{r.job_id, r.t_post_us, r.x_upd, r.p_upd};
      TargetRt* g = target(trk->bound);
      // updates.csv columns 51 - 61 (CH12 12.5.4), the binding at row time.
      UpdateTruthCells uc{};
      std::optional<world::TruthStateEnu> s = g != nullptr ? truth(*g, r.t_post_us) : std::nullopt;
      if (g != nullptr) uc.truth_target_id = g->info.id;
      if (s) {
        uc.truth_p = s->p_enu_m;
        uc.truth_v = s->v_enu_mps;
        const Vec<3> ep = diff(pos_of(r.x_upd), s->p_enu_m);
        const Vec<3> ev = diff(vel_of(r.x_upd), s->v_enu_mps);
        uc.est_err_pos_m = std::sqrt(sq_norm(ep));
        uc.est_err_vel_mps = std::sqrt(sq_norm(ev));
        const Nees n = nees(ep, ev, r.p_upd);
        if (n.ok) {
          uc.nees3 = n.eta3;
          uc.nees6 = n.eta6;
        }
      }
      // An ACQUIRE least-squares fix (ls_fix) has no updates.csv row (CH12 12.5.4): no columns are sent for it.
      if (!r.ls_fix) out_.update_part(r.track_id, r.det_ids.empty() ? DetectionId{0} : r.det_ids[0], uc);
      if (g != nullptr && g->judge.primary() == trk->id) {
        // PREUPDATE (EQ-11-006): an update from a look that is not c's own TRACK look, before its MISASSOC count.
        if (r.opportunistic && cfg_.sample == SampleVariant::GRID_PREDWELL_EVENT && s) {
          const geo::Coverage cov = coverage(s->p_enu_m);
          std::optional<LostResult> f1;
          if (cov.inside && g->judge.wants_estimate(r.t_post_us, InstantKind::PREUPDATE, trk->id))
            f1 = judge_lost(*trk, r.proc_us, s->p_enu_m, r.x_pre_pos);
          g->judge.instant(Instant{r.t_post_us, r.proc_us, InstantKind::PREUPDATE, trk->id, R{}, cov.inside,
                                   cov_reason_of(cov.reason), f1 ? &*f1 : nullptr});
        }
        bool external = false;   // EQ-11-004: a detection whose provenance is not pi(c); false alarms count
        for (const DetectionId d : r.det_ids) {
          const world::TargetId p =
              d >= 1 && d <= provenance_.size() ? provenance_[static_cast<std::size_t>(d - 1)] : world::kNoTarget;
          if (p != trk->bound) external = true;
        }
        g->judge.update_source(r.t_post_us, r.proc_us, external, misassoc_count_);
      }
      if (!trk->pending) trk->pending = TrackRt::Pending{r.proc_us, r.t_post_us, r.x_upd, r.p_upd, Vec<3>{}, {}};
      TrackRt::Pending& pg = *trk->pending;
      pg.t_post = r.t_post_us;
      pg.x = r.x_upd;
      pg.p = r.p_upd;
      pg.accel = accel_live(trk->id, r.t_post_us);
      pg.nis.push_back(r.d2 / static_cast<double>(r.m_dim));
      break;
    }
  }
}

void Evaluator::check_at_termination(TrackId c, Time t, TerminationReason why) {
  enter(t, false);
  TrackRt* tr = track(c);
  if (tr == nullptr) return;
  TargetRt* g = target(tr->bound);
  if (g != nullptr) {
    TargetJudge& j = g->judge;
    const bool was_primary = j.primary() == c;
    // A termination at us T_end is classified with the state of query(i, T_end) and recorded as "not deleted"
    // (CH11 11.5.1 T_end rule, EQ-11-016).
    const bool need_truth = j.is_open();
    const std::optional<world::TruthStateEnu> s =
        need_truth ? std::optional<world::TruthStateEnu>(targets_.query_enu(g->info.id, t)) : std::nullopt;
    std::optional<LostResult> f1;
    geo::Coverage cov{true, geo::CoverageReason::None};
    if (s) {
      cov = coverage(s->p_enu_m);
      if (cov.inside && j.wants_estimate(t, InstantKind::TERM, c))
        if (const PredictResult* x = predicted(c, t)) f1 = judge_lost(*tr, t, s->p_enu_m, pos_of(x->x_pred));
    }
    j.instant(Instant{t, t, InstantKind::TERM, c, why, cov.inside, cov_reason_of(cov.reason), f1 ? &*f1 : nullptr});
    if (was_primary) {   // the primary track ended (EQ-11-016)
      g->t_del = t;
      g->del_reason = why;
      if (t < g->life.t_stop_us) {
        const std::optional<world::TruthStateEnu> st = truth(*g, t);
        const PredictResult* x = predicted(c, t);
        if (st && x != nullptr) observe_visibility(*g, t, visible(*tr, t, st->p_enu_m, pos_of(x->x_pred)));
        g->t_vis = g->vis_run;
      }
    }
  }
  tr->live = false;
  tr->t_end = t;
  tr->end_reason = why;
  // Never admitted: refused by L3 at the confirmation, or ended (by a later rejection or by the tracker) while its
  // admission was deferred.
  tr->l3_rejected = (why == R::REJECT && tr->confirmed && t == tr->t_conf) || tr->deferred;
  const auto it = std::lower_bound(confirmed_live_.begin(), confirmed_live_.end(), c);
  if (it != confirmed_live_.end() && *it == c) confirmed_live_.erase(it);
}

void Evaluator::on_job_record(const JobRecordView& j) {
  enter(j.t_state_us, false);
  job_index_[j.job_id] = jobs_.size();
  jobs_.push_back(j);
  // Metric 88 counts a completed TRACK look if another target was in its beam and range gate. The test at dispatch
  // uses truth at the start of the first dwell, t0 + t_sw (CH11 11.10.10).
  if (j.kind == JobKind::TRACK && j.state == JobState::DONE) {
    const TrackRt* tr = track(j.track_id);
    if (tr != nullptr && tr->look && tr->look->t0 == j.start_us && tr->look->close) ++n_close_looks_;
  }
}

void Evaluator::on_policy_action(TrackId c, Time t, PolicyAction a) {
  // CH11 11.0.3: a policy action neither decides a cause nor is counted; the cause comes from the termination reason
  // (SHED, REJECT) of the same processing through check_at_termination.
  // DEFER and ADMIT bound the time in which a confirmed track waits for its admission: a track that ends inside it,
  // or is still inside it at T_end, was never admitted (TrackSpan::l3_rejected). They only set the mark: the
  // evaluation does not advance here, so the time of an admission decision appears in no evaluation record.
  if (a == PolicyAction::DEFER || a == PolicyAction::ADMIT) {
    if (TrackRt* tr = track(c)) tr->deferred = a == PolicyAction::DEFER;
    return;
  }
  enter(t, false);
}

void Evaluator::on_stop(core::StopKind kind, Time start_us, Time end_us) {
  enter(start_us, false);
  stops_.push_back(StopSpan{kind, start_us, end_us});
}

void Evaluator::on_reserved_block(std::uint64_t block, Time start_us, Time end_us) {
  enter(start_us, false);
  blocks_.push_back(BlockSpan{block, start_us, end_us});
}

void Evaluator::on_clamp(JobId job, Time release_req_us, Time release_us) {
  clamps_.push_back(ClampRec{job, release_req_us, release_us});
}

void Evaluator::on_decision(std::uint16_t, std::uint16_t, Time t) {
  enter(t, false);
  ++n_decisions_;
}

void Evaluator::on_truth_end(world::TargetId i, Time t, world::TruthEndReason) {
  enter(t, false);
  TargetRt* g = target(i);
  if (g == nullptr) return;
  g->end_reason = rec::TruthEndReason::DECLARED_END;
  if (!g->judge.exposure_ended()) close_exposure(*g, t, rec::OutReason::TRUTH_END);
}

void Evaluator::on_scenario_end(Time t_end) {
  enter(t_end, false);
  prepoints_.clear();   // look starts at or after T_end: no judgement instant (EQ-11-006, END decides at T_end)
  for (const std::unique_ptr<TargetRt>& gp : tg_) {
    TargetRt& g = *gp;
    if (g.end_reason == rec::TruthEndReason::NONE) g.end_reason = rec::TruthEndReason::SCENARIO_END;
    if (g.judge.exposure_ended()) continue;
    TargetJudge& j = g.judge;
    if (j.is_open() && j.primary() != 0) {   // END: truth = query(i, T_end), the frozen state if t_end,i = T_end
      const world::TruthStateEnu s = targets_.query_enu(g.info.id, t_end);
      const geo::Coverage cov = coverage(s.p_enu_m);
      std::optional<LostResult> f1;
      if (cov.inside && j.wants_estimate(t_end, InstantKind::END, 0))
        if (const PredictResult* x = predicted(j.primary(), t_end))
          f1 = judge_lost(*track(j.primary()), t_end, s.p_enu_m, pos_of(x->x_pred));
      j.instant(Instant{t_end, t_end, InstantKind::END, 0, R{}, cov.inside, cov_reason_of(cov.reason),
                        f1 ? &*f1 : nullptr});
    }
    close_exposure(g, t_end, rec::OutReason::SCENARIO_END);
  }
}

// looks.csv columns 98 - 125 (CH12 12.5.2): the binding, the F1 state and the truth at the row time.
void Evaluator::fill_look_row(JobId job, TrackId c, Time now) {
  enter(now, false);
  LookTruthCells cells{};
  const std::size_t n_thr = std::min(cfg_.maneuver_thr_mps2.size(), kMaxManeuverThresholds);
  TrackRt* tr = track(c);
  TargetRt* g = tr != nullptr ? target(tr->bound) : nullptr;
  const auto ji = job_index_.find(job);
  if (g != nullptr) {
    cells.truth_target_id = g->info.id;
    cells.f1_lost = g->judge.t_f1() >= 0;
  }
  if (g != nullptr && ji != job_index_.end() && jobs_[ji->second].state == JobState::DONE) {
    const JobRecordView& jr = jobs_[ji->second];
    const Time aim_t = core::time_add_or_abort(jr.start_us, cfg_.t_sw_us, now);
    const TrackRt::Look* look = tr->look && tr->look->t0 == jr.start_us ? &*tr->look : nullptr;
    if (look != nullptr && look->has_pe) {
      const PointingError& pe = look->pe;
      cells.truth_aim_r_m = pe.truth_r_m;
      cells.truth_aim_b_rad = pe.truth_b_rad;
      cells.truth_aim_e_rad = pe.truth_e_rad;
      cells.aim_err_r_m = pe.eps_r_m;
      cells.aim_err_b_rad = pe.eps_b_rad;
      cells.aim_err_e_rad = pe.eps_e_rad;
      cells.aim_err_cross_m = pe.eps_x_m;
      cells.aim_err_b_bw = pe.nu_b;
      cells.aim_err_e_bw = pe.nu_e;
    }
    if (look != nullptr) cells.f1_pre_ok = look->pre_ok;
    // A look that starts the filter retains the least-squares fix of the same job. Compare at the fix time,
    // as for an own update. Without either, compare at the first dwell start (CH12 12.5.3).
    const bool post = tr->own && tr->own->job == job;
    const Time t_e = post ? tr->own->t_post : aim_t;
    std::optional<Vec<3>> est_p, est_v;
    if (post) {
      est_p = pos_of(tr->own->x);
      est_v = vel_of(tr->own->x);
    } else if (look != nullptr && look->has_est) {
      est_p = look->est_p;
      est_v = look->est_v;
    }
    cells.truth_t_us = t_e;
    if (const std::optional<world::TruthStateEnu> s = truth(*g, t_e)) {
      cells.truth_p = s->p_enu_m;
      cells.truth_v = s->v_enu_mps;
      const double an = a_dag_norm(*s);
      cells.truth_a_mps2 = an;
      const std::array<bool, kMaxManeuverThresholds> man = maneuver(*g, t_e, an);
      for (std::size_t k = 0; k < n_thr; ++k) cells.man[k] = man[k];
      if (est_p) {
        const Vec<3> ep = diff(*est_p, s->p_enu_m);
        const Vec<3> ev = diff(*est_v, s->v_enu_mps);
        cells.est_err_pos_m = std::sqrt(sq_norm(ep));
        cells.est_err_vel_mps = std::sqrt(sq_norm(ev));
        if (post) {
          tr->sse_err_pos = tr->sse_err_pos + sq_norm(ep);
          tr->sse_err_vel = tr->sse_err_vel + sq_norm(ev);
          ++tr->n_err;
          const Nees n = nees(ep, ev, tr->own->p);
          if (n.ok) {
            cells.nees3 = n.eta3;
            cells.nees6 = n.eta6;
          } else if (tr->neespd_t_post != tr->own->t_post) {
            tr->neespd_t_post = tr->own->t_post;
            out_.warn("W-NEESPD", now, g->info.id, c);
          }
        }
      }
    }
  }
  out_.look_part(job, c, cells, n_thr);
}

// ---------------------------------------------------------------------------------------------------------------------
// Run end.

void Evaluator::build_results() {
  const Time t_end = cfg_.t_end_us;
  // Operation order of EQ-11-016 and EQ-11-034: the look energy is k_J x (P_t x tau_e(w)) in binary64, added in
  // look-start order from 0.0; the radar time is the exact integer sum of k_J t_d in us, converted to seconds once.
  const double e_dwell = cfg_.pt_w * cfg_.tau_e_s;   // E_d = P_t tau_e(w), EQ-06-076
  const std::size_t n_thr = std::min(cfg_.maneuver_thr_mps2.size(), kMaxManeuverThresholds);

  // Executed looks per track in start order (cost, waste, intervals).
  std::map<TrackId, std::vector<const JobRecordView*>> done;
  for (const JobRecordView& j : jobs_)
    if (j.state == JobState::DONE && j.track_id != 0) done[j.track_id].push_back(&j);
  for (auto& [c, v] : done)
    std::stable_sort(v.begin(), v.end(), [](const JobRecordView* lhs, const JobRecordView* rhs) {
      return lhs->start_us < rhs->start_us;
    });

  results_.clear();
  results_.reserve(tg_.size());
  for (const std::unique_ptr<TargetRt>& gp : tg_) {
    const TargetRt& g = *gp;
    const TargetJudge& j = g.judge;
    const Closure& cl = j.closure();
    TargetResult r{};
    r.target_id = g.info.id;
    r.cls = g.cls;
    r.class_id = g.info.class_id;
    r.weight = g.info.weight;
    r.decl_waveform = cfg_.waveform_id;
    r.rcs_mean_m2 = g.rcs_spawn;
    r.t_spawn_us = g.life.t_spawn_us;
    const Time t_life = std::min(g.life.t_stop_us, t_end);   // min(t_end,i, T_end)
    r.t_end_us = t_life;
    r.end_reason = g.end_reason;
    r.t_cue_us = j.t_cue();
    r.t_in_us = j.t_in();
    r.t_out_g_us = j.t_out();
    r.out_reason = j.out_reason();
    r.state = cl.state == JudgeState::FAILED     ? rec::EvalState::FAILED
              : cl.state == JudgeState::CENSORED ? rec::EvalState::CENSORED
              : cl.state == JudgeState::EXCLUDED ? rec::EvalState::EXCLUDED
                                                 : rec::EvalState::NONE;
    r.cause = cl.cause;
    r.sub = cl.sub;
    r.sub_cov = cl.sub_cov;
    r.t_evt_us = cl.t_evt_us;
    r.primary_track_id = j.primary();
    r.t_conf_us = j.t_conf();
    r.t_mis_us = j.t_mis();
    r.t_f1_us = j.t_f1();
    r.t_ref_us = j.t_ref();
    r.covexit_residual_us = j.covexit_residual();
    r.n_grid_cov = g.n_grid_cov;
    r.n_lowelev = g.n_lowelev;
    const TrackRt* prim = track(j.primary());
    if (prim != nullptr) r.n_swap = prim->swap.swaps;
    // EQ-11-016: a primary-track end at or after min(T_end, t_end,i) is "not deleted".
    const bool deleted = prim != nullptr && g.t_del >= 0 && g.t_del < t_life;
    if (deleted) {
      r.t_del_us = g.t_del;
      r.del_reason = end_code(g.del_reason);
      if (vis_reason(g.del_reason) && g.t_vis >= 0) r.lambda_vis_us = g.t_del - g.t_vis;
    }
    if (r.t_f1_us >= 0) {
      if (deleted) r.lambda_del_us = g.t_del - r.t_f1_us;
      const Time w_end = deleted ? g.t_del : t_life;
      if (const auto it = done.find(j.primary()); it != done.end()) {
        for (const JobRecordView* jr : it->second) {
          if (jr->start_us < r.t_f1_us || jr->start_us >= w_end) continue;
          r.waste_time_us = core::time_add_or_abort(r.waste_time_us, look_time_us(*jr, cfg_, now_), now_);
          r.waste_energy_j = r.waste_energy_j + static_cast<double>(jr->k) * e_dwell;
        }
      }
    }
    const Time t_evt = cl.t_evt_us >= 0 ? cl.t_evt_us : t_end;
    if (j.primary() != 0) r.tc = completeness(j.t_in(), j.t_out(), j.t_conf(), t_evt);
    std::vector<Interval> ivs;
    std::vector<const JobRecordView*> cost_looks;
    for (const std::unique_ptr<TrackRt>& tp : tr_) {
      if (!tp || tp->bound != g.info.id) continue;
      if (tp->confirmed) ivs.push_back(Interval{tp->t_conf, tp->t_end >= 0 ? tp->t_end : t_life});
      if (const auto it = done.find(tp->id); it != done.end())
        for (const JobRecordView* jr : it->second)
          if (jr->kind != JobKind::SEARCH && jr->start_us >= j.t_in() && jr->start_us < j.t_out())
            cost_looks.push_back(jr);
    }
    r.tc_any = completeness_any(j.t_in(), j.t_out(), std::move(ivs));
    if (j.t_in() >= 0) {   // EQ-11-034: looks of every track bound to i, start in [t_in, t_out^G), start order
      std::stable_sort(cost_looks.begin(), cost_looks.end(), [](const JobRecordView* lhs, const JobRecordView* rhs) {
        return lhs->start_us < rhs->start_us;
      });
      Time dwell_us = 0;
      for (const JobRecordView* jr : cost_looks) {
        ++r.n_looks;
        r.energy_j = r.energy_j + static_cast<double>(jr->k) * e_dwell;
        dwell_us = core::time_add_or_abort(dwell_us, core::time_mul_or_abort(jr->k, jr->dwell_us, now_), now_);
      }
      r.radar_time_s = to_seconds(dwell_us);
      r.cost = cost_terms(j.t_out() - j.t_in(), r.n_looks, r.energy_j, r.radar_time_s, cfg_.c1_time_weight_w,
                          cfg_.c2_time_weight_w);
      add_update_samples(r.acc, g.upd, j.t_in(), t_evt, j.t_conf(), n_thr);
      add_pointing_samples(r.acc, g.pts, j.t_in(), t_evt);
    }
    if (j.primary() != 0 && j.t_in() >= 0) {
      for (const JobRecordView& jr : jobs_) {   // EQ-11-025: TRACK jobs of the primary released in [t_a, t_evt)
        if (jr.track_id != j.primary() || jr.kind != JobKind::TRACK) continue;
        if (jr.release_us < j.t_a() || jr.release_us >= t_evt) continue;
        if (deadline_test(jr, jr.deadline_us, t_end).miss) ++r.n_dl_miss;
      }
    }
    results_.push_back(std::move(r));
  }
}

RunEvalSummary Evaluator::finish() {
  enter(cfg_.t_end_us, true);
  build_results();
  const Time t_end = cfg_.t_end_us;
  const std::size_t n_thr = std::min(cfg_.maneuver_thr_mps2.size(), kMaxManeuverThresholds);
  const double a_th1 = cfg_.maneuver_thr_mps2.empty() ? 0.0 : cfg_.maneuver_thr_mps2[0];

  // Grid samples (they need t_a and t_evt), the TARGET records and the targets.csv, grid_err.csv rows.
  std::vector<std::vector<GridSample>> grid_rows(tg_.size());
  for (std::size_t k = 0; k < tg_.size(); ++k) {
    const TargetJudge& j = tg_[k]->judge;
    if (j.primary() == 0 || j.t_in() < 0) continue;
    const Time t_evt = j.closure().t_evt_us >= 0 ? j.closure().t_evt_us : t_end;
    grid_rows[k] = add_grid_samples(results_[k].acc, tg_[k]->grid, j.t_a(), t_evt, a_th1);
  }
  for (std::size_t k = 0; k < results_.size(); ++k) out_.target(results_[k], n_thr);
  for (std::size_t k = 0; k < results_.size(); ++k)
    for (const GridSample& gs : grid_rows[k]) out_.grid_err(results_[k], gs);

  // Run totals.
  RunTotals run;
  run.t_end_us = t_end;
  run.n_tracks = n_tracks_;
  run.n_decisions = n_decisions_;
  for (const JobRecordView& jr : jobs_) {   // metrics 88, 89: the executed TRACK looks, k_J summed exactly in int64
    if (jr.kind != JobKind::TRACK || jr.state != JobState::DONE) continue;
    ++run.n_track_looks;
    run.track_look_dwells += jr.k;
  }
  run.n_close_looks = n_close_looks_;
  struct PrimaryWin {
    TrackId c;
    Time lo, hi;
  };
  std::vector<PrimaryWin> wins;
  for (std::size_t k = 0; k < tg_.size(); ++k) {
    const TargetResult& r = results_[k];
    const TargetJudge& j = tg_[k]->judge;
    if (r.state == rec::EvalState::EXCLUDED || r.state == rec::EvalState::NONE || j.primary() == 0) continue;
    wins.push_back(PrimaryWin{j.primary(), j.t_a(), r.t_evt_us});
  }
  std::sort(wins.begin(), wins.end(), [](const PrimaryWin& a, const PrimaryWin& b) { return a.c < b.c; });
  std::vector<LookTime> looks;
  for (const PrimaryWin& w : wins) {   // metrics 32 - 35: tracks in TrackId order, looks in start order
    looks.clear();
    for (const JobRecordView& jr : jobs_)
      if (jr.track_id == w.c && jr.kind == JobKind::TRACK && jr.state == JobState::DONE)
        looks.push_back(LookTime{jr.start_us, jr.release_us});
    std::stable_sort(looks.begin(), looks.end(), [](const LookTime& a, const LookTime& b) { return a.start_us < b.start_us; });
    run.primary_intervals.add_track(looks, w.lo, w.hi);
    const TrackRt* tr = track(w.c);
    const Time track_end = tr != nullptr && tr->t_end >= 0 ? tr->t_end : t_end;
    const std::int64_t gap = max_update_gap(
        w.lo, tr != nullptr ? std::span<const Time>(tr->post) : std::span<const Time>{}, std::min(track_end, w.hi));
    run.primary_gap_sum += gap;
    ++run.primary_gap_n;
  }
  if (cfg_.gospa_enable && n_grid_ticks_ > 0) {
    const double n = static_cast<double>(n_grid_ticks_);
    run.gospa_defined = true;
    run.gospa_mean = gospa_sum_[0] / n;
    run.gospa_loc = gospa_sum_[1] / n;
    run.gospa_miss = gospa_sum_[2] / n;
    run.gospa_false = gospa_sum_[3] / n;
  }
  for (const std::unique_ptr<TrackRt>& tp : tr_) {
    if (!tp || !tp->confirmed) continue;
    run.n_swap += tp->swap.swaps;
    const TargetRt* g = target(tp->bound);
    if (g == nullptr) ++run.n_false_tracks;
    else if (g->judge.primary() != tp->id) ++run.n_redundant_tracks;
  }

  // rt_metrics with the run's records (CH11 11.8: sorted into the argument orders, called once with t_cut = T_end).
  std::vector<JobRecordView> jobs = jobs_;
  std::sort(jobs.begin(), jobs.end(), [](const JobRecordView& a, const JobRecordView& b) { return a.job_id < b.job_id; });
  std::vector<StopSpan> stops = stops_;
  std::stable_sort(stops.begin(), stops.end(), [](const StopSpan& a, const StopSpan& b) { return a.start_us < b.start_us; });
  std::vector<BlockSpan> blocks = blocks_;
  std::stable_sort(blocks.begin(), blocks.end(),
                   [](const BlockSpan& a, const BlockSpan& b) { return a.start_us < b.start_us; });
  std::vector<TrackSpan> spans;
  for (const std::unique_ptr<TrackRt>& tp : tr_) {
    if (!tp || !tp->confirmed) continue;
    spans.push_back(TrackSpan{tp->id, tp->t_conf, tp->l3_rejected || tp->deferred,
                              tp->t_end >= 0 ? std::optional<Time>(tp->t_end) : std::nullopt, tp->post});
  }
  const RtParams prm{cfg_.t_sw_us, cfg_.rho_s, cfg_.rt_quantiles};
  rt_ = rt_metrics(jobs, stops, blocks, clamps_, spans, prm, t_end);
  summary_ = build_summary(results_, rt_, run, cfg_);

  // tracks.csv columns 21 - 31 in TrackId order (CH12 12.6.1), after the targets.csv rows.
  for (const std::unique_ptr<TrackRt>& tp : tr_) {
    if (!tp) continue;
    TrackEvalCells tc{};
    const TargetRt* g = target(tp->bound);
    const bool primary = g != nullptr && g->judge.primary() == tp->id;
    if (g != nullptr) {
      tc.bind_target_id = g->info.id;
      const auto it = std::lower_bound(results_.begin(), results_.end(), g->info.id,
                                       [](const TargetResult& r, world::TargetId v) { return r.target_id < v; });
      tc.target = &*it;
    }
    tc.role = !tp->confirmed ? rec::TrackRole::UNCONFIRMED
              : primary      ? rec::TrackRole::PRIMARY
              : g != nullptr ? rec::TrackRole::REDUNDANT
                             : rec::TrackRole::FALSE_TRACK;
    tc.t_mis_us = primary ? g->judge.t_mis() : -1;
    tc.n_swap = tp->swap.swaps;
    if (tp->n_err > 0) {
      const double n = static_cast<double>(tp->n_err);
      tc.rmse_pos_m = std::sqrt(tp->sse_err_pos / n);
      tc.rmse_vel_mps = std::sqrt(tp->sse_err_vel / n);
    }
    tc.n_err = tp->n_err;
    out_.track_part(tp->id, tc);
  }
  return RunEvalSummary{summary_.rows};
}

void Evaluator::emit_quant() {
  for (const QuantGroup& q : summary_.quant) out_.quant(q);
}

// ---------------------------------------------------------------------------------------------------------------------
// IEvalReadView.

std::optional<world::TargetId> Evaluator::bound_target(TrackId c) const {
  const TrackRt* tr = track(c);
  if (tr == nullptr || !tr->live || tr->bound == world::kNoTarget) return std::nullopt;
  return tr->bound;
}

TrackEval Evaluator::track_eval(TrackId c) const {
  const TrackRt* tr = track(c);
  if (tr == nullptr) return TrackEval{world::kNoTarget, false, -1, false};
  const TargetRt* g = target(tr->bound);
  const bool primary = g != nullptr && g->judge.primary() == c;
  return TrackEval{tr->bound, primary && g->judge.t_f1() >= 0, primary ? g->judge.t_f1() : -1,
                   primary && g->judge.t_mis() >= 0};
}

TargetEval Evaluator::target_eval(world::TargetId i) const {
  const TargetRt* g = target(i);
  if (g == nullptr) return TargetEval{TargetEvalState::PRE, rec::Cause::NONE, -1};
  const TargetJudge& j = g->judge;
  TargetEvalState st = TargetEvalState::PRE;
  switch (j.state()) {
    case JudgeState::PRE: st = TargetEvalState::PRE; break;
    case JudgeState::OPEN: st = TargetEvalState::OPEN; break;
    case JudgeState::HELD: st = TargetEvalState::HELD; break;
    case JudgeState::FAILED: st = TargetEvalState::FAILED; break;
    case JudgeState::CENSORED: st = TargetEvalState::CENSORED; break;
    case JudgeState::EXCLUDED: st = TargetEvalState::EXCLUDED; break;
  }
  return TargetEval{st, st == TargetEvalState::FAILED ? j.closure().cause : rec::Cause::NONE, j.t_in()};
}

}  // namespace sim::eval
