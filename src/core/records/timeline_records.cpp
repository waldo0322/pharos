// SPDX-License-Identifier: MIT
// src/core/records/timeline_records.cpp. Encoders of timeline/1 (CH12 12.8.3).
#include "core/records/timeline_records.hpp"

namespace sim::core::records {

std::span<const std::byte> encode(const TimelineDwellRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TimelineDwellRec::kName);
  w.u16(TimelineDwellRec::kRec);
  w.i64(r.start_us);
  w.i64(r.end_us);
  w.code(r.task_kind);
  w.u32(r.track_id);
  w.u64(r.job_id);
  w.u8(r.idx);
  w.u8(r.k);
  w.u8(r.waveform);
  w.code(r.combine);
  w.f64(r.b_hat_rad);
  w.f64(r.e_hat_rad);
  w.f64(r.r_hat_m);
  w.f64(r.gate_half_m);
  w.f64(r.threshold_lin);
  return w.bytes();
}

std::span<const std::byte> encode(const TimelineJobRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TimelineJobRec::kName);
  w.u16(TimelineJobRec::kRec);
  w.i64(r.t_us);
  w.u64(r.job_id);
  w.code(r.task_kind);
  w.u32(r.track_id);
  w.code(r.state);
  w.code(r.end_cause);
  w.i64(r.release_us);
  w.i64(r.deadline_us);
  w.i64(r.start_us);
  w.i64(r.end_us);
  w.u8(r.k);
  w.boolean(r.clamped);
  return w.bytes();
}

std::span<const std::byte> encode(const TimelineStopRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TimelineStopRec::kName);
  w.u16(TimelineStopRec::kRec);
  w.i64(r.start_us);
  w.i64(r.end_us);
  w.code(r.stop_kind);
  return w.bytes();
}

std::span<const std::byte> encode(const TimelineReservedRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TimelineReservedRec::kName);
  w.u16(TimelineReservedRec::kRec);
  w.i64(r.start_us);
  w.i64(r.end_us);
  w.u64(r.block_no);
  return w.bytes();
}

std::span<const std::byte> encode(const TimelineCountRec& r, RecordBuffer& buf) {
  RecordWriter w(buf, TimelineCountRec::kName);
  w.u16(TimelineCountRec::kRec);
  w.u32(r.plugin_index);
  w.str(r.counter);
  w.f64(r.value);
  return w.bytes();
}

}  // namespace sim::core::records
