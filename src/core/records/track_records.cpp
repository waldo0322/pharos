// SPDX-License-Identifier: MIT
// src/core/records/track_records.cpp. Encoders of track/1 (CH12 12.8.3).
#include "core/records/track_records.hpp"

#include <stdexcept>

namespace sim::core::records {

std::span<const std::byte> encode(const TrackInitRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TrackInitRec::kName);
  w.u16(TrackInitRec::kRec);
  w.u32(r.track_id);
  w.i64(r.t_us);
  w.code(r.cause);
  w.u64(r.source_id);
  return w.bytes();
}

std::span<const std::byte> encode(const TrackUpdateRec& r, RecordBuffer& buf) {
  if (r.mu.size() > 255) throw std::length_error("track/UPDATE: n_modes does not fit u8");
  RecordWriter w(buf, TrackUpdateRec::kName);
  w.u16(TrackUpdateRec::kRec);
  w.u32(r.track_id);
  w.i64(r.t_post_us);
  w.u64(r.det_id);
  w.boolean(r.opportunistic);
  w.vec(r.x);
  w.f64s(r.p_ut);
  w.u8(static_cast<std::uint8_t>(r.mu.size()));
  w.f64s(r.mu);
  w.boolean(r.has_p);
  w.f64_if(r.has_p, r.p_exist);
  w.f64(r.nis);
  return w.bytes();
}

std::span<const std::byte> encode(const TrackMissRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TrackMissRec::kName);
  w.u16(TrackMissRec::kRec);
  w.u32(r.track_id);
  w.i64(r.t_us);
  w.u64(r.job_id);
  w.boolean(r.has_p);
  w.f64_if(r.has_p, r.p_exist);
  w.f64_if(r.has_p, r.pd_hat_used);
  w.i32(r.cons_miss);
  return w.bytes();
}

std::span<const std::byte> encode(const TrackConfirmRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TrackConfirmRec::kName);
  w.u16(TrackConfirmRec::kRec);
  w.u32(r.track_id);
  w.i64(r.t_us);
  w.f64(r.p_exist);
  return w.bytes();
}

std::span<const std::byte> encode(const TrackEndRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TrackEndRec::kName);
  w.u16(TrackEndRec::kRec);
  w.u32(r.track_id);
  w.i64(r.t_us);
  w.code(r.reason);
  return w.bytes();
}

std::span<const std::byte> encode(const TrackInitStateRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TrackInitStateRec::kName);
  w.u16(TrackInitStateRec::kRec);
  w.u32(r.track_id);
  w.i64(r.t_post_us);
  w.vec(r.x);
  w.f64s(r.p_ut);
  return w.bytes();
}

}  // namespace sim::core::records
