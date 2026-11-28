// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/core/records/eval_records.hpp (internal, truth side). Records of the stream eval/1 (CH12 12.8.3) and
// their encoders: EVENT = one eval_events.csv row, TARGET = one targets.csv row, METRIC = one summary.csv
// row, QUANT = one quant.csv metric group. Fields in table order with the CH12 field names
// (class -> cls). Angles BE rad, positions and velocities ENU.
// SPEC-GAP: these encoders are sim_eval code (CH02 2.2.5); see truth_records.hpp for where the tree keeps
// them and why the guard above is enough until they move. The record bus of sim_log encodes METRIC
// (CH02 2.4.4 emit_run_metrics), so EvalMetricRec and its encoder must be split off before this header moves to
// src/eval/.
//
// Fields whose "no value" encoding is not zero (CH12 12.8.3: TargetId 0xFFFFFFFF, times -1) have that
// encoding as their default, so a value-initialised record that a producer leaves unset says "no value"
// instead of target 0 or t = 0.

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include <pharos/types.hpp>

#include "core/records/codes.hpp"
#include "core/records/record_writer.hpp"

namespace sim::core::records {

struct EvalEventRec {  // rec 1 EVENT, 88 bytes
  static constexpr StreamId kStream = StreamId::EVAL;
  static constexpr std::uint16_t kRec = 1;
  static constexpr const char* kName = "eval/EVENT";
  Time t_us;        // processing time of the record
  Time t_evt_us;    // event time of the decision (CH12 12.6.5)
  EvalKind kind;
  std::uint32_t target_id;
  TrackId track_id;
  Cause cause;
  Sub sub;
  CovReason sub_cov;    // coverage reason when sub = COVERAGE (CH12 12.6.5 column 9)
  std::uint8_t axes;    // F1 bit mask kAxisB | kAxisE | kAxisR | kAxisA
  bool has_err;         // false: the six reals below are encoded as 0.0
  double dr_m;
  double db_rad;
  double de_rad;
  double thb_rad;
  double the_rad;
  double dn;
  std::uint32_t swap_to = kNoTarget;  // kNoTarget unless kind = EVAL_SWAP (written as given)
};

struct EvalTargetRec {  // rec 2 TARGET, 449 + L + 24 n_man bytes
  static constexpr StreamId kStream = StreamId::EVAL;
  static constexpr std::uint16_t kRec = 2;
  static constexpr const char* kName = "eval/TARGET";
  std::uint32_t target_id;
  TargetClass cls;           // field "class"
  std::string_view class_id;
  double weight;
  std::uint8_t decl_waveform;
  double rcs_mean_m2;
  Time t_spawn_us;
  Time t_end_us;
  TruthEndReason end_reason;
  // The 12 times that may be empty in targets.csv (CH12 12.6.2 columns 11-13, 19, 21, 22, 24, 25, 27, 28, 67,
  // 68) default to kNoTimeUs.
  Time t_cue_us = kNoTimeUs;
  Time t_in_us = kNoTimeUs;
  Time t_out_g_us = kNoTimeUs;
  OutReason out_reason;
  EvalState state;
  Cause cause;
  Sub sub;
  CovReason sub_cov;
  Time t_evt_us = kNoTimeUs;
  TrackId primary_track_id;
  Time t_conf_us = kNoTimeUs;
  Time t_mis_us = kNoTimeUs;
  std::int32_t n_swap;
  Time t_f1_us = kNoTimeUs;
  Time t_del_us = kNoTimeUs;
  TrackEndReason del_reason;
  Time lambda_del_us = kNoTimeUs;
  Time lambda_vis_us = kNoTimeUs;
  Time waste_time_us;
  double waste_energy_j;
  double tc;
  std::int64_t n_acc;
  double sse_pos_m2;
  double sse_vel_m2ps2;
  // n_man = the size of the three per-threshold arrays (declared maneuver thresholds, 1 - 4);
  // all three must have the same size (std::invalid_argument otherwise).
  std::span<const double> sse_pos_man_m2;
  std::span<const std::int64_t> n_acc_man;
  std::int64_t n_pt;
  double sse_ptr_m2;
  double sse_ptx_m2;
  double sum_nu;
  double sum_ploss_db;
  double sum_nees3;
  double sum_nees6;
  std::int64_t n_nees;
  double sum_nis;
  std::int64_t n_nis;
  std::int64_t n_looks;
  double energy_j;
  double radar_time_s;
  bool has_cost;        // false (H_i = 0): e_bar_jps, t_bar, c1, c2, t_samp_s are encoded as 0.0
  double e_bar_jps;
  double t_bar;
  double c1;
  double c2;
  double t_samp_s;      // also encoded as 0.0 when n_looks = 0
  std::int32_t n_dl_miss;
  std::int32_t n_pl;
  std::span<const double> sse_vel_man_m2ps2;
  Time t_ref_us = kNoTimeUs;
  Time covexit_residual_us = kNoTimeUs;
  double tc_any;
  std::int64_t n_grid_cov;
  std::int64_t n_lowelev;
  double sse_acc_m2ps4;
  std::int64_t n_grid;
  double sse_pos_grid_m2;
  double sse_vel_grid_m2ps2;
  double sse_acc_grid_m2ps4;
  std::int32_t n_man_on;
  std::int32_t n_man_undet;
  Time sum_lambda_man_us;
  std::int32_t n_norow;
};

struct EvalMetricRec {  // rec 3 METRIC, 49 + L1 + L2 bytes
  static constexpr StreamId kStream = StreamId::EVAL;
  static constexpr std::uint16_t kRec = 3;
  static constexpr const char* kName = "eval/METRIC";
  std::uint32_t e;            // 0 for a count row
  std::string_view metric;
  std::string_view group;
  Form form;
  bool defined;               // summary.csv value is defined
  // nullopt = empty CSV cell, encoded as 0.0. The encoder also writes 0.0 for a cell that form leaves
  // empty (CH12 12.6.4: RATIO, RMS write a and b; MEAN writes y), whatever it holds.
  std::optional<double> a;
  std::optional<double> b;
  std::optional<double> y;
  std::int64_t n;
};

struct QuantPair {
  double value;
  std::uint64_t count;
};

struct EvalQuantRec {  // rec 4 QUANT, 10 + 16 n_pairs bytes
  static constexpr StreamId kStream = StreamId::EVAL;
  static constexpr std::uint16_t kRec = 4;
  static constexpr const char* kName = "eval/QUANT";
  std::uint32_t e;
  std::span<const QuantPair> pairs;  // strictly ascending values (std::invalid_argument otherwise); may be empty
};

std::span<const std::byte> encode(const EvalEventRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const EvalTargetRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const EvalMetricRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const EvalQuantRec& r, RecordBuffer& buf);

}  // namespace sim::core::records
