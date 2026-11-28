// SPDX-License-Identifier: MIT
// src/core/records/timeline_records.hpp (sim_core, internal). Records of the stream timeline/1
// (CH12 12.8.3) and their encoders. Fields in table order with the CH12 field names. Angles are
// BE rad (CH12 12.8.3).
#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include <pharos/types.hpp>

#include "core/records/codes.hpp"
#include "core/records/record_writer.hpp"

namespace sim::core::records {

struct TimelineDwellRec {  // rec 1 DWELL, 77 bytes: one DwellCommand at DWELL_START, before the sensor runs
  static constexpr StreamId kStream = StreamId::TIMELINE;
  static constexpr std::uint16_t kRec = 1;
  static constexpr const char* kName = "timeline/DWELL";
  Time start_us;
  Time end_us;
  TaskKind task_kind;
  TrackId track_id;
  JobId job_id;
  std::uint8_t idx;       // dwell index in the look
  std::uint8_t k;         // dwells of the look
  std::uint8_t waveform;
  Combine combine;
  double b_hat_rad;
  double e_hat_rad;
  double r_hat_m;
  double gate_half_m;
  double threshold_lin;
};

struct TimelineJobRec {  // rec 2 JOB, 62 bytes: the job enters a terminal state (or is left at T_end)
  static constexpr StreamId kStream = StreamId::TIMELINE;
  static constexpr std::uint16_t kRec = 2;
  static constexpr const char* kName = "timeline/JOB";
  Time t_us;
  JobId job_id;
  TaskKind task_kind;
  TrackId track_id;
  JobState state;
  JobEndCause end_cause;
  Time release_us;
  Time deadline_us;
  Time start_us = kNoTimeUs;  // looks.csv columns 12 and 13 may be empty (CH12 12.5.2): kNoTimeUs
  Time end_us = kNoTimeUs;
  std::uint8_t k;
  bool clamped;
};

struct TimelineStopRec {  // rec 3 STOP, 20 bytes
  static constexpr StreamId kStream = StreamId::TIMELINE;
  static constexpr std::uint16_t kRec = 3;
  static constexpr const char* kName = "timeline/STOP";
  Time start_us;
  Time end_us;
  StopKind stop_kind;
};

struct TimelineReservedRec {  // rec 4 RESERVED, 26 bytes
  static constexpr StreamId kStream = StreamId::TIMELINE;
  static constexpr std::uint16_t kRec = 4;
  static constexpr const char* kName = "timeline/RESERVED";
  Time start_us;
  Time end_us;
  std::uint64_t block_no;
};

struct TimelineCountRec {  // rec 5 COUNT, 18 + L bytes: one plugin counter total at run end
  static constexpr StreamId kStream = StreamId::TIMELINE;
  static constexpr std::uint16_t kRec = 5;
  static constexpr const char* kName = "timeline/COUNT";
  std::uint32_t plugin_index;
  std::string_view counter;  // UTF-8, L bytes
  double value;
};

std::span<const std::byte> encode(const TimelineDwellRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const TimelineJobRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const TimelineStopRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const TimelineReservedRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const TimelineCountRec& r, RecordBuffer& buf);

}  // namespace sim::core::records
