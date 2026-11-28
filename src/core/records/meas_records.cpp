// SPDX-License-Identifier: MIT
// src/core/records/meas_records.cpp. Encoders of meas/1 (CH12 12.8.3).
#include "core/records/meas_records.hpp"

namespace sim::core::records {

std::span<const std::byte> encode(const MeasDetRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, MeasDetRec::kName);
  w.u16(MeasDetRec::kRec);
  w.u64(r.det_id);
  w.i64(r.start_us);
  w.u8(r.idx);
  w.u8(r.k_int);
  w.i32(r.bin);
  w.f64(r.snr_lin);
  w.f64(r.range_m);
  w.f64(r.b_rad);
  w.f64(r.e_rad);
  w.f64(r.r_b_lin);
  w.f64(r.r_e_lin);
  w.f64(r.sigma_r_m);
  w.f64(r.sigma_b_rad);
  w.f64(r.sigma_e_rad);
  w.f64(r.rho_be);
  w.i64(r.t_meas_us);
  w.code(r.angle_src);
  w.boolean(r.domain_warn);
  w.u32(r.provenance);
  w.boolean(r.merged);
  w.boolean(r.false_alarm);
  w.u8(r.n_contrib);
  return w.bytes();
}

std::span<const std::byte> encode(const MeasTruthRowRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, MeasTruthRowRec::kName);
  w.u16(MeasTruthRowRec::kRec);
  w.i64(r.start_us);
  w.u8(r.idx);
  w.u32(r.target_id);
  w.i64(r.t_truth_us);
  w.f64(r.range_m);
  w.f64(r.b_rad);
  w.f64(r.e_rad);
  w.f64(r.vr_mps);
  w.i32(r.bin);
  w.f64(r.rcs_m2);
  w.f64(r.snr_mean_lin);
  w.f64(r.snr_inst_lin);
  w.f64(r.sigma_lin);
  w.f64(r.pointing_loss_db);
  w.f64(r.scan_gain_db);
  w.f64(r.doppler_loss_db);
  w.u32(r.illum);
  w.boolean(r.has_obs);
  w.f64_if(r.has_obs, r.obs_snr_lin);
  return w.bytes();
}

}  // namespace sim::core::records
