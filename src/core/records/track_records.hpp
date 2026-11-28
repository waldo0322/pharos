// SPDX-License-Identifier: MIT
// src/core/records/track_records.hpp (sim_core, internal). Records of the stream track/1 (CH12 12.8.3)
// and their encoders. Fields in table order with the CH12 field names (P_ut -> p_ut, lower case by
// the CH02 2.2a.1 name rule). State order [p_e, p_n, p_u, v_e, v_n, v_u] (CH07 EQ-07-031), ENU.
#pragma once

#include <array>
#include <cstdint>
#include <span>

#include <pharos/types.hpp>

#include "core/records/codes.hpp"
#include "core/records/record_writer.hpp"

namespace sim::core::records {

using UpperTriangle6 = std::array<double, 21>;

// EQ-12-005: pi(i, j) = 6i - i(i-1)/2 + (j - i), 0 <= i <= j <= 5.
constexpr int ut_index(int i, int j) noexcept { return 6 * i - i * (i - 1) / 2 + (j - i); }

// Upper triangle of P in EQ-12-005 order (row-major over i <= j). P is not checked for symmetry.
constexpr UpperTriangle6 upper_triangle(const Mat<6, 6>& p) noexcept {
  UpperTriangle6 u{};
  for (int i = 0; i < 6; ++i)
    for (int j = i; j < 6; ++j) u[static_cast<std::size_t>(ut_index(i, j))] = p.m[i][j];
  return u;
}

struct TrackInitRec {  // rec 1 INIT, 24 bytes: TRACK_INIT
  static constexpr StreamId kStream = StreamId::TRACK;
  static constexpr std::uint16_t kRec = 1;
  static constexpr const char* kName = "track/INIT";
  TrackId track_id;
  Time t_us;
  InitCause cause;
  std::uint64_t source_id;  // cue_id (CH05 Cue.cue_id, CH12 12.8.3)
};

struct TrackUpdateRec {  // rec 2 UPDATE, 257 + 8 n_modes bytes: one IMM_UPDATE
  static constexpr StreamId kStream = StreamId::TRACK;
  static constexpr std::uint16_t kRec = 2;
  static constexpr const char* kName = "track/UPDATE";
  TrackId track_id;
  Time t_post_us;
  DetectionId det_id;        // first detection of the update only (CH12 12.8.3)
  bool opportunistic;
  Vec<6> x;
  UpperTriangle6 p_ut;
  std::span<const double> mu;  // mode probabilities in logmeta.tracker_modes order; n_modes = mu.size() <= 255
  bool has_p;                  // false: the track keeps no existence probability, p_exist is encoded as 0.0
  double p_exist;              // value when the record is made
  double nis;                  // 3-D gate statistic of the first detection; always defined
};

struct TrackMissRec {  // rec 3 MISS, 43 bytes: own-look miss
  static constexpr StreamId kStream = StreamId::TRACK;
  static constexpr std::uint16_t kRec = 3;
  static constexpr const char* kName = "track/MISS";
  TrackId track_id;
  Time t_us;
  JobId job_id;
  bool has_p;           // false: p_exist and pd_hat_used are encoded as 0.0
  double p_exist;
  double pd_hat_used;
  std::int32_t cons_miss;
};

struct TrackConfirmRec {  // rec 4 CONFIRM, 22 bytes: TRACK_CONFIRM
  static constexpr StreamId kStream = StreamId::TRACK;
  static constexpr std::uint16_t kRec = 4;
  static constexpr const char* kName = "track/CONFIRM";
  TrackId track_id;
  Time t_us;
  double p_exist;
};

struct TrackEndRec {  // rec 5 END, 16 bytes: track termination
  static constexpr StreamId kStream = StreamId::TRACK;
  static constexpr std::uint16_t kRec = 5;
  static constexpr const char* kName = "track/END";
  TrackId track_id;
  Time t_us;
  TrackEndReason reason;
};

struct TrackInitStateRec {  // rec 6 INIT_STATE, 230 bytes: IMM_INITIALISE (CH07 7.7.4)
  static constexpr StreamId kStream = StreamId::TRACK;
  static constexpr std::uint16_t kRec = 6;
  static constexpr const char* kName = "track/INIT_STATE";
  TrackId track_id;
  Time t_post_us;  // t_ref of the last fix
  Vec<6> x;        // x_LS
  UpperTriangle6 p_ut;  // P_LS
};

std::span<const std::byte> encode(const TrackInitRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const TrackUpdateRec& r, RecordBuffer& buf);  // std::length_error above 255 modes
std::span<const std::byte> encode(const TrackMissRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const TrackConfirmRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const TrackEndRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const TrackInitStateRec& r, RecordBuffer& buf);

}  // namespace sim::core::records
