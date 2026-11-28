// SPDX-License-Identifier: MIT
// src/core/records/truth_records.cpp. Encoders of truth/1 (CH12 12.8.3).
#include "core/records/truth_records.hpp"

namespace sim::core::records {

std::span<const std::byte> encode(const TruthSampleRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TruthSampleRec::kName);
  w.u16(TruthSampleRec::kRec);
  w.u32(r.target_id);
  w.i64(r.t_us);
  w.vec(r.p_enu_m);
  w.vec(r.v_enu_mps);
  w.vec(r.a_enu_mps2);
  return w.bytes();
}

std::span<const std::byte> encode(const TruthSpawnRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TruthSpawnRec::kName);
  w.u16(TruthSpawnRec::kRec);
  w.u32(r.target_id);
  w.i64(r.t_us);
  w.code(r.cls);
  w.f64(r.rcs_mean_m2);
  w.vec(r.p_enu_m);
  w.vec(r.v_enu_mps);
  return w.bytes();
}

std::span<const std::byte> encode(const TruthEndRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TruthEndRec::kName);
  w.u16(TruthEndRec::kRec);
  w.u32(r.target_id);
  w.i64(r.t_us);
  w.code(r.reason);
  return w.bytes();
}

}  // namespace sim::core::records
