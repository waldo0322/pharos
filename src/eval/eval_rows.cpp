// SPDX-License-Identifier: MIT
// src/eval/eval_rows.cpp (sim_eval). Rows and eval/1 records of the evaluator (CH11 11.12, CH12 12.5 - 12.6, 12.8.3).

#include "eval/eval_rows.hpp"

#include <type_traits>

#include "core/records/row_builder.hpp"

namespace sim::eval {

namespace rec = core::records;
using core::Cell;

namespace {

Cell i64(std::int64_t v) { return Cell{v}; }
Cell f64(double v) { return Cell{v}; }
Cell time_or_missing(Time t) { return t >= 0 ? Cell{static_cast<std::int64_t>(t)} : Cell{}; }
template <class E>
Cell tok(E e) {   // the CH12 12.8.2 token; code 0 (empty token) is a missing cell
  const std::string_view s = rec::token(e);
  return s.empty() ? Cell{} : Cell{s};
}
template <class T>
Cell opt(const std::optional<T>& v) {
  if (!v) return Cell{};
  if constexpr (std::is_same_v<T, bool>) return Cell{*v};
  else if constexpr (std::is_same_v<T, double>) return Cell{*v};
  else return Cell{static_cast<std::int64_t>(*v)};
}

// Cell of 1-based column n of a row whose first column is first_col.
struct Cols {
  std::vector<Cell>& cells;
  std::size_t first_col;
  Cell& operator[](std::size_t n) { return cells[n - first_col]; }
};

}  // namespace

EvalOutput::EvalOutput(core::IRecordSink& bus) : bus_(bus) { cells_.reserve(128); }

void EvalOutput::event(const rec::EvalEventRec& ev) {
  hash(rec::EvalEventRec::kStream, rec::encode(ev, buf_));
  // CH12 12.8.3: an estimate within 1 m of the site (CH11 EQ-11-013) has has_err = 1 and the two angle errors and two
  // beamwidths 0.0; the CSV leaves those four cells empty. A beamwidth of 0.0 occurs in no other event.
  const bool angles = ev.has_err && ev.thb_rad != 0.0;
  axes_ = rec::axes_text(ev.axes);
  cells_.assign(17, Cell{});
  cells_[1] = i64(ev.t_us);
  cells_[2] = i64(ev.t_evt_us);
  cells_[3] = tok(ev.kind);
  cells_[4] = i64(ev.target_id);
  if (ev.track_id != 0) cells_[5] = i64(ev.track_id);
  cells_[6] = Cell{rec::token(ev.cause)};
  cells_[7] = tok(ev.sub);
  if (ev.sub == rec::Sub::COVERAGE) cells_[8] = tok(ev.sub_cov);
  if (!axes_.empty()) cells_[9] = Cell{std::string_view(axes_)};
  if (ev.has_err) {
    cells_[10] = f64(ev.dr_m);
    if (angles) {
      cells_[11] = f64(ev.db_rad);
      cells_[12] = f64(ev.de_rad);
      cells_[13] = f64(ev.thb_rad);
      cells_[14] = f64(ev.the_rad);
    }
    cells_[15] = f64(ev.dn);
  }
  if (ev.kind == rec::EvalKind::EVAL_SWAP) cells_[16] = i64(ev.swap_to);
  bus_.row(core::file_id::kEvalEvents, core::RowView{"eval_events.csv", cells_});
}

void EvalOutput::target(const TargetResult& t, std::size_t n_thr) {
  const AccuracySums& a = t.acc;
  const std::size_t n_man = n_thr < 1 ? 1 : (n_thr > 4 ? 4 : n_thr);
  rec::EvalTargetRec r{};
  r.target_id = t.target_id;
  r.cls = t.cls;
  r.class_id = t.class_id;
  r.weight = t.weight;
  r.decl_waveform = t.decl_waveform;
  r.rcs_mean_m2 = t.rcs_mean_m2;
  r.t_spawn_us = t.t_spawn_us;
  r.t_end_us = t.t_end_us;
  r.end_reason = t.end_reason;
  r.t_cue_us = t.t_cue_us;
  r.t_in_us = t.t_in_us;
  r.t_out_g_us = t.t_out_g_us;
  r.out_reason = t.out_reason;
  r.state = t.state;
  r.cause = t.cause;
  r.sub = t.sub;
  r.sub_cov = t.sub_cov;
  r.t_evt_us = t.t_evt_us;
  r.primary_track_id = t.primary_track_id;
  r.t_conf_us = t.t_conf_us;
  r.t_mis_us = t.t_mis_us;
  r.n_swap = t.n_swap;
  r.t_f1_us = t.t_f1_us;
  r.t_del_us = t.t_del_us;
  r.del_reason = t.del_reason;
  r.lambda_del_us = t.lambda_del_us;
  r.lambda_vis_us = t.lambda_vis_us;
  r.waste_time_us = t.waste_time_us;
  r.waste_energy_j = t.waste_energy_j;
  r.tc = t.tc;
  r.n_acc = a.n_acc;
  r.sse_pos_m2 = a.sse_pos;
  r.sse_vel_m2ps2 = a.sse_vel;
  r.sse_pos_man_m2 = std::span<const double>(a.sse_pos_man.data(), n_man);
  r.n_acc_man = std::span<const std::int64_t>(a.n_acc_man.data(), n_man);
  r.n_pt = a.n_pt;
  r.sse_ptr_m2 = a.sse_ptr;
  r.sse_ptx_m2 = a.sse_ptx;
  r.sum_nu = a.sum_nu;
  r.sum_ploss_db = a.sum_ploss;
  r.sum_nees3 = a.sum_nees3;
  r.sum_nees6 = a.sum_nees6;
  r.n_nees = a.n_nees;
  r.sum_nis = a.sum_nis;
  r.n_nis = a.n_nis;
  r.n_looks = t.n_looks;
  r.energy_j = t.energy_j;
  r.radar_time_s = t.radar_time_s;
  r.has_cost = t.cost.has_cost;
  r.e_bar_jps = t.cost.e_bar_jps;
  r.t_bar = t.cost.t_bar;
  r.c1 = t.cost.c1;
  r.c2 = t.cost.c2;
  r.t_samp_s = t.cost.has_samp ? t.cost.t_samp_s : 0.0;
  r.n_dl_miss = t.n_dl_miss;
  r.n_pl = a.n_pl;
  r.sse_vel_man_m2ps2 = std::span<const double>(a.sse_vel_man.data(), n_man);
  r.t_ref_us = t.t_ref_us;
  r.covexit_residual_us = t.covexit_residual_us;
  r.tc_any = t.tc_any;
  r.n_grid_cov = t.n_grid_cov;
  r.n_lowelev = t.n_lowelev;
  r.sse_acc_m2ps4 = a.sse_acc;
  r.n_grid = a.n_grid;
  r.sse_pos_grid_m2 = a.sse_pos_grid;
  r.sse_vel_grid_m2ps2 = a.sse_vel_grid;
  r.sse_acc_grid_m2ps4 = a.sse_acc_grid;
  r.n_man_on = a.n_man_on;
  r.n_man_undet = a.n_man_undet;
  r.sum_lambda_man_us = a.sum_lambda_man;
  r.n_norow = a.n_norow;
  hash(rec::EvalTargetRec::kStream, rec::encode(r, buf_));

  cells_.assign(80, Cell{});
  Cols c{cells_, 1};             // c[k] = column k (CH12 12.6.2, 80 columns)
  c[2] = i64(t.target_id);
  c[3] = tok(t.cls);
  c[4] = Cell{std::string_view(t.class_id)};
  c[5] = f64(t.weight);
  c[6] = i64(t.decl_waveform);
  c[7] = f64(t.rcs_mean_m2);
  c[8] = i64(t.t_spawn_us);
  c[9] = i64(t.t_end_us);
  c[10] = tok(t.end_reason);
  c[11] = time_or_missing(t.t_cue_us);
  c[12] = time_or_missing(t.t_in_us);
  c[13] = time_or_missing(t.t_out_g_us);
  c[14] = tok(t.out_reason);
  c[15] = tok(t.state);
  c[16] = Cell{rec::token(t.cause)};
  c[17] = tok(t.sub);
  if (t.sub == rec::Sub::COVERAGE) c[18] = tok(t.sub_cov);
  c[19] = time_or_missing(t.t_evt_us);
  if (t.primary_track_id != 0) c[20] = i64(t.primary_track_id);
  c[21] = time_or_missing(t.t_conf_us);
  c[22] = time_or_missing(t.t_mis_us);
  c[23] = i64(t.n_swap);
  c[24] = time_or_missing(t.t_f1_us);
  c[25] = time_or_missing(t.t_del_us);
  c[26] = tok(t.del_reason);
  c[27] = time_or_missing(t.lambda_del_us);
  c[28] = time_or_missing(t.lambda_vis_us);
  c[29] = i64(t.waste_time_us);
  c[30] = f64(t.waste_energy_j);
  c[31] = f64(t.tc);
  c[32] = i64(a.n_acc);
  c[33] = f64(a.sse_pos);
  c[34] = f64(a.sse_vel);
  for (std::size_t k = 0; k < n_thr && k < 4; ++k) {
    c[35 + k] = f64(a.sse_pos_man[k]);
    c[39 + k] = i64(a.n_acc_man[k]);
    c[63 + k] = f64(a.sse_vel_man[k]);
  }
  c[43] = i64(a.n_pt);
  c[44] = f64(a.sse_ptr);
  c[45] = f64(a.sse_ptx);
  c[46] = f64(a.sum_nu);
  c[47] = f64(a.sum_ploss);
  c[48] = f64(a.sum_nees3);
  c[49] = f64(a.sum_nees6);
  c[50] = i64(a.n_nees);
  c[51] = f64(a.sum_nis);
  c[52] = i64(a.n_nis);
  c[53] = i64(t.n_looks);
  c[54] = f64(t.energy_j);
  c[55] = f64(t.radar_time_s);
  if (t.cost.has_cost) {
    c[56] = f64(t.cost.e_bar_jps);
    c[57] = f64(t.cost.t_bar);
    c[58] = f64(t.cost.c1);
    c[59] = f64(t.cost.c2);
  }
  if (t.cost.has_samp) c[60] = f64(t.cost.t_samp_s);
  c[61] = i64(t.n_dl_miss);
  c[62] = i64(a.n_pl);
  c[67] = time_or_missing(t.t_ref_us);
  c[68] = time_or_missing(t.covexit_residual_us);
  c[69] = f64(t.tc_any);
  c[70] = i64(t.n_grid_cov);
  c[71] = i64(t.n_lowelev);
  c[72] = f64(a.sse_acc);
  c[73] = i64(a.n_grid);
  c[74] = f64(a.sse_pos_grid);
  c[75] = f64(a.sse_vel_grid);
  c[76] = f64(a.sse_acc_grid);
  c[77] = i64(a.n_man_on);
  c[78] = i64(a.n_man_undet);
  c[79] = i64(a.sum_lambda_man);
  c[80] = i64(a.n_norow);
  bus_.row(core::file_id::kTargets, core::RowView{"targets.csv", cells_});
}

void EvalOutput::grid_err(const TargetResult& t, const GridSample& g) {
  cells_.assign(8, Cell{});
  cells_[1] = i64(t.target_id);
  cells_[2] = i64(g.t);
  cells_[3] = i64(g.t - t.t_in_us);
  cells_[4] = i64(g.track);
  cells_[5] = f64(g.e2_pos);
  cells_[6] = f64(g.e2_vel);
  cells_[7] = f64(g.e2_acc);
  bus_.row(core::file_id::kGridErr, core::RowView{"grid_err.csv", cells_});
}

void EvalOutput::gospa_row(Time t, const GospaValue& g) {
  cells_.assign(9, Cell{});
  cells_[1] = i64(t);
  cells_[2] = f64(g.gospa);
  cells_[3] = f64(g.loc);
  cells_[4] = f64(g.miss);
  cells_[5] = f64(g.false_);
  cells_[6] = i64(g.n_tracks);
  cells_[7] = i64(g.n_truth);
  cells_[8] = i64(g.n_assigned);
  bus_.row(core::file_id::kGospa, core::RowView{"gospa.csv", cells_});
}

void EvalOutput::quant(const QuantGroup& q) {
  hash(rec::EvalQuantRec::kStream, rec::encode(rec::EvalQuantRec{q.e, q.pairs}, buf_));
  for (const rec::QuantPair& p : q.pairs) {
    cells_.assign(4, Cell{});
    cells_[1] = i64(q.e);
    cells_[2] = f64(p.value);
    cells_[3] = i64(static_cast<std::int64_t>(p.count));
    bus_.row(core::file_id::kQuant, core::RowView{"quant.csv", cells_});
  }
}

void EvalOutput::look_part(JobId job, TrackId track, const LookTruthCells& c, std::size_t n_thr) {
  cells_.assign(28, Cell{});
  Cols k{cells_, 98};             // k[n] = looks.csv column n (98 - 125)
  k[98] = opt(c.truth_target_id);
  k[99] = opt(c.truth_aim_r_m);
  k[100] = opt(c.truth_aim_b_rad);
  k[101] = opt(c.truth_aim_e_rad);
  k[102] = opt(c.aim_err_r_m);
  k[103] = opt(c.aim_err_b_rad);
  k[104] = opt(c.aim_err_e_rad);
  k[105] = opt(c.aim_err_cross_m);
  k[106] = opt(c.aim_err_b_bw);
  k[107] = opt(c.aim_err_e_bw);
  k[108] = opt(c.truth_t_us);
  if (c.truth_p) {
    k[109] = f64(c.truth_p->v[0]);
    k[110] = f64(c.truth_p->v[1]);
    k[111] = f64(c.truth_p->v[2]);
  }
  if (c.truth_v) {
    k[112] = f64(c.truth_v->v[0]);
    k[113] = f64(c.truth_v->v[1]);
    k[114] = f64(c.truth_v->v[2]);
  }
  k[115] = opt(c.truth_a_mps2);
  k[116] = opt(c.est_err_pos_m);
  k[117] = opt(c.est_err_vel_mps);
  k[118] = opt(c.nees3);
  k[119] = opt(c.nees6);
  k[120] = opt(c.f1_pre_ok);
  k[121] = opt(c.f1_lost);
  for (std::size_t m = 0; m < n_thr && m < 4; ++m) k[122 + m] = opt(c.man[m]);
  bus_.row_part(core::file_id::kLooks, rec::looks_key(job, track), core::RowPart{98, cells_});
}

void EvalOutput::update_part(TrackId track, DetectionId first_det, const UpdateTruthCells& c) {
  cells_.assign(11, Cell{});
  cells_[0] = opt(c.truth_target_id);
  if (c.truth_p) {
    cells_[1] = f64(c.truth_p->v[0]);
    cells_[2] = f64(c.truth_p->v[1]);
    cells_[3] = f64(c.truth_p->v[2]);
  }
  if (c.truth_v) {
    cells_[4] = f64(c.truth_v->v[0]);
    cells_[5] = f64(c.truth_v->v[1]);
    cells_[6] = f64(c.truth_v->v[2]);
  }
  cells_[7] = opt(c.est_err_pos_m);
  cells_[8] = opt(c.est_err_vel_mps);
  cells_[9] = opt(c.nees3);
  cells_[10] = opt(c.nees6);
  // CH12 12.5.4 key: RowKey(0, TrackId, 0, first DetectionId of the update, 0 without one), update_key.
  bus_.row_part(core::file_id::kUpdates, rec::update_key(track, first_det), core::RowPart{51, cells_});
}

void EvalOutput::track_part(TrackId track, const TrackEvalCells& c) {
  cells_.assign(11, Cell{});
  cells_[0] = opt(c.bind_target_id);
  cells_[1] = tok(c.role);
  cells_[2] = time_or_missing(c.t_mis_us);
  cells_[3] = i64(c.n_swap);
  if (c.target != nullptr) {
    cells_[4] = tok(c.target->state);
    cells_[5] = Cell{rec::token(c.target->cause)};
    cells_[6] = tok(c.target->sub);
    cells_[7] = time_or_missing(c.target->t_evt_us);
  }
  cells_[8] = opt(c.rmse_pos_m);
  cells_[9] = opt(c.rmse_vel_mps);
  cells_[10] = i64(c.n_err);
  bus_.row_part(core::file_id::kTracks, rec::tracks_key(track), core::RowPart{21, cells_});
}

void EvalOutput::warn(std::string_view w_class, Time t_us, world::TargetId target, TrackId track) {
  cells_.assign(17, Cell{});
  cells_[4] = Cell{std::string_view("EVALUATOR")};
  if (target != world::kNoTarget) cells_[5] = i64(target);
  if (track != 0) cells_[6] = i64(track);
  bus_.warn(w_class, t_us, core::RowView{"events.csv", cells_});
}

}  // namespace sim::eval
