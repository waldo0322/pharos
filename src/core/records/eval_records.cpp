// SPDX-License-Identifier: MIT
// src/core/records/eval_records.cpp. Encoders of eval/1 (CH12 12.8.3).
#include "core/records/eval_records.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace sim::core::records {

std::span<const std::byte> encode(const EvalEventRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, EvalEventRec::kName);
  w.u16(EvalEventRec::kRec);
  w.i64(r.t_us);
  w.i64(r.t_evt_us);
  w.code(r.kind);
  w.u32(r.target_id);
  w.u32(r.track_id);
  w.code(r.cause);
  w.code(r.sub);
  w.code(r.sub_cov);
  w.u8(r.axes);
  w.boolean(r.has_err);
  w.f64_if(r.has_err, r.dr_m);
  w.f64_if(r.has_err, r.db_rad);
  w.f64_if(r.has_err, r.de_rad);
  w.f64_if(r.has_err, r.thb_rad);
  w.f64_if(r.has_err, r.the_rad);
  w.f64_if(r.has_err, r.dn);
  w.u32(r.swap_to);
  return w.bytes();
}

std::span<const std::byte> encode(const EvalTargetRec& r, RecordBuffer& buf) {
  const std::size_t n_man = r.sse_pos_man_m2.size();
  if (r.n_acc_man.size() != n_man || r.sse_vel_man_m2ps2.size() != n_man)
    throw std::invalid_argument("eval/TARGET: the three n_man arrays differ in size");
  if (n_man > 255) throw std::length_error("eval/TARGET: n_man does not fit u8");
  const bool samp = r.has_cost && r.n_looks > 0;

  RecordWriter w(buf, EvalTargetRec::kName);
  w.u16(EvalTargetRec::kRec);
  w.u32(r.target_id);
  w.code(r.cls);
  w.str(r.class_id);
  w.f64(r.weight);
  w.u8(r.decl_waveform);
  w.f64(r.rcs_mean_m2);
  w.i64(r.t_spawn_us);
  w.i64(r.t_end_us);
  w.code(r.end_reason);
  w.i64(r.t_cue_us);
  w.i64(r.t_in_us);
  w.i64(r.t_out_g_us);
  w.code(r.out_reason);
  w.code(r.state);
  w.code(r.cause);
  w.code(r.sub);
  w.code(r.sub_cov);
  w.i64(r.t_evt_us);
  w.u32(r.primary_track_id);
  w.i64(r.t_conf_us);
  w.i64(r.t_mis_us);
  w.i32(r.n_swap);
  w.i64(r.t_f1_us);
  w.i64(r.t_del_us);
  w.code(r.del_reason);
  w.i64(r.lambda_del_us);
  w.i64(r.lambda_vis_us);
  w.i64(r.waste_time_us);
  w.f64(r.waste_energy_j);
  w.f64(r.tc);
  w.i64(r.n_acc);
  w.f64(r.sse_pos_m2);
  w.f64(r.sse_vel_m2ps2);
  w.u8(static_cast<std::uint8_t>(n_man));
  w.f64s(r.sse_pos_man_m2);
  w.i64s(r.n_acc_man);
  w.i64(r.n_pt);
  w.f64(r.sse_ptr_m2);
  w.f64(r.sse_ptx_m2);
  w.f64(r.sum_nu);
  w.f64(r.sum_ploss_db);
  w.f64(r.sum_nees3);
  w.f64(r.sum_nees6);
  w.i64(r.n_nees);
  w.f64(r.sum_nis);
  w.i64(r.n_nis);
  w.i64(r.n_looks);
  w.f64(r.energy_j);
  w.f64(r.radar_time_s);
  w.boolean(r.has_cost);
  w.f64_if(r.has_cost, r.e_bar_jps);
  w.f64_if(r.has_cost, r.t_bar);
  w.f64_if(r.has_cost, r.c1);
  w.f64_if(r.has_cost, r.c2);
  w.f64_if(samp, r.t_samp_s);
  w.i32(r.n_dl_miss);
  w.i32(r.n_pl);
  w.f64s(r.sse_vel_man_m2ps2);
  w.i64(r.t_ref_us);
  w.i64(r.covexit_residual_us);
  w.f64(r.tc_any);
  w.i64(r.n_grid_cov);
  w.i64(r.n_lowelev);
  w.f64(r.sse_acc_m2ps4);
  w.i64(r.n_grid);
  w.f64(r.sse_pos_grid_m2);
  w.f64(r.sse_vel_grid_m2ps2);
  w.f64(r.sse_acc_grid_m2ps4);
  w.i32(r.n_man_on);
  w.i32(r.n_man_undet);
  w.i64(r.sum_lambda_man_us);
  w.i32(r.n_norow);
  return w.bytes();
}

std::span<const std::byte> encode(const EvalMetricRec& r, RecordBuffer& buf) {
  // CH12 12.6.4 form table: RATIO and RMS fill a and b, MEAN fills y, QUANT and COUNT fill none of them.
  // A cell the form leaves empty is 0.0 whatever the row holds (a QUANT row may carry Q_p in y), so the
  // record cannot differ from the summary.csv rule.
  // SPEC-GAP: the table has no KM or AJ row (those forms have no run value and no summary.csv row,
  // 12.6.4); they are treated like COUNT, and so is the code 0.
  const bool sums = r.form == Form::RATIO || r.form == Form::RMS;
  const bool mean = r.form == Form::MEAN;
  RecordWriter w(buf, EvalMetricRec::kName);
  w.u16(EvalMetricRec::kRec);
  w.u32(r.e);
  w.str(r.metric);
  w.str(r.group);
  w.code(r.form);
  w.boolean(r.defined);
  w.f64_if(sums && r.a.has_value(), r.a.value_or(0.0));
  w.f64_if(sums && r.b.has_value(), r.b.value_or(0.0));
  w.f64_if(mean && r.y.has_value(), r.y.value_or(0.0));
  w.i64(r.n);
  return w.bytes();
}

std::span<const std::byte> encode(const EvalQuantRec& r, RecordBuffer& buf) {
  if (r.pairs.size() > std::numeric_limits<std::uint32_t>::max())
    throw std::length_error("eval/QUANT: n_pairs does not fit u32");
  for (std::size_t i = 1; i < r.pairs.size(); ++i) {
    const double lo = r.pairs[i - 1].value;
    const double hi = r.pairs[i].value;
    // A non-finite value is left to the writer, so that it is reported as E-NUM NONFINITE.
    if (std::isfinite(lo) && std::isfinite(hi) && !(lo < hi))
      throw std::invalid_argument("eval/QUANT: pair values are not strictly ascending");
  }
  RecordWriter w(buf, EvalQuantRec::kName);
  w.u16(EvalQuantRec::kRec);
  w.u32(r.e);
  w.u32(static_cast<std::uint32_t>(r.pairs.size()));
  for (const QuantPair& p : r.pairs) {
    w.f64(p.value);
    w.u64(p.count);
  }
  return w.bytes();
}

}  // namespace sim::core::records
