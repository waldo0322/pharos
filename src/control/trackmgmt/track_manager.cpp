// SPDX-License-Identifier: MIT
// src/control/trackmgmt/track_manager.cpp (sim_control). CH07 7.1.3 event procedures, 7.6.4 - 7.6.7 association
// steps, 7.13.1 TrackView, 7.13.2 LookOutcome and the 7.13.3 planning functions.
#include "control/trackmgmt/track_manager.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

#include <pharos/geo.hpp>

#include "control/plan/expected_snr.hpp"
#include "control/trackmgmt/coverage_exit.hpp"
#include "control/trackmgmt/deletion.hpp"
#include "control/trackmgmt/existence.hpp"
#include "core/failure.hpp"
#include "core/linalg/linalg.hpp"

namespace sim::control {

namespace {

using core::Source;

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// L.comb of 7.1.3: the look's combine rule, LookExec.combine - 1 (CH12 codes 1 BLAIR-OR, 2 NCI; 7.1.1).
LookCombine look_comb(const LookExec& L) noexcept {
  return L.combine == 2 ? LookCombine::NCI : LookCombine::BLAIR_OR;
}

MeasLast meas_of(const core::Detection& d) noexcept {
  return MeasLast{d.t_meas_us, d.range_m, d.sigma_r_m, d.sigma_b_rad, d.sigma_e_rad};
}

Vec<3> pos_of(const Vec<6>& x) noexcept { return Vec<3>{{x.v[0], x.v[1], x.v[2]}}; }

Mat<3, 3> pos_block(const Mat<6, 6>& p) noexcept {
  Mat<3, 3> o{};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) o.m[i][j] = p.m[i][j];
  return o;
}

double slant(const Vec<3>& p) noexcept { return std::sqrt(p.v[0] * p.v[0] + p.v[1] * p.v[1] + p.v[2] * p.v[2]); }

// The deciding mode of a gate record as the track's mode token (CH12 12.3.2 TRACK_UPDATE tag); NONE without one.
ModeId deciding_mode(const Track& c, const GateRecord& g) noexcept {
  return g.mode_g >= 0 ? c.model.kind[static_cast<std::size_t>(g.mode_g)] : ModeId::NONE;
}

}  // namespace

void TrackManager::LookScratch::reset(TrackId track) noexcept {
  id = track;
  range_used = false;
  fix_added = false;
  meas_set = false;
  has_first_gate = false;
  first_gate = GateRecord{};
  pda_dbar = 0.0;
  pda_done = false;
  assigned.clear();
  group.clear();
  rep_set = false;
  rep = Entry{};
  opp_done = false;
  own_post = false;
}

TrackManager::TrackManager(const TrackerConfig& cfg, const RadarInfo& radar, std::span<const ClassParams> classes)
    : cfg_(cfg),
      radar_(radar),
      classes_(classes.begin(), classes.end()),
      plan_(cfg.fluct),
      pdest_(cfg, plan_) {
  ep_ = ExistParams{cfg.lambda_per_s, cfg.tau_del};
  // 7.6: the threshold is the key value as given; no chi^2 quantile is computed (the resolver checks the key range).
  gamma3_ = cfg.gate_gamma;
  // Use the aircraft defaults for a standalone manager constructed without a class list.
  if (classes_.empty()) classes_.push_back(ClassParams{});
}

Track* TrackManager::find(TrackId id) {
  const auto it = tracks_.find(id);
  return it == tracks_.end() ? nullptr : &it->second;
}
const Track* TrackManager::find(TrackId id) const {
  const auto it = tracks_.find(id);
  return it == tracks_.end() ? nullptr : &it->second;
}
const Track* TrackManager::track(TrackId id) const { return find(id); }

const ClassParams& TrackManager::class_of(const ClassId& id) const {
  for (const ClassParams& c : classes_)
    if (c.id == id) return c;
  // Validation rejects an undeclared class (E-CFG SCN_TRACK_CLASS). A standalone manager uses its first class.
  return classes_.front();
}

void TrackManager::abort_num(Source src, std::string_view rule, Time now) const {
  // The E-NUM cases of CH07 with their rule tokens TRK_* (7.2.5, 7.6.7, 7.9.4, 7.9.7, 7.12.2), and NONFINITE (7.4.6).
  core::abort_run_from(src, core::ErrorClass::NUM, now, rule, "tracker");
}

bool TrackManager::keeps_p(const Track& c) const noexcept {
  return c.status == TrackStatus::CONFIRMED ||
         (c.phase == InitPhase::CONFIRMING && cfg_.confirm == ConfirmVariant::EXISTENCE);
}

double TrackManager::p0_value() const noexcept {
  return cfg_.false_alarms_on ? cfg_.p0 : exist_clamp(1.0);
}

TrackRecord& TrackManager::new_record(TrackRecordKind kind, TrackId track, Time proc) {
  std::vector<DetectionId> ids = std::move(rec_.det_ids);
  std::vector<double> d2 = std::move(rec_.det_d2);
  std::vector<double> d2g = std::move(rec_.det_d2g);
  std::vector<ModeId> mode = std::move(rec_.det_mode);
  ids.clear();
  d2.clear();
  d2g.clear();
  mode.clear();
  rec_ = TrackRecord{};
  rec_.det_ids = std::move(ids);
  rec_.det_d2 = std::move(d2);
  rec_.det_d2g = std::move(d2g);
  rec_.det_mode = std::move(mode);
  rec_.kind = kind;
  rec_.track = track;
  rec_.proc_us = proc;
  rec_.confirm = cfg_.confirm;
  return rec_;
}

TrackManager::LookScratch& TrackManager::scratch_for(TrackId id) {
  for (std::size_t i = 0; i < n_scratch_; ++i)
    if (scratch_[i].id == id) return scratch_[i];
  if (n_scratch_ == scratch_.size()) scratch_.emplace_back();
  LookScratch& s = scratch_[n_scratch_];
  ++n_scratch_;
  s.reset(id);
  return s;
}

Track& TrackManager::create_track(const ClassParams& cls, Time now) {
  Track c{};
  c.id = next_id_;
  next_id_ = next_id_ + 1;
  c.cls = cls;
  c.noise = class_noise(cls);
  c.model = make_imm_model(cfg_, c.noise, &radar_.geo().site);
  c.t_created_us = now;
  c.waveform_decl = radar_.waveform_id();
  c.k_decl = cls.dwells;
  c.pdest.window.reset(static_cast<std::size_t>(cfg_.pdest_window));
  const TrackId id = c.id;
  auto [it, ok] = tracks_.emplace(id, std::move(c));
  (void)ok;
  live_ids_.push_back(id);
  return it->second;
}

TrackManager::Combined TrackManager::predict_combined(const Track& c, Time t) const {
  Combined out{};
  if (!c.imm_ready) {
    const AcqPrediction pr = acquire_predict(c.ls, t, c.noise.a_m, c.model.noise_time);
    out.x = pr.x;
    out.p = pr.p;
    out.backward = pr.backward;
    out.n_modes = 1;
    out.mu[0] = 1.0;
    out.mu[1] = kNaN;
    out.mu[2] = kNaN;
    return out;
  }
  const ImmPrediction pr = imm_predict(c.model, c.imm, t);
  core::require_ok(pr.status, "imm.predict", t, Source::TRACKER);
  out.x = pr.xc;
  out.p = pr.pc;
  out.backward = pr.backward;
  out.n_modes = static_cast<std::uint8_t>(c.model.n);
  for (int j = 0; j < 3; ++j) out.mu[j] = j < c.model.n ? pr.cbar[static_cast<std::size_t>(j)] : kNaN;
  return out;
}

TrackManager::Combined TrackManager::predict_own(const Track& c, Time t, Time now) {
  const Combined pr = predict_combined(c, t);
  if (pr.backward) sink_->warn("W-BACKPRED", c.id, now);
  return pr;
}

TrackManager::Row TrackManager::gate_row(const Track& c, Time t_meas, Time now) {
  Row r{};
  r.id = c.id;
  if (cfg_.gate_form == GateForm::COMBINED || !c.imm_ready || c.model.n < 2) {
    // COMBINED and a track with one prediction: the combined prediction only (7.6.4), as predict_own gives it.
    r.pr = predict_own(c, t_meas, now);
    const Vec<3> p = pos_of(r.pr.x);
    r.zhat = h_rbe(radar_.geo().site, p);
    r.hp = h_jac(p);
    return r;
  }
  // One IMM_PREDICT for both the combined prediction (the values of predict_combined) and the mode predictions.
  const ImmPrediction ip = imm_predict(c.model, c.imm, t_meas);
  core::require_ok(ip.status, "imm.predict", t_meas, Source::TRACKER);
  r.pr.x = ip.xc;
  r.pr.p = ip.pc;
  r.pr.backward = ip.backward;
  r.pr.n_modes = static_cast<std::uint8_t>(c.model.n);
  for (int j = 0; j < 3; ++j) r.pr.mu[j] = j < c.model.n ? ip.cbar[static_cast<std::size_t>(j)] : kNaN;
  if (r.pr.backward) sink_->warn("W-BACKPRED", c.id, now);
  const Vec<3> p = pos_of(r.pr.x);
  r.zhat = h_rbe(radar_.geo().site, p);
  r.hp = h_jac(p);
  // EQ-07-064: h and H_j at the mode prediction x^-_j; H_j is zero beyond the position columns, so the [p; v] block of
  // P^-_j gives S_j of EQ-07-028.
  r.modes.n = c.model.n;
  for (int j = 0; j < c.model.n; ++j) {
    const std::size_t uj = static_cast<std::size_t>(j);
    const ModeEst& xm = ip.xm[uj];
    const Vec<3> pj{{xm.x.v[0], xm.x.v[1], xm.x.v[2]}};
    r.modes.zhat[uj] = h_rbe(radar_.geo().site, pj);
    r.modes.hp[uj] = h_jac(pj);
    for (int a = 0; a < 6; ++a)
      for (int b = 0; b < 6; ++b) r.modes.p[uj].m[a][b] = xm.p.m[a][b];
    r.modes.mu[uj] = ip.cbar[uj];
  }
  return r;
}

bool TrackManager::gate_range_ok(const Row& r, double max_r_rr, double r_min, double r_max) const {
  // The candidate condition of the run's form (EQ-07-033, REQ-TRK-013) on the predictions that pair_gate gates: the
  // combined one for COMBINED and a track with one prediction, the mode predictions otherwise (COMMON-MAX takes the
  // centre from the combined prediction and the range variance from the modes).
  std::array<RangePred, kMaxModes> modes{};
  const std::size_t n = static_cast<std::size_t>(r.modes.n);
  for (std::size_t j = 0; j < n; ++j) modes[j] = range_pred(r.modes.zhat[j], r.modes.hp[j], r.modes.p[j]);
  const RangePred comb = n < 2 ? range_pred(r.zhat, r.hp, r.pr.p) : RangePred{r.zhat.v[0], 0.0};
  return form_range_candidate(cfg_.gate_form, comb, std::span<const RangePred>(modes.data(), n), max_r_rr, gamma3_,
                              r_min, r_max);
}

void TrackManager::require_gate(const GateEval& g, Source src, std::string_view where, Time now) const {
  if (g.nonfinite) abort_num(src, "NONFINITE", now);
  core::require_ok(g.status, where, now, src);
}

void TrackManager::pair_gate(const Row& r, const Meas3& m, PairGate& g, std::string_view where, Time now) const {
  g.comb = gate_eval(r.zhat, r.hp, r.pr.p, m);   // EQ-07-032: every form records d2_c
  require_gate(g.comb, Source::TRACKER, where, now);
  g.n_modes = r.modes.n;
  for (int j = 0; j < r.modes.n; ++j) {
    const std::size_t uj = static_cast<std::size_t>(j);
    g.mode[uj] = gate_eval(r.modes.zhat[uj], r.modes.hp[uj], r.modes.p[uj], m);   // EQ-07-064
    require_gate(g.mode[uj], Source::TRACKER, where, now);
  }
  select_gate(cfg_.gate_form, std::span<const double>(r.modes.mu.data(), static_cast<std::size_t>(r.modes.n)), g);
  if (g.nonfinite) abort_num(Source::TRACKER, "NONFINITE", now);
}

void TrackManager::fill_gate_record(GateRecord& gr, const PairGate& g, const Meas3& m, const Row& r, const LookExec& L,
                                    int dwell) const {
  const bool nci = look_comb(L) == LookCombine::NCI;
  gr.z = m.z;
  gr.d2 = g.comb.d2;
  gr.nu = g.comb.nu;
  gr.s = g.comb.s;
  gr.l = g.comb.l;
  gr.ln_det = g.comb.ln_det;
  gr.d2_g = g.d2_g;
  gr.mode_g = static_cast<std::int8_t>(g.mode_g);
  gr.ln_det_g = g.ln_det_g;
  gr.nbar = g.nbar;
  gr.b_hat_rad = L.b_hat_rad[dwell];
  gr.e_hat_rad = L.e_hat_rad[dwell];
  gr.k_st = nci ? L.k : 1;
  gr.eta_st = L.threshold_lin;
  gr.n_t = nci ? 1.0 : static_cast<double>(L.k);
  gr.x_pre_pos = pos_of(r.pr.x);
}

double TrackManager::gnn_density(const GateRecord& g) noexcept {
  // EQ-07-044 (GNN): N_z = N(nu_c; 0, S_c) under COMBINED and for a track with one prediction (no deciding mode),
  // N-bar of the mode statistics otherwise.
  if (g.mode_g >= 0) return g.nbar;
  GateEval ge{};
  ge.d2 = g.d2;
  ge.ln_det = g.ln_det;
  return gauss_density(ge);
}

Vec<6> TrackManager::posterior_x(const Track& c, Mat<6, 6>& p) const {
  if (!c.imm_ready) {
    p = c.ls.p;
    return c.ls.x;
  }
  Vec<6> x{};
  imm_combine(c.model, c.imm.mu.data(), c.imm.m.data(), x, p);  // EQ-07-031
  return x;
}

// ------------------------------------------------------------------------------------------------
// Cue (7.7.2) and TRACK_INIT
// ------------------------------------------------------------------------------------------------

void TrackManager::on_cue(const core::Cue& cue, Time now) {
  const LsFix fix = cue_fix(cfg_, radar_, cue);
  // 7.7.2: the cue measurement is always compared with the combined prediction of every live track (W-CUEDUP); the
  // test is d2_c <= gamma_3 under every gate form (no mode statistic).
  bool duplicate = false;
  for (const TrackId id : live_ids_) {
    const Track& c = *find(id);
    const Combined pr = predict_combined(c, cue.t_us);
    const Vec<3> p = pos_of(pr.x);
    const GateEval g = gate_eval(h_rbe(radar_.geo().site, p), h_jac(p), pr.p, fix.m);
    require_gate(g, Source::TRACK_MGMT, "cue.gate", now);
    if (g.d2 <= gamma3_) duplicate = true;
  }
  Track& c = create_track(class_of(cue.class_id), now);
  c.fixes.push_back(fix);
  c.ls = ls_solve(radar_.geo().site, c.fixes, c.cls.v_max_mps, cfg_.vel_prior_sigma_frac);
  core::require_ok(c.ls.status, "init.ls", now, Source::TRACK_MGMT);
  c.source_id = cue.cue_id;
  if (duplicate) sink_->warn("W-CUEDUP", c.id, now);   // 7.7.2: the new TrackId
  sink_->enqueue_track_init(c.id, now);
  refresh_view(c, now);
}

void TrackManager::on_track_init(TrackId id, Time now) {
  const Track* c = find(id);
  if (c == nullptr) return;
  TrackRecord& rec = new_record(TrackRecordKind::INIT, id, now);
  rec.source_id = c->source_id;
  rec.x_upd = c->ls.x;
  rec.p_upd = c->ls.p;
  sink_->track_record(rec);
}

// ------------------------------------------------------------------------------------------------
// Association (7.6.4, 7.6.7)
// ------------------------------------------------------------------------------------------------

void TrackManager::check_detections(const LookExec& L, const core::LookReturn& ret, LookCombine comb, Time now) const {
  // 7.2.5: sigma_B, sigma_E that are not positive and finite are E-NUM (TRK_MEAS_SIGMA), checked for every detection
  // before association.
  const auto check = [&](const core::Detection& d) {
    if (!(d.sigma_b_rad > 0.0 && std::isfinite(d.sigma_b_rad)) || !(d.sigma_e_rad > 0.0 && std::isfinite(d.sigma_e_rad)))
      abort_num(Source::TRACKER, "TRK_MEAS_SIGMA", now);
  };
  if (comb == LookCombine::NCI) {
    for (const core::Detection& d : ret.look_det) check(d);
    return;
  }
  for (int i = 0; i < static_cast<int>(L.k) && i < static_cast<int>(core::kMaxLookDwells); ++i)
    for (const core::Detection& d : ret.dwells[static_cast<std::size_t>(i)].det) check(d);
}

void TrackManager::gnn_assign_dwell(std::span<const TrackId> cands, std::span<const core::Detection* const> dets,
                                    int dwell, Time t_meas, const LookExec& L, Time now) {
  pairs_.clear();
  if (dets.empty() || cands.empty()) return;
  double r_min = dets.front()->range_m;
  double r_max = r_min;
  double rr_max = 0.0;
  meas_.clear();
  for (const core::Detection* d : dets) {
    meas_.push_back(detection_meas(*d));
    r_min = std::min(r_min, d->range_m);
    r_max = std::max(r_max, d->range_m);
    rr_max = std::max(rr_max, meas_.back().r.m[0][0]);
  }
  rows_.clear();
#if defined(PHAROS_TEST_HOOKS)
  check_rows_.clear();
#endif
  for (const TrackId id : cands) {
    rows_.push_back(gate_row(*find(id), t_meas, now));   // IMM_PREDICT (EQ-07-038 for an ACQUIRE track)
#if defined(PHAROS_TEST_HOOKS)
    if (hooks_.candidate_check != nullptr) check_rows_.push_back(rows_.back());
#endif
    if (!gate_range_ok(rows_.back(), rr_max, r_min, r_max)) rows_.pop_back();   // no detection can pass its gate
  }
  if (rows_.empty()) {
#if defined(PHAROS_TEST_HOOKS)
    if (hooks_.candidate_check != nullptr) check_candidates(dets, now);
#endif
    return;
  }
  const int nt = static_cast<int>(rows_.size());
  const int nd = static_cast<int>(dets.size());
  gm_.n_t = nt;
  gm_.n_d = nd;
  gm_.d2.assign(static_cast<std::size_t>(nt * nd), 0.0);
  gm_.logdet.assign(static_cast<std::size_t>(nt * nd), 0.0);
  ev_.resize(static_cast<std::size_t>(nt * nd));
  lr_.resize(static_cast<std::size_t>(nd));
  if (cfg_.cost == AssocCost::MAHAL_LOGDET) {
    for (int j = 0; j < nd; ++j)
      core::require_ok(linalg::cholesky(meas_[static_cast<std::size_t>(j)].r, lr_[static_cast<std::size_t>(j)]),
                       "assoc.r_cholesky", now, Source::TRACKER);
  }
  for (int i = 0; i < nt; ++i) {
    for (int j = 0; j < nd; ++j) {
      const std::size_t k = static_cast<std::size_t>(i * nd + j);
      PairGate& g = ev_[k];
      pair_gate(rows_[static_cast<std::size_t>(i)], meas_[static_cast<std::size_t>(j)], g, "assoc.gate", now);
      gm_.d2[k] = g.d2_g;   // EQ-07-034: the gate statistic of the form is the cost and the gate test
      if (cfg_.cost == AssocCost::MAHAL_LOGDET) gm_.logdet[k] = logdet_ratio(g.l_g, lr_[static_cast<std::size_t>(j)]);
    }
  }
  gnn_assign(gm_, gamma3_, cfg_.cost, cfg_.nonassign_cost_frac, gnn_, gnn_res_);
  core::require_ok(gnn_res_.status, "assoc.munkres", now, Source::TRACKER);
  for (const GnnPair& pr : gnn_res_.pairs) {
    const std::size_t k = static_cast<std::size_t>(pr.track * nd + pr.det);
    const Row& r = rows_[static_cast<std::size_t>(pr.track)];
    const core::Detection* d = dets[static_cast<std::size_t>(pr.det)];
    Entry e{};
    e.dwell = dwell;
    e.det = d;
    e.gate.det_id = d->id;
    fill_gate_record(e.gate, ev_[k], meas_[static_cast<std::size_t>(pr.det)], r, L, dwell);
    e.track = r.id;
    pairs_.push_back(e);
  }
#if defined(PHAROS_TEST_HOOKS)
  if (hooks_.candidate_check != nullptr) check_candidates(dets, now);
#endif
}

#if defined(PHAROS_TEST_HOOKS)
void TrackManager::check_candidates(std::span<const core::Detection* const> dets, Time now) {
  core::test_hooks::CandidateCheck& out = *hooks_.candidate_check;
  const int nt = static_cast<int>(check_rows_.size());
  const int nd = static_cast<int>(dets.size());
  GateMatrix gm;
  gm.n_t = nt;
  gm.n_d = nd;
  gm.d2.assign(static_cast<std::size_t>(nt * nd), 0.0);
  gm.logdet.assign(static_cast<std::size_t>(nt * nd), 0.0);
  std::vector<Mat<3, 3>> lr(static_cast<std::size_t>(nd));
  if (cfg_.cost == AssocCost::MAHAL_LOGDET) {
    for (int j = 0; j < nd; ++j)
      core::require_ok(linalg::cholesky(meas_[static_cast<std::size_t>(j)].r, lr[static_cast<std::size_t>(j)]),
                       "assoc.r_cholesky", now, Source::TRACKER);
  }
  std::int64_t gated_kept = 0;
  std::int64_t gated_all = 0;
  PairGate g{};
  for (int i = 0; i < nt; ++i) {
    const Row& r = check_rows_[static_cast<std::size_t>(i)];
    const bool kept = std::any_of(rows_.begin(), rows_.end(), [&](const Row& k) { return k.id == r.id; });
    for (int j = 0; j < nd; ++j) {
      const std::size_t k = static_cast<std::size_t>(i * nd + j);
      pair_gate(r, meas_[static_cast<std::size_t>(j)], g, "assoc.gate", now);
      gm.d2[k] = g.d2_g;
      if (cfg_.cost == AssocCost::MAHAL_LOGDET) gm.logdet[k] = logdet_ratio(g.l_g, lr[static_cast<std::size_t>(j)]);
      if (g.d2_g <= gamma3_) {
        gated_all += 1;
        if (kept) gated_kept += 1;
      }
    }
  }
  GnnWork work;
  GnnResult res;
  gnn_assign(gm, gamma3_, cfg_.cost, cfg_.nonassign_cost_frac, work, res);
  core::require_ok(res.status, "assoc.munkres", now, Source::TRACKER);
  std::vector<std::pair<TrackId, DetectionId>> exhaustive;
  for (const GnnPair& pr : res.pairs) {
    exhaustive.emplace_back(check_rows_[static_cast<std::size_t>(pr.track)].id,
                            dets[static_cast<std::size_t>(pr.det)]->id);
  }
  std::vector<std::pair<TrackId, DetectionId>> reduced;
  for (const Entry& e : pairs_) reduced.emplace_back(e.track, e.det->id);
  std::sort(exhaustive.begin(), exhaustive.end());
  std::sort(reduced.begin(), reduced.end());
  out.dwells += 1;
  out.rows_all += nt;
  out.rows_kept += static_cast<std::int64_t>(rows_.size());
  out.pairs_gated_all += gated_all;
  out.pairs_gated_kept += gated_kept;
  out.pairs_assigned += static_cast<std::int64_t>(exhaustive.size());
  if (exhaustive != reduced) out.dwells_differing += 1;
}

void TrackManager::bypass_own(const Track& c, std::span<const core::Detection* const> dets, int dwell, Time t_meas,
                              const LookExec& L, Time now) {
  pairs_.clear();
  if (dets.empty()) return;
  const Row r = gate_row(c, t_meas, now);
  PairGate g{};
  Entry best{};
  bool have = false;
  for (const core::Detection* d : dets) {
    const Meas3 m = detection_meas(*d);
    pair_gate(r, m, g, "assoc.gate", now);
    if (have && !(g.d2_g < best.gate.d2_g)) continue;
    have = true;
    best = Entry{};
    best.dwell = dwell;
    best.det = d;
    best.gate.det_id = d->id;
    fill_gate_record(best.gate, g, m, r, L, dwell);
    best.track = c.id;
  }
  pairs_.push_back(best);
}
#endif

void TrackManager::pda_gate_set(const Track& c, std::span<const core::Detection* const> dets, int dwell, Time t_meas,
                                const LookExec& L, Time now) {
  // 7.6.7 step 3: every detection (bin order) that passes the gate of the run's form, d2_g <= gamma_3 with its own R_i.
  pairs_.clear();
  const Row r = gate_row(c, t_meas, now);
  PairGate g{};
  for (const core::Detection* d : dets) {
    const Meas3 m = detection_meas(*d);
    pair_gate(r, m, g, "pda.gate", now);
    bool gated = g.d2_g <= gamma3_;
#if defined(PHAROS_TEST_HOOKS)
    gated = gated || hooks_.gate_bypass;
#endif
    if (!gated) continue;
    Entry e{};
    e.dwell = dwell;
    e.det = d;
    e.gate.det_id = d->id;
    fill_gate_record(e.gate, g, m, r, L, dwell);
    e.track = c.id;
    pairs_.push_back(e);
  }
}

void TrackManager::unassigned(const LookExec& L, const core::Detection& det, Time now) {
  sink_->unassociated(det.id, L.job, now);   // 7.6.6: recorded only
}

void TrackManager::note_use(const core::Detection& d, core::records::Assoc assoc, TrackId track) {
  uses_.push_back(DetUse{d.id, assoc, track});
}

// ------------------------------------------------------------------------------------------------
// Updates (7.6.5, 7.6.7)
// ------------------------------------------------------------------------------------------------

void TrackManager::apply_update(Track& c, const LookExec& L, LookScratch& sc, Time t_meas, Time now, bool own) {
  const bool pda = own && cfg_.assoc == AssocVariant::IPDA_PDA &&
                   (c.status == TrackStatus::CONFIRMED || c.phase == InitPhase::CONFIRMING);
  if (pda) {
    pda_update(c, L, sc, t_meas, now);
    return;
  }
  // 7.6.5: a group is one dwell, and GNN gives a track at most one detection of a dwell, so the update uses one
  // detection; no update stacks two or more.
  if (sc.group.size() != 1)
    core::abort_run_from(Source::TRACKER, core::ErrorClass::RES, now, "INTERNAL", "update with {} entries",
                         sc.group.size());
  const Entry& e = sc.group.front();
  const Meas3 m = detection_meas(*e.det);
  const bool all = cfg_.range_per_look == RangePerLook::ALL_DWELLS;
  MeasEntry z{};
  bool has_z = true;
  bool e3 = false;   // the detection gives a 3-D component
  if (e.det->domain_warn) {   // 7.2.2: range only, and only where a range is taken
    has_z = all || !sc.range_used;
    if (has_z) {
      z = MeasEntry{MeasComps::R, m};
      sc.range_used = true;
    }
  } else if (all || !sc.range_used) {
    z = MeasEntry{MeasComps::RBE, m};
    sc.range_used = true;
    e3 = true;
  } else {
    z = MeasEntry{MeasComps::BE, m};
  }
  if (!c.imm_ready) {  // INIT in ACQUIRE: least-squares fix (EQ-07-037), not from a domain_warn detection
    if (!e.det->domain_warn && !sc.fix_added) {
      LsFix f{};
      f.t_us = t_meas;
      f.m = m;
      c.fixes.push_back(f);
      c.ls = ls_solve(radar_.geo().site, c.fixes, c.cls.v_max_mps, cfg_.vel_prior_sigma_frac);
      core::require_ok(c.ls.status, "init.ls", now, Source::TRACK_MGMT);
      sc.fix_added = true;
      c.meas_last = meas_of(*e.det);
      TrackRecord& rec = new_record(TrackRecordKind::UPDATE, c.id, now);
      rec.job_id = L.job;
      rec.ls_fix = true;
      // The evaluator receives the least-squares fix at its reference time. An ACQUIRE fix has no filter
      // posterior, so TRACK_UPDATE leaves i2 empty (CH12 12.3.2).
      rec.t_post_us = t_meas;
      rec.det_ids.push_back(e.det->id);
      rec.det_d2.push_back(e.gate.d2);
      rec.det_d2g.push_back(e.gate.d2_g);
      rec.det_mode.push_back(deciding_mode(c, e.gate));
      rec.x_upd = c.ls.x;
      rec.p_upd = c.ls.p;
      rec.d2 = e.gate.d2;
      rec.m_dim = 3;
      rec.x_pre_pos = e.gate.x_pre_pos;
      rec.has_p = c.has_p;
      rec.p_exist = c.p_exist;
      sink_->track_record(rec);
    }
    return;
  }
  if (!has_z) return;
  if (t_meas < c.imm.t_post) abort_num(Source::TRACKER, "TRK_OOSM", now);  // 7.12.2: out-of-sequence measurement
  const ImmUpdateResult res = imm_update(c.model, c.imm, t_meas, z);
  if (res.nonfinite) abort_num(Source::TRACKER, "NONFINITE", now);   // CHECK_FINITE of 7.4.6
  core::require_ok(res.status, "imm.update", now, Source::TRACKER);
  c.nis_last = e.gate.d2;
  c.nis_dim = 3;
  if (own && e3 && !sc.meas_set) {
    c.meas_last = meas_of(*e.det);
    sc.meas_set = true;
  }
  if (own) sc.own_post = true;
  TrackRecord& rec = new_record(TrackRecordKind::UPDATE, c.id, now);
  rec.job_id = L.job;
  rec.opportunistic = !own;
  rec.t_post_us = c.imm.t_post;
  rec.det_ids.push_back(e.det->id);
  rec.det_d2.push_back(e.gate.d2);
  rec.det_d2g.push_back(e.gate.d2_g);
  rec.det_mode.push_back(deciding_mode(c, e.gate));
  rec.nu_first = e.gate.nu;
  rec.s_first = e.gate.s;
  rec.x_upd = posterior_x(c, rec.p_upd);
  // The evaluator divides d2 by m_dim, so d2 covers exactly the components that entered the update (EQ-11-021).
  const UsedStat used = used_statistic(e.gate.nu, e.gate.s, z.comps);
  if (used.status == num::Status::OutOfDomain) abort_num(Source::TRACKER, "NONFINITE", now);
  core::require_ok(used.status, "gate.used_statistic", now, Source::TRACKER);
  rec.d2 = used.d2;
  rec.m_dim = meas_dim(z.comps);
  rec.x_pre_pos = e.gate.x_pre_pos;
  rec.n_modes = static_cast<std::uint8_t>(c.model.n);
  for (int j = 0; j < c.model.n; ++j) rec.mu[j] = c.imm.mu[static_cast<std::size_t>(j)];
  rec.has_p = c.has_p;
  rec.p_exist = c.p_exist;
  sink_->track_record(rec);
}

double TrackManager::fa_rho(const GateRecord& g, const LookExec& L, int dwell) const {
  const double km0 = radar_.monopulse_slope0_lin();
  const double kmb = km0 * std::cos(g.b_hat_rad);
  const double kme = km0 * std::cos(g.e_hat_rad - radar_.face_tilt_rad());
  const double db = geo::wrap_pi(g.z.v[1] - g.b_hat_rad);
  const double de = g.z.v[2] - g.e_hat_rad;
  const FaDensity f = fa_density(g.k_st, g.eta_st, radar_.range_bin_m(L.waveform[dwell]), db, de, kmb, kme);
  return f.status == num::Status::Ok ? f.rho : 0.0;
}

PdHat TrackManager::pdhat_checked(const Track& c, double g, int k, double eta, LookCombine comb, Time now) const {
  // 7.9.4: no path uses P_D-hat before the selected estimator has a value; if one does, it is E-NUM.
  if (!pdest_.has_estimate(c.pdest)) abort_num(Source::TRACK_MGMT, "TRK_PDEST_EMPTY", now);
  const PdHat ph = pdest_.pd_hat(c.pdest, g, k, eta, comb);
  core::require_ok(ph.status, "pdest.pd_hat", now, Source::TRACK_MGMT);
  return ph;
}

void TrackManager::pda_update(Track& c, const LookExec& L, LookScratch& sc, Time t_meas, Time now) {
  if (t_meas < c.imm.t_post) abort_num(Source::TRACKER, "TRK_OOSM", now);
  const ImmPrediction pr = imm_predict(c.model, c.imm, t_meas);
  core::require_ok(pr.status, "imm.predict", now, Source::TRACKER);
  const double g = snr_scale(radar_, L.waveform[0], L.r_hat_m[0], L.b_hat_rad[0], L.e_hat_rad[0]);
  const PdHat ph = pdhat_checked(c, g, L.k, L.threshold_lin, look_comb(L), now);
  rho_.clear();
  for (const Entry& e : sc.group) {
    rho_.push_back(fa_rho(e.gate, L, e.dwell));
    if (!(rho_.back() > 0.0)) abort_num(Source::TRACKER, "TRK_PDA_RHO", now);
  }
  ImmState next = c.imm;
  std::array<double, kMaxModes> ln_d{};
  std::array<double, kMaxModes> dj{};
  for (int j = 0; j < c.model.n; ++j) {
    const std::size_t uj = static_cast<std::size_t>(j);
    const ModeId mj = c.model.kind[uj];
    const int nj = mode_dim(mj);
    const ModeEst& xm = pr.xm[uj];
    const Vec<3> p{{xm.x.v[0], xm.x.v[1], xm.x.v[2]}};
    const Vec<3> zhat = h_rbe(radar_.geo().site, p);
    const Mat<3, 3> hp = h_jac(p);
    linalg::VarMat h = linalg::VarMat::zeros(3, nj);
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b < 3; ++b) h.m[a][b] = hp.m[a][b];
    hyp_.resize(sc.group.size());
    for (std::size_t q = 0; q < sc.group.size(); ++q) {
      const Entry& e = sc.group[q];
      PdaHypIn& in = hyp_[q];
      in.nu = linalg::to_var(innovation3(e.gate.z, zhat));
      in.r = linalg::to_var(detection_meas(*e.det).r);
      in.rho = rho_[q];
      in.domain_warn = e.det->domain_warn;
    }
    pda_mode(linalg::to_var(xm.x, nj), linalg::to_var(xm.p, nj, nj), h, hyp_, ph.pd, cfg_.exist_pg, pda_work_, pda_out_);
    if (pda_out_.d_out_of_range) abort_num(Source::TRACKER, "TRK_PDA_D", now);
    core::require_ok(pda_out_.status, "pda.mode", now, Source::TRACKER);
    ModeEst ne{};
    ne.x = linalg::to_vec<10>(pda_out_.x);
    ne.p = linalg::to_mat<10, 10>(pda_out_.p);
    next.m[uj] = ne;
    dj[uj] = pda_out_.d;
    ln_d[uj] = std::log(pda_out_.d);
  }
  if (c.model.n == 1) {
    next.mu[0] = 1.0;
  } else {
    mode_probabilities(c.model.n, pr.cbar.data(), ln_d.data(), next.mu.data());
  }
  next.t_post = t_meas;
  if (!imm_finite(c.model, next)) abort_num(Source::TRACKER, "NONFINITE", now);
  c.imm = next;
  double dbar = 0.0;
  for (int j = 0; j < c.model.n; ++j) dbar = dbar + pr.cbar[static_cast<std::size_t>(j)] * dj[static_cast<std::size_t>(j)];
  sc.pda_dbar = dbar;
  sc.pda_done = true;
  sc.own_post = true;
  // Representative detection: smallest gate statistic d2_g, ties by bin order (7.6.7 step 7).
  const Entry* rep = nullptr;
  for (const Entry& e : sc.group)
    if (rep == nullptr || e.gate.d2_g < rep->gate.d2_g) rep = &e;
  if (rep != nullptr) {
    sc.rep = *rep;
    sc.rep_set = true;
    c.nis_last = rep->gate.d2;
    c.nis_dim = 3;
    if (!rep->det->domain_warn) c.meas_last = meas_of(*rep->det);
  }
  TrackRecord& rec = new_record(TrackRecordKind::UPDATE, c.id, now);
  rec.job_id = L.job;
  rec.t_post_us = t_meas;
  for (const Entry& e : sc.group) {
    rec.det_ids.push_back(e.det->id);
    rec.det_d2.push_back(e.gate.d2);
    rec.det_d2g.push_back(e.gate.d2_g);
    rec.det_mode.push_back(deciding_mode(c, e.gate));
  }
  rec.nu_first = sc.group.front().gate.nu;
  rec.s_first = sc.group.front().gate.s;
  rec.x_upd = posterior_x(c, rec.p_upd);
  rec.d2 = c.nis_last;
  rec.m_dim = 3;
  rec.x_pre_pos = pos_of(pr.xc);
  rec.n_modes = static_cast<std::uint8_t>(c.model.n);
  for (int j = 0; j < c.model.n; ++j) rec.mu[j] = c.imm.mu[static_cast<std::size_t>(j)];
  rec.has_p = c.has_p;
  rec.p_exist = c.p_exist;
  sink_->track_record(rec);
}

void TrackManager::record_pdest(const Track& c, const PdEstFit& f, Time now) {
  if (f.numbound) sink_->warn("W-NUMBOUND", c.id, now);
  if (f.nonfinite) sink_->warn("W-PDEST", c.id, now);
  sink_->pdest_update(c.id, now, static_cast<std::int32_t>(c.pdest.window.size()), c.pdest.u_hat_db, c.pdest.u_lb_db,
                      f.iterations);
}

void TrackManager::opportunistic_bookkeeping(Track& c, const LookExec& L, LookScratch& sc, Time t_meas, Time now) {
  if (keeps_p(c)) {
    double p = exist_propagate(c.p_exist, c.t_p_us, t_meas, ep_);
    if (!cfg_.false_alarms_on) {
      p = exist_hit_fa_off();
    } else {
      // EQ-07-044 GNN case with the track's first opportunistic gate record; P_D at the predicted position.
      const GateRecord& fg = sc.first_gate;
      const Vec<3>& pp = fg.x_pre_pos;
      const geo::Rbe rbe = geo::enu_to_rbe(radar_.geo().site, pp);
      const int d = sc.assigned.empty() ? 0 : sc.assigned.front().dwell;
      const double g = snr_scale(radar_, L.waveform[d], rbe.range_m, rbe.b_rad, rbe.e_rad);
      const PdHat ph = pdhat_checked(c, g, L.k, L.threshold_lin, look_comb(L), now);
      const double rho = fa_rho(fg, L, d);
      if (!(rho > 0.0)) abort_num(Source::TRACKER, "TRK_PDA_RHO", now);
      p = exist_hit_fa_on(p, dbar_gnn(ph.pd, cfg_.exist_pg, gnn_density(fg), fg.n_t, rho));
    }
    c.p_exist = p;
  }
  c.consecutive_misses = 0;
  c.score_drop = 0.0;
  const PdEstFit f = pdest_.end_miss_run(c.pdest);
  if (f.computed || f.numbound || f.nonfinite) record_pdest(c, f, now);
  c.n_opp += 1;
}

// ------------------------------------------------------------------------------------------------
// Own-look bookkeeping and decisions (7.1.3, 7.7.4, 7.10)
// ------------------------------------------------------------------------------------------------

void TrackManager::look_bookkeeping(Track& c, const LookExec& L, LookScratch& sc, bool hit, Time now, double& pd_used) {
  const LookCombine comb = look_comb(L);
  c.n_looks += 1;
  if (hit) c.n_hits += 1;
  c.t_last_look_us = L.ts_us;
  // snr_hist entry (7.13.1)
  SnrSample sn{};
  sn.t_start_us = L.ts_us;
  sn.k = static_cast<std::int8_t>(L.k);
  sn.waveform = L.waveform[0];
  sn.comb = comb;
  for (double& y : sn.y) y = kNaN;
  if (sc.rep_set) {
    sn.y[0] = sc.rep.det->snr_lin;
  } else if (comb == LookCombine::NCI) {
    if (!sc.assigned.empty()) sn.y[0] = sc.assigned.front().det->snr_lin;
  } else {
    for (const Entry& e : sc.assigned)
      if (e.dwell >= 0 && e.dwell < 6 && std::isnan(sn.y[e.dwell])) sn.y[e.dwell] = e.det->snr_lin;
  }
  if (c.n_snr_hist == c.snr_hist.size()) {
    std::copy(c.snr_hist.begin() + 1, c.snr_hist.end(), c.snr_hist.begin());
    c.snr_hist.back() = sn;
  } else {
    c.snr_hist[c.n_snr_hist++] = sn;
  }
  // PDEST_SAMPLE (7.9.2)
  PdEstSample s{};
  s.waveform = L.waveform[0];
  s.r_hat_m = L.r_hat_m[0];
  s.b_hat_rad = L.b_hat_rad[0];
  s.e_hat_rad = L.e_hat_rad[0];
  s.k_stat = (comb == LookCombine::NCI) ? L.k : 1;
  s.eta_stat = L.threshold_lin;
  s.t_start_us = L.ts_us;
  s.look_no = c.n_looks;
  if (!(s.r_hat_m > 0.0)) abort_num(Source::TRACK_MGMT, "TRK_PDEST_RANGE", now);
  s.g = snr_scale(radar_, s.waveform, s.r_hat_m, s.b_hat_rad, s.e_hat_rad);
  s.det = false;
  s.y = kNaN;
  if (sc.rep_set) {
    s.det = true;
    s.y = sc.rep.det->snr_lin;
  } else if (comb == LookCombine::NCI) {
    if (!sc.assigned.empty()) {
      s.det = true;
      s.y = sc.assigned.front().det->snr_lin;
    }
  } else {
    for (const Entry& e : sc.assigned)
      if (e.dwell == 0) {
        s.det = true;
        s.y = e.det->snr_lin;
        break;
      }
  }
  if (s.det && !(s.y >= s.eta_stat)) abort_num(Source::TRACK_MGMT, "TRK_PDEST_Y", now);
  if (keeps_p(c)) {
    // EQ-07-053 with the current u_LB, also on a hit
    const double g = snr_scale(radar_, L.waveform[0], L.r_hat_m[0], L.b_hat_rad[0], L.e_hat_rad[0]);
    const PdHat ph = pdhat_checked(c, g, L.k, L.threshold_lin, comb, now);
    pd_used = ph.pd;
    double p = exist_propagate(c.p_exist, c.t_p_us, L.ts_us, ep_);
    if (hit) {
      if (!cfg_.false_alarms_on) {
        p = exist_hit_fa_off();
      } else {
        double dbar = sc.pda_dbar;
        if (!sc.pda_done) {
          const GateRecord& fg = sc.first_gate;
          const double rho = fa_rho(fg, L, sc.assigned.front().dwell);
          if (!(rho > 0.0)) abort_num(Source::TRACKER, "TRK_PDA_RHO", now);
          dbar = dbar_gnn(ph.pd, cfg_.exist_pg, gnn_density(fg), fg.n_t, rho);
        }
        p = exist_hit_fa_on(p, dbar);
      }
    } else {
      p = exist_miss(p, ph.pd * cfg_.exist_pg);   // EQ-07-042, q = P_D-hat P_G (track_mgmt.exist.pg)
    }
    c.p_exist = p;
    if (c.status == TrackStatus::CONFIRMED) c.score_drop = score_drop_update(c.score_drop, hit, ph.pd, cfg_.exist_pg);
  }
  const PdEstFit f = pdest_.insert(c.pdest, s, hit);
  if (hit && (f.computed || f.numbound || f.nonfinite)) record_pdest(c, f, now);
  c.consecutive_misses = hit ? 0 : c.consecutive_misses + 1;
}

void TrackManager::own_look_totals(Track& c, const LookExec& L, const core::LookReturn& ret, Time now) {
  // tracks.csv 15 - 19 (CH12 12.6.1): the look-start intervals are between the job starts s_J of the executed own
  // looks, the start_us of looks.csv (whose interval_us is the same difference); beam_us adds f_J - s_J (CH08
  // EQ-08-003), f_J being this LOOK_END; energy_j adds the dwell energies E_d of the LookReturn one by one.
  c.max_cons_miss = std::max(c.max_cons_miss, c.consecutive_misses);
  if (c.t_last_start_us >= 0) c.max_interval_us = std::max(c.max_interval_us, L.t0_us - c.t_last_start_us);
  if (c.t_first_start_us < 0) c.t_first_start_us = L.t0_us;
  c.t_last_start_us = L.t0_us;
  c.beam_us = c.beam_us + (now - L.t0_us);
  for (const core::DwellReturn& d : ret.used_dwells()) c.energy_j = c.energy_j + d.energy_j;
}

void TrackManager::on_job_end(TrackId id, plugin::JobState state) {
  Track* c = find(id);
  if (c == nullptr) return;
  if (state == plugin::JobState::CANCELLED) c->n_cancelled += 1;
  if (state == plugin::JobState::DISCARDED) c->n_discarded += 1;
}

void TrackManager::confirm(Track& c, const LookExec& L, Time now) {
  c.status = TrackStatus::CONFIRMED;
  c.t_confirmed_us = now;
  if (cfg_.confirm != ConfirmVariant::EXISTENCE) {
    c.has_p = true;
    c.p_exist = p0_value();
    c.t_p_us = L.ts_us;
  }
  c.p_at_confirm = c.p_exist;
  // 7.13.4: the evaluator learns the confirmation inside this LOOK_END; the record and the row are written by the
  // TRACK_CONFIRM item of the same microsecond (on_track_confirm).
  TrackRecord& rec = new_record(TrackRecordKind::CONFIRM_DECIDED, c.id, now);
  rec.has_p = c.has_p;
  rec.p_exist = c.p_exist;
  rec.x_upd = posterior_x(c, rec.p_upd);
  sink_->track_record(rec);
  sink_->enqueue_track_confirm(c.id, now);
}

EndReason TrackManager::init_confirm_step(Track& c, const LookExec& L, LookScratch& sc, bool hit, Time now) {
  if (c.phase == InitPhase::ACQUIRE) {
    const InitStep st = acquire_step(c.acq, sc.fix_added, cfg_.n_init, cfg_.init_max_looks);
    if (st == InitStep::ACQUIRE_DONE) {
      c.imm = imm_initial_state(c.model, c.ls.x, c.ls.p, c.noise.a_m, c.noise.omega_m, c.ls.t_ref);  // EQ-07-039
      c.imm_ready = true;
      sc.own_post = true;
      TrackRecord& rec = new_record(TrackRecordKind::INIT_STATE, c.id, now);
      rec.t_post_us = c.ls.t_ref;
      rec.x_upd = c.ls.x;
      rec.p_upd = c.ls.p;
      sink_->track_record(rec);
      if (cfg_.confirm == ConfirmVariant::IMMEDIATE) {
        confirm(c, L, now);
        return EndReason::NONE;
      }
      c.phase = InitPhase::CONFIRMING;
      if (cfg_.confirm == ConfirmVariant::EXISTENCE) {
        c.has_p = true;
        c.p_exist = cfg_.p_init;
        c.t_p_us = L.ts_us;
      }
      sink_->request_host_look(c.id, LookKind::CONFIRM, now);
      return EndReason::NONE;
    }
    if (st == InitStep::FAIL) return EndReason::INIT_FAIL;
    sink_->request_host_look(c.id, LookKind::INIT, now);
    return EndReason::NONE;
  }
  const InitStep st = (cfg_.confirm == ConfirmVariant::M_OF_N)
                          ? m_of_n_step(c.confirm, hit, cfg_.confirm_m, cfg_.confirm_n)
                          : existence_confirm_step(c.p_exist, hit, cfg_.p_confirm, cfg_.tau_del);
  if (st == InitStep::CONFIRM) {
    confirm(c, L, now);
    return EndReason::NONE;
  }
  if (st == InitStep::FAIL) return EndReason::INIT_FAIL;
  sink_->request_host_look(c.id, LookKind::CONFIRM, now);
  return EndReason::NONE;
}

EndReason TrackManager::coverage_check(const Track& c, Time t) const {
  const Combined pr = predict_combined(c, t);
  const geo::Coverage cov = predicted_coverage(radar_.geo(), pos_of(pr.x), radar_.tau_e_s(radar_.waveform_id()),
                                               kCoverageRangeMarginM);
  return cov.inside ? EndReason::NONE : EndReason::COVERAGE_EXIT;
}

CovGuard TrackManager::guard_of(const Vec<3>& p, const Mat<6, 6>& pc) const {
  // EQ-07-058 at the predicted position p with the combined prediction covariance pc; beamwidths at the clipped
  // broadside angles b and e - e_b (7.0.1, 7.10.2); G_r = 2 h_g, h_g of the radar model (RadarView, 7.10.2).
  const Mat<3, 3> sp = project_pos_cov(h_jac(p), pos_block(pc));
  const geo::Rbe rbe = geo::enu_to_rbe(radar_.geo().site, p);
  const double tb = radar_.beamwidth_rad(0, true, clip_broadside(rbe.b_rad));
  const double te = radar_.beamwidth_rad(1, true, clip_broadside(rbe.e_rad - radar_.face_tilt_rad()));
  return cov_guard(sp, tb, te, cfg_.covguard_factor, 2.0 * radar_.track_gate_half_m());
}

bool TrackManager::covguard_true(const Track& c, Time t) const {
  const Combined pr = predict_combined(c, t);
  return guard_of(pos_of(pr.x), pr.p).del;
}

EndReason TrackManager::deletion_reason(const Track& c, DecisionTime when, Time t) const {
  // The conditions of the 7.10.3 order, evaluated when decide_deletion reaches them.
  struct Conditions {
    const TrackManager& tm;
    const Track& c;
    Time t;
    bool coverage_out() const { return tm.coverage_check(c, t) != EndReason::NONE; }
    bool exist_low() const { return c.p_exist < tm.cfg_.tau_del; }
    bool count_k() const { return c.consecutive_misses >= tm.cfg_.count_k; }
    bool score() const { return c.score_drop > tm.cfg_.score_dl; }
    bool no_update() const { return no_update_due(t, c.imm.t_post, tm.cfg_.no_update_s); }
    bool cov() const { return tm.covguard_true(c, t); }
  };
  const Conditions cond{*this, c, t};
  return decide_deletion(when, c.status, cfg_.delete_rule, cfg_.covguard, false, cond);
}

// ------------------------------------------------------------------------------------------------
// LOOK_END (7.1.3)
// ------------------------------------------------------------------------------------------------

void TrackManager::on_look_end(const LookExec& L, const core::LookReturn& ret, Time now) {
  if (L.kind == plugin::JobKind::SEARCH)   // 7.1.3: a SEARCH look does not call it (search is time occupancy only)
    core::abort_run_from(Source::TRACKER, core::ErrorClass::RES, now, "INTERNAL", "LOOK_END of SEARCH job {}", L.job);
  uses_.clear();
  process_look(L, ret, now);
  // detections.csv columns 24 - 25 (CH12 12.4.2) of every detection the sensor returned, at the end of on_look_end:
  // the use noted while the look was processed, NONE for a detection that no track took.
  const auto emit = [&](const core::Detection& d) {
    core::records::Assoc assoc = core::records::Assoc::NO_ASSOC;
    TrackId track = 0;
    for (const DetUse& u : uses_) {
      if (u.id == d.id) {
        assoc = u.assoc;
        track = u.track;
        break;
      }
    }
    sink_->detection_use(d.id, assoc, track, now);
  };
  for (const core::DwellReturn& dr : ret.used_dwells())
    for (const core::Detection& d : dr.det) emit(d);
  for (const core::Detection& d : ret.look_det) emit(d);
}

void TrackManager::process_look(const LookExec& L, const core::LookReturn& ret, Time now) {
  const LookCombine comb = look_comb(L);
  TrackId s = L.track;
  // 7.1.3: a look whose track ended while it ran is processed with L.s = NONE: association, opportunistic updates
  // and UNASSOCIATED records, no own-look bookkeeping and no LookOutcome. Its looks.csv columns 38 - 97 are empty
  // cells from track management (look_of_ended_track). This is a safeguard for a case that the host excludes: it
  // refuses to drop a track during its look, and TM_TICK skips the track.
  if (s != 0 && find(s) == nullptr) {
    sink_->look_of_ended_track(L.job, s, now);
    s = 0;
  }
  check_detections(L, ret, comb, now);
  n_scratch_ = 0;
  const Track* own0 = (s != 0) ? find(s) : nullptr;
  const bool pda = cfg_.assoc == AssocVariant::IPDA_PDA && own0 != nullptr &&
                   (own0->status == TrackStatus::CONFIRMED || own0->phase == InitPhase::CONFIRMING);
  if (pda && comb == LookCombine::BLAIR_OR && L.k >= 2) abort_num(Source::TRACKER, "TRK_PDA_LOOK", now);  // 7.6.7 (1)
  // GROUP_RETURNS (7.6.5): one group per dwell with detections, dwell order (the detections of a dwell share its
  // t_meas, CH06 EQ-06-014); a dwell without detections carries nothing; an NCI look's combined detections are one
  // group.
  std::array<Group, core::kMaxLookDwells> groups{};
  int n_groups = 0;
  if (comb == LookCombine::NCI) {
    if (!ret.look_det.empty()) groups[static_cast<std::size_t>(n_groups++)] = Group{ret.look_det.front().t_meas_us, 0};
  } else {
    for (int i = 0; i < static_cast<int>(L.k) && i < static_cast<int>(core::kMaxLookDwells); ++i) {
      const std::vector<core::Detection>& dd = ret.dwells[static_cast<std::size_t>(i)].det;
      if (!dd.empty()) groups[static_cast<std::size_t>(n_groups++)] = Group{dd.front().t_meas_us, i};
    }
  }
  int n_opp_updates = 0;
  for (int gi = 0; gi < n_groups; ++gi) {
    const Group& g = groups[static_cast<std::size_t>(gi)];
    touched_.clear();
    const auto note = [&](TrackId id, const Entry& e) {
      LookScratch& x = scratch_for(id);
      if (!x.has_first_gate) {
        x.has_first_gate = true;
        x.first_gate = e.gate;
      }
      x.assigned.push_back(e);
      x.group.push_back(e);
      if (std::find(touched_.begin(), touched_.end(), id) == touched_.end()) touched_.push_back(id);
    };
    const int d = g.dwell;
    dets_.clear();
    if (comb == LookCombine::NCI) {
      for (const core::Detection& x : ret.look_det) dets_.push_back(&x);
    } else {
      for (const core::Detection& x : ret.dwells[static_cast<std::size_t>(d)].det) dets_.push_back(&x);
    }
    if (cfg_.own_echo) {   // no echo of another target, so no other track is a candidate (7.6.4)
      cands_.clear();
      if (s != 0) cands_.push_back(s);
    } else {
      cands_.assign(live_ids_.begin(), live_ids_.end());
    }
    rest_.assign(dets_.begin(), dets_.end());
#if defined(PHAROS_TEST_HOOKS)
    // TrackerHooks::gate_bypass serves single-source looks (core/test_hooks.hpp): a detection of another origin in
    // the group is a harness error, never an association of the own track.
    if (s != 0 && hooks_.gate_bypass) {
      if (hooks_.origin == nullptr)
        core::abort_run_from(Source::TRACKER, core::ErrorClass::RES, now, "INTERNAL",
                             "gate_bypass without a detection origin, job {}", L.job);
      for (const core::Detection* x : dets_) {
        if (!hooks_.origin->from_look_target(*x))
          core::abort_run_from(Source::TRACKER, core::ErrorClass::RES, now, "INTERNAL",
                               "gate_bypass: detection {} of job {} is not from the target of the look", x->id, L.job);
      }
    }
#endif
    if (pda) {
      pda_gate_set(*find(s), dets_, d, g.t, L, now);
      for (const Entry& e : pairs_) {
        note(s, e);
        rest_.erase(std::find(rest_.begin(), rest_.end(), e.det));
      }
      cands_.erase(std::remove(cands_.begin(), cands_.end(), s), cands_.end());
    }
#if defined(PHAROS_TEST_HOOKS)
    if (!pda && s != 0 && hooks_.gate_bypass) {
      bypass_own(*find(s), dets_, d, g.t, L, now);
      for (const Entry& e : pairs_) {
        note(s, e);
        rest_.erase(std::find(rest_.begin(), rest_.end(), e.det));
      }
      cands_.erase(std::remove(cands_.begin(), cands_.end(), s), cands_.end());
    }
#endif
    gnn_assign_dwell(cands_, rest_, d, g.t, L, now);
    for (const Entry& e : pairs_) {
      note(e.track, e);
      rest_.erase(std::find(rest_.begin(), rest_.end(), e.det));
    }
    for (const core::Detection* x : rest_) unassigned(L, *x, now);
    std::sort(touched_.begin(), touched_.end());
    for (const TrackId id : touched_) {
      Track* c = find(id);
      LookScratch& x = scratch_for(id);
      if (c == nullptr) continue;
      if (id == s) {
        // Every detection assigned to the scheduled track is OWN, including those omitted from the
        // correction (CH07 7.6.5, CH12 12.4.2).
        for (const Entry& e : x.group) note_use(*e.det, core::records::Assoc::OWN, id);
        apply_update(*c, L, x, g.t, now, true);
      } else if (c->imm_ready && cfg_.opportunistic) {
        for (const Entry& e : x.group) note_use(*e.det, core::records::Assoc::OPPORTUNISTIC, id);
        apply_update(*c, L, x, g.t, now, false);
        if (!x.opp_done) {
          opportunistic_bookkeeping(*c, L, x, g.t, now);
          x.opp_done = true;
          n_opp_updates += 1;
        }
        refresh_view(*c, now);
      } else {
        for (const Entry& e : x.group) {
          note_use(*e.det, core::records::Assoc::CONSUMED, id);
          sink_->consumed(id, e.det->id, now);
        }
      }
      x.group.clear();
    }
  }
  if (s == 0) return;
  Track& own = *find(s);
  LookScratch& osc = scratch_for(s);
  const bool hit = !osc.assigned.empty();
  double pd_used = kNaN;
  const bool kp = keeps_p(own);
  look_bookkeeping(own, L, osc, hit, now, pd_used);
  own_look_totals(own, L, ret, now);
  const EndReason reason = (own.status == TrackStatus::INIT) ? init_confirm_step(own, L, osc, hit, now)
                                                              : deletion_reason(own, DecisionTime::LOOK_END, now);
  refresh_view(own, now);
  // EMIT_LOOK_OUTCOME (7.13.2)
  LookOutcome lo{};
  lo.job_id = L.job;
  lo.track_id = s;
  lo.kind = static_cast<LookKind>(static_cast<std::uint8_t>(L.kind));
  lo.t_start_us = L.t0_us;
  lo.t_first_dwell_us = L.ts_us;
  lo.t_end_us = now;
  lo.k = static_cast<std::int8_t>(L.k);
  for (int i = 0; i < 6; ++i) lo.waveform[i] = i < L.k ? L.waveform[i] : 0;
  lo.comb = comb;
  lo.eta = L.threshold_lin;
  lo.aim_range_m = L.r_hat_m[0];
  lo.aim_b_rad = L.b_hat_rad[0];
  lo.aim_e_rad = L.e_hat_rad[0];
  lo.detected = hit;
  for (double& y : lo.y_dwell) y = kNaN;
  if (osc.rep_set) {
    lo.y_dwell[0] = osc.rep.det->snr_lin;
    lo.nis = osc.rep.gate.d2;
  } else {
    if (comb == LookCombine::NCI) {
      if (hit) lo.y_dwell[0] = osc.assigned.front().det->snr_lin;
    } else {
      for (const Entry& e : osc.assigned)
        if (e.dwell >= 0 && e.dwell < 6 && std::isnan(lo.y_dwell[e.dwell])) lo.y_dwell[e.dwell] = e.det->snr_lin;
    }
    lo.nis = osc.has_first_gate ? osc.first_gate.d2 : kNaN;
  }
  lo.pd_hat_used = kp ? pd_used : kNaN;
  lo.p_exist_after = own.view.p_exist;
  lo.consecutive_misses_after = own.consecutive_misses;
  lo.deleted = reason != EndReason::NONE;
  lo.delete_reason = reason;
  lo.n_opp_updates = n_opp_updates;
  lo.view_after = own.view;
  // CH12 12.5.1: the measurement columns describe the first assigned detection in dwell order, under IPDA-PDA the
  // representative detection (7.6.7 step 7), which LookOutcome.nis and y_dwell[0] describe as well.
  LookFacts facts{};
  facts.n_det_assigned = static_cast<std::int32_t>(osc.assigned.size());
  if (osc.rep_set) {
    facts.det = osc.rep.det;
    facts.gate = &osc.rep.gate;
  } else if (hit) {
    facts.det = osc.assigned.front().det;
    facts.gate = &osc.assigned.front().gate;
  }
  facts.has_post = osc.own_post;
  sink_->look_outcome(lo, facts);
  if (L.kind == plugin::JobKind::TRACK) sink_->enqueue_hook_look_complete(lo, now);
  if (reason != EndReason::NONE) terminate(s, reason, now);
}

// ------------------------------------------------------------------------------------------------
// TRACK_CONFIRM, TM_TICK, termination
// ------------------------------------------------------------------------------------------------

void TrackManager::on_track_confirm(TrackId id, Time now) {
  Track* c = find(id);
  if (c == nullptr) return;
  refresh_view(*c, now);
  TrackRecord& rec = new_record(TrackRecordKind::CONFIRM, id, now);
  rec.has_p = c->has_p;
  rec.p_exist = c->p_at_confirm;
  sink_->track_record(rec);
  sink_->enqueue_hook_track_confirmed(c->view, now);
}

void TrackManager::on_tm_tick(Time now) {
  std::size_t i = 0;
  while (i < live_ids_.size()) {
    const TrackId id = live_ids_[i];
    const Track& c = *find(id);
    const EndReason r = sink_->look_running(id) ? EndReason::NONE   // checked at that look's LOOK_END
                                                : deletion_reason(c, DecisionTime::TM_TICK, now);
    if (r != EndReason::NONE) {
      terminate(id, r, now);   // removes live_ids_[i]
      continue;
    }
    ++i;
  }
}

void TrackManager::on_scenario_end(Time t_end) {
  while (!live_ids_.empty()) terminate(live_ids_.front(), EndReason::SCENARIO_END, t_end);
}

void TrackManager::terminate_by_policy(TrackId id, EndReason action, Time now) {
  if (find(id) == nullptr) return;
  sink_->policy_action(id, now, action);
  terminate(id, action, now);
}

void TrackManager::terminate(TrackId id, EndReason reason, Time now) {
  Track* c = find(id);
  if (c == nullptr) return;
  const bool scen = reason == EndReason::SCENARIO_END;
  if (!scen) sink_->before_track_removed(id, now, reason);
  TrackEndRecord rec{};
  rec.track = id;
  rec.t_us = now;
  rec.reason = reason;
  rec.p_exist = c->has_p ? c->p_exist : kNaN;
  rec.consecutive_misses = c->consecutive_misses;
  rec.sigma_r_m = kNaN;
  rec.sigma_ang = kNaN;
  rec.r_m = kNaN;
  rec.b_rad = kNaN;
  rec.e_rad = kNaN;
  {
    // sigma_r and sigma_ang (EQ-07-058) of the TRACK_DELETE row; outside the CH04 4.4.5 domain (r < 1 m, zenith) NaN
    // is recorded, an empty cell (CH12 12.3.2).
    const Combined pr = predict_combined(*c, now);
    const Vec<3> p = pos_of(pr.x);
    const double r = slant(p);
    const double rho = std::sqrt(p.v[0] * p.v[0] + p.v[1] * p.v[1]);
    if (r >= 1.0) {
      const geo::Rbe rbe = geo::enu_to_rbe(radar_.geo().site, p);
      rec.r_m = rbe.range_m;
      rec.b_rad = rbe.b_rad;
      rec.e_rad = rbe.e_rad;
      if (rho >= 1e-6 * r) {
        const CovGuard cg = guard_of(p, pr.p);
        rec.sigma_r_m = cg.sigma_r_m;
        rec.sigma_ang = cg.sigma_ang;
      }
    }
    if (reason == EndReason::COVERAGE_EXIT)
      rec.cov_reason = predicted_coverage(radar_.geo(), p, radar_.tau_e_s(radar_.waveform_id()),
                                          kCoverageRangeMarginM)
                           .reason;
  }
  sink_->track_end(rec);
  if (!scen) sink_->cancel_jobs_of_track(id, now);
  if (c->status == TrackStatus::CONFIRMED && reason != EndReason::INIT_FAIL && reason != EndReason::REJECT && !scen)
    sink_->enqueue_hook_track_deleted(id, reason, now);
  // tracks.csv columns 2 - 20, 32 (CH12 12.6.1) at the end of the termination, so that n_cancelled counts the jobs
  // that step (4) cancelled.
  sink_->track_closed(*c, reason, now);
  tracks_.erase(id);
  live_ids_.erase(std::remove(live_ids_.begin(), live_ids_.end(), id), live_ids_.end());
}

InitPhase TrackManager::init_phase(TrackId id) const {
  const Track* c = find(id);
  return (c != nullptr && c->status == TrackStatus::INIT) ? c->phase : InitPhase::ACQUIRE;
}

// ------------------------------------------------------------------------------------------------
// TrackView (7.13.1)
// ------------------------------------------------------------------------------------------------

void TrackManager::refresh_view(Track& c, Time now) {
  TrackView v{};
  v.id = c.id;
  v.status = c.status;
  v.t_created_us = c.t_created_us;
  v.t_confirmed_us = c.status == TrackStatus::CONFIRMED ? c.t_confirmed_us : -1;
  v.p_exist = c.has_p ? c.p_exist : kNaN;
  v.pd_hat = kNaN;
  if (c.status == TrackStatus::CONFIRMED) {
    // TrackView.pd_hat uses the prediction at the last view refresh (CH07 7.13.1).
    const Combined pr = predict_combined(c, now);
    const Vec<3> p = pos_of(pr.x);
    if (slant(p) >= 1.0) {
      const geo::Rbe rbe = geo::enu_to_rbe(radar_.geo().site, p);
      const double g = snr_scale(radar_, c.waveform_decl, rbe.range_m, rbe.b_rad, rbe.e_rad);
      const LookCombine comb = radar_.look_combine() == 1 ? LookCombine::NCI : LookCombine::BLAIR_OR;
      const PdHat ph = pdest_.pd_hat(c.pdest, g, c.k_decl, radar_.threshold_lin(c.k_decl), comb);
      if (ph.status == num::Status::Ok) v.pd_hat = ph.pd;
    }
  }
  v.consecutive_misses = c.consecutive_misses;
  v.n_looks = c.n_looks;
  v.n_hits = c.n_hits;
  v.n_opp = c.n_opp;
  v.t_last_look_us = c.t_last_look_us;
  v.t_last_update_us = c.imm_ready ? c.imm.t_post : c.ls.t_ref;
  v.x_upd = posterior_x(c, v.p_upd);
  for (int j = 0; j < 3; ++j) {
    v.mode_names[j] = ModeId::NONE;
    v.mu[j] = kNaN;
    for (int a = 0; a < 10; ++a) {
      v.mode_x[j].v[a] = kNaN;
      for (int b = 0; b < 10; ++b) v.mode_p[j].m[a][b] = kNaN;
    }
  }
  if (!c.imm_ready) {
    v.n_modes = 1;
    v.mode_names[0] = ModeId::CV;
    v.mu[0] = 1.0;
    ModeEst e{};
    for (int a = 0; a < 6; ++a) {
      e.x.v[a] = c.ls.x.v[a];
      for (int b = 0; b < 6; ++b) e.p.m[a][b] = c.ls.p.m[a][b];
    }
    to_union(ModeId::CV, e, v.mode_x[0], v.mode_p[0]);
  } else {
    v.n_modes = static_cast<std::uint8_t>(c.model.n);
    for (int j = 0; j < c.model.n; ++j) {
      const std::size_t uj = static_cast<std::size_t>(j);
      v.mode_names[j] = c.model.kind[uj];
      v.mu[j] = c.imm.mu[uj];
      to_union(c.model.kind[uj], c.imm.m[uj], v.mode_x[j], v.mode_p[j]);
    }
  }
  v.nis_last = c.nis_dim == 0 ? kNaN : c.nis_last;
  v.nis_dim = c.nis_dim;
  const Vec<3> pu = pos_of(v.x_upd);
  v.range_upd_m = kNaN;
  v.b_upd_rad = kNaN;
  v.e_upd_rad = kNaN;
  v.b_bs_upd_rad = kNaN;
  v.e_bs_upd_rad = kNaN;
  if (slant(pu) >= 1.0) {
    const geo::Rbe rbe = geo::enu_to_rbe(radar_.geo().site, pu);
    v.range_upd_m = rbe.range_m;
    v.b_upd_rad = rbe.b_rad;
    v.e_upd_rad = rbe.e_rad;
    v.b_bs_upd_rad = rbe.b_rad;
    v.e_bs_upd_rad = rbe.e_rad - radar_.face_tilt_rad();
  }
  v.n_snr_hist = c.n_snr_hist;
  for (std::size_t i = 0; i < c.n_snr_hist; ++i) v.snr_hist[i] = c.snr_hist[i];
  v.waveform_decl = c.waveform_decl;
  v.k_decl = c.k_decl;
  v.pending = std::nullopt;  // CH08 job-table state: filled by whoever hands the view out (CH02 2.4.3)
  v.meas_last = c.meas_last;
  v.cls = ClassView{c.cls.id, c.cls.weight, c.cls.a_lat_max_mps2, c.cls.a_lon_max_mps2, c.cls.v_min_mps,
                    c.cls.v_max_mps};
  c.view = v;
}

const TrackView* TrackManager::view(TrackId id) const {
  const Track* c = find(id);
  return c == nullptr ? nullptr : &c->view;
}

// ------------------------------------------------------------------------------------------------
// Planning functions (7.13.3)
// ------------------------------------------------------------------------------------------------

PredictResult TrackManager::predict_state(TrackId id, Time t) const {
  PredictResult r{};
  const Track* c = find(id);
  if (c == nullptr) {
    r.status = PlanStatus::NO_TRACK;
    for (double& x : r.x_pred.v) x = kNaN;
    for (auto& row : r.p_pred.m)
      for (double& x : row) x = kNaN;
    for (double& m : r.mu_pred) m = kNaN;
    return r;
  }
  const Combined pr = predict_combined(*c, t);
  r.status = PlanStatus::OK;
  r.x_pred = pr.x;
  r.p_pred = pr.p;
  r.n_modes = pr.n_modes;
  for (int j = 0; j < 3; ++j) r.mu_pred[j] = pr.mu[j];
  return r;
}

PosCovResult TrackManager::predict_pos_cov(TrackId id, Time t) const {
  PosCovResult r{};
  const Track* c = find(id);
  if (c == nullptr) {
    r.status = PlanStatus::NO_TRACK;
    for (double& x : r.p_enu_m.v) x = kNaN;
    for (auto& row : r.p_cov_m2.m)
      for (double& x : row) x = kNaN;
    r.r_m = kNaN;
    r.b_rad = kNaN;
    r.e_rad = kNaN;
    for (auto& row : r.s_rbe.m)
      for (double& x : row) x = kNaN;
    return r;
  }
  const Combined pr = predict_combined(*c, t);
  r.status = PlanStatus::OK;
  r.p_enu_m = pos_of(pr.x);
  r.p_cov_m2 = pos_block(pr.p);
  const geo::Rbe rbe = geo::enu_to_rbe(radar_.geo().site, r.p_enu_m);
  r.r_m = rbe.range_m;
  r.b_rad = rbe.b_rad;
  r.e_rad = rbe.e_rad;
  r.s_rbe = project_pos_cov(h_jac(r.p_enu_m), r.p_cov_m2);
  return r;
}

Vec<3> TrackManager::accel_estimate(TrackId id, Time t) const {
  const Track* c = find(id);
  if (c == nullptr) return Vec<3>{{kNaN, kNaN, kNaN}};
  if (!c->imm_ready || c->model.n == 1) return Vec<3>{};
  const ImmPrediction pr = imm_predict(c->model, c->imm, t);
  core::require_ok(pr.status, "imm.predict", t, Source::TRACKER);
  return accel_from_prediction(c->model, pr);
}

SnrPlan TrackManager::expected_snr_db(TrackId id, std::int8_t waveform, std::int8_t k, Time t) const {
  const Track* c = find(id);
  if (c == nullptr) return {PlanStatus::NO_TRACK, kNaN, kNaN};
  if (waveform < 1 || waveform > 8 || k < 1 || k > radar_.max_dwells_per_look())
    return {PlanStatus::BAD_ARGUMENT, kNaN, kNaN};
  if (!c->pdest.valid || c->pdest.window.empty()) return {PlanStatus::NO_ESTIMATE, kNaN, kNaN};
  const Combined pr = predict_combined(*c, t);
  const geo::Rbe rbe = geo::enu_to_rbe(radar_.geo().site, pos_of(pr.x));
  const double g = snr_scale(radar_, waveform, rbe.range_m, rbe.b_rad, rbe.e_rad);
  const ExpectedSnr e = control::expected_snr_db(c->pdest.u_hat_db, g, k);
  return {PlanStatus::OK, e.snr1_db, e.snrk_db};
}

double TrackManager::plan_pd(TrackId id, std::int8_t waveform, std::int8_t k, Time t, std::uint8_t basis) const {
  const Track* c = find(id);
  if (c == nullptr || k < 1 || k > radar_.max_dwells_per_look() || (basis != 0 && basis != 1)) return kNaN;
  const Combined pr = predict_combined(*c, t);
  const geo::Rbe rbe = geo::enu_to_rbe(radar_.geo().site, pos_of(pr.x));
  const double g = snr_scale(radar_, waveform, rbe.range_m, rbe.b_rad, rbe.e_rad);
  const LookCombine comb = radar_.look_combine() == 1 ? LookCombine::NCI : LookCombine::BLAIR_OR;
  const PdHat ph = pdest_.pd_plan(c->pdest, g, k, radar_.threshold_lin(k), comb, basis == 0);
  return ph.status == num::Status::Ok ? ph.pd : kNaN;
}

}  // namespace sim::control
