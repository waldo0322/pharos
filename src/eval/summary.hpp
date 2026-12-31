// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/summary.hpp (sim_eval). The run side of CH11 11.12: EvalTargetRecord values of one target (TargetResult)
// and the RunEvalSummary rows (CH12 12.6.4: 84 metric rows in ascending e, then the 27 count rows without WARN_COUNT)
// built from the target rows by the per-target terms (target_term in stats/target_terms.cpp), from rt_metrics and from
// the evaluator's run totals; the QUANT multisets for quant.csv (CH12 12.6.6).

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <pharos/types.hpp>

#include "core/records/codes.hpp"
#include "core/records/eval_records.hpp"
#include "eval/accuracy.hpp"
#include "eval/eval_config.hpp"
#include "eval/realtime.hpp"
#include "eval/rt_metrics.hpp"
#include "world/ids.hpp"

namespace sim::eval {

// One targets.csv row / eval TARGET record (CH11 11.12 EvalTargetRecord with the truth columns of CH12 12.6.2).
// Times without a value are -1; t_end_us is min(t_end,i, T_end).
struct TargetResult {
  world::TargetId target_id = 0;
  core::records::TargetClass cls = core::records::TargetClass::NONE;
  std::string class_id;
  double weight = 1.0;
  std::uint8_t decl_waveform = 0;
  double rcs_mean_m2 = 0.0;
  Time t_spawn_us = -1, t_end_us = -1;
  core::records::TruthEndReason end_reason = core::records::TruthEndReason::NONE;
  Time t_cue_us = -1, t_in_us = -1, t_out_g_us = -1;
  core::records::OutReason out_reason = core::records::OutReason::NONE;
  core::records::EvalState state = core::records::EvalState::NONE;
  core::records::Cause cause = core::records::Cause::NONE;
  core::records::Sub sub = core::records::Sub::NONE;
  core::records::CovReason sub_cov = core::records::CovReason::NONE;
  Time t_evt_us = -1;
  TrackId primary_track_id = 0;
  Time t_conf_us = -1, t_mis_us = -1;
  std::int32_t n_swap = 0;
  Time t_f1_us = -1, t_del_us = -1;
  core::records::TrackEndReason del_reason = core::records::TrackEndReason::NONE;
  Time lambda_del_us = -1, lambda_vis_us = -1;
  Time waste_time_us = 0;
  double waste_energy_j = 0.0;
  double tc = 0.0, tc_any = 0.0;
  Time t_ref_us = -1, covexit_residual_us = -1;
  std::int64_t n_grid_cov = 0, n_lowelev = 0;
  AccuracySums acc;
  std::int64_t n_looks = 0;
  double energy_j = 0.0, radar_time_s = 0.0;
  CostTerms cost{};
  std::int32_t n_dl_miss = 0;
};

// Run totals of the evaluator that are not target rows.
struct RunTotals {
  IntervalAccum primary_intervals;       // metrics 32 - 34, 71, 72: primary tracks, pairs starting in [t_a, t_evt)
  std::int64_t primary_gap_sum = 0;      // metric 35: sum of g_c over the primary tracks of the target set
  std::int64_t primary_gap_n = 0;
  bool gospa_defined = false;            // evaluation.gospa.enable = ON and at least one grid instant
  double gospa_mean = 0.0, gospa_loc = 0.0, gospa_miss = 0.0, gospa_false = 0.0;
  std::int64_t n_swap = 0;               // metric 56: swaps of every confirmed track
  std::int64_t n_false_tracks = 0;       // metric 59
  std::int64_t n_redundant_tracks = 0;   // metric 60
  std::int64_t n_track_looks = 0;        // metrics 88, 89: executed TRACK looks (denominator of both)
  std::int64_t n_close_looks = 0;        // metric 88: executed TRACK looks with another covered target in the look's
                                         // range gate and one-way beam at the first dwell start
  std::int64_t track_look_dwells = 0;    // metric 89: sum of k_J over the executed TRACK looks
  std::int64_t n_tracks = 0;             // N_TRACKS
  std::int64_t n_decisions = 0;          // N_DECISIONS
  Time t_end_us = 0;
};

struct QuantGroup {                      // one QUANT record / quant.csv metric group
  std::uint32_t e;
  std::vector<core::records::QuantPair> pairs;   // strictly ascending values; empty: no sample or not defined
};

// The rows are those of RunEvalSummary (CH02 2.4.4): a defined QUANT row carries Q_p in y, which the record bus writes
// in the value column (CH12 12.6.4). `value` repeats the value column of every row (EQ-12-015) for the GUI and tests.
struct SummaryOut {
  std::vector<core::records::EvalMetricRec> rows;   // summary.csv rows without WARN_COUNT
  std::vector<std::optional<double>> value;         // the value column of each row (EQ-12-015); nullopt = empty
  std::vector<QuantGroup> quant;                    // QUANT metrics in ascending e
};

[[nodiscard]] SummaryOut build_summary(std::span<const TargetResult> targets, const RtValues& rt,
                                       const RunTotals& run, const EvaluatorConfig& cfg);

}  // namespace sim::eval
