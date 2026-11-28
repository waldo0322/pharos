// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/stats/target_terms.hpp (sim_eval). Target-level metrics of CH11 11.10.12 item 8: the metric table of
// 11.10.10 (form per metric number e), the per-target numerator / denominator table of 11.12, run sums of one target
// class (class rows, CH12 12.10.4), the survival samples of the KM / AJ forms, and the record of the common survival
// sets K_{A,B} and K^all_{A,B,e} of EQ-11-023 that paired accuracy comparisons fill (paired.hpp pair_survivors).
//
// TargetRow is this unit's own input record: the fields of EvalTargetRecord (11.12, written by the evaluator unit
// at the same time) that the table reads, with the same names. Absent times are -1 as in 11.12.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "eval/stats/stat_types.hpp"
#include "eval/stats/survival.hpp"

namespace sim::eval::stats {

enum class TargetState : std::uint8_t { kFailed, kCensored, kExcluded };
enum class Cause : std::uint8_t { kNone, kF0, kF1, kF2a, kF2b, kF3 };
enum class AccSampleSet : std::uint8_t { kMaintained, kPreFailure };  // evaluation.acc.sample_set
enum class CostSampleSet : std::uint8_t { kMaintained, kAll };        // evaluation.cost.sample_set

struct TargetRow {
  std::uint32_t target_id = 0;
  std::string class_id;
  double weight = 1.0;
  TargetState state = TargetState::kCensored;
  Cause cause = Cause::kNone;
  std::string sub;                      // sub-reason token (COVEXIT_PRED, ...)
  std::int64_t t_in_us = -1;
  std::int64_t t_out_g_us = -1;
  std::int64_t t_ref_us = -1;
  std::int64_t t_end_us = -1;
  std::int64_t t_evt_us = -1;
  std::uint32_t primary_track_id = 0;   // 0: none
  std::int64_t t_conf_us = -1;
  std::int64_t t_mis_us = -1;
  std::int64_t t_f1_us = -1;
  std::int64_t t_del_us = -1;
  std::int64_t lambda_del_us = -1;
  std::int64_t covexit_residual_us = -1;
  double tc = 0.0;
  double tc_any = 0.0;
  std::int64_t n_grid_cov = 0;
  std::int64_t n_lowelev = 0;
  std::int64_t n_acc = 0;
  double sse_pos_m2 = 0.0;
  double sse_vel_m2ps2 = 0.0;
  double sse_acc_m2ps4 = 0.0;
  std::vector<double> sse_pos_man_m2;         // per manoeuvre threshold
  std::vector<double> sse_vel_man_m2ps2;
  std::vector<std::int64_t> n_acc_man;
  std::int64_t n_grid = 0;
  double sse_pos_grid_m2 = 0.0;
  double sse_vel_grid_m2ps2 = 0.0;
  double sse_acc_grid_m2ps4 = 0.0;
  std::int64_t n_man_on = 0;
  std::int64_t n_man_undet = 0;
  std::int64_t sum_lambda_man_us = 0;
  std::int64_t n_pt = 0;
  double sse_ptr_m2 = 0.0;
  double sse_ptx_m2 = 0.0;
  double sum_nu = 0.0;
  std::int64_t n_pl = 0;
  double sum_ploss_db = 0.0;
  double sum_nees3 = 0.0;
  double sum_nees6 = 0.0;
  std::int64_t n_nees = 0;
  double sum_nis = 0.0;
  std::int64_t n_nis = 0;
  std::int64_t n_looks = 0;
  double e_bar_jps = 0.0;
  double t_bar = 0.0;
  double c1 = 0.0;
  double c2 = 0.0;
  double t_samp_s = 0.0;
  std::int64_t n_dl_miss = 0;
};

// Row of the 11.10.10 table needed by the statistics. p: fixed quantile level (69 - 72; 1 for 31, 33, 77), or
// -1 when it comes from evaluation.rt.quantiles (28 - 30). no_interval: rows 31, 33, 77 (method NONE).
struct MetricInfo {
  bool known = false;
  Form form = Form::kRatio;
  bool target_level = false;  // 11.10.12 item 8: also written per target class
  double p = -1.0;
  bool no_interval = false;
};
[[nodiscard]] MetricInfo metric_info(std::int64_t e) noexcept;

// a_i and b_i of the 11.12 table for target row t (MEAN metric 8: a is the value added to y_rho, b is 1). nullopt:
// the row is not in the metric's target set, or the metric has no per-target term (form KM / AJ, or a run-level
// metric). Each term is one binary64 operation; integer differences are exact in int64 first (CH12 12.10.4).
struct TargetTerm {
  double a = 0.0;
  double b = 0.0;
};
[[nodiscard]] std::optional<TargetTerm> target_term(std::int64_t e, const TargetRow& t, AccSampleSet acc,
                                                    CostSampleSet cost);

// The run record of metric e over the rows of one run whose class is cls (all rows if cls is empty), added in
// TargetId order from 0.0 (CH12 12.10.4). n follows the n rule of CH12 12.6.4 (RATIO: rows added, RMS: b,
// MEAN: 1 if defined); n_targets counts the run's evaluated rows of the class. Metric 8 has y defined iff the class
// has an evaluated row in the run: that is the class-row rule. The ALL row of metric 8 takes y from the run summary,
// where S_omega = 0 is defined for a run without evaluated targets (EQ-11-024), so it does not use this with an empty
// class for such a run.
[[nodiscard]] RunMetric class_run_metric(std::int64_t e, std::int64_t run, std::span<const TargetRow> rows,
                                         std::string_view cls, AccSampleSet acc, CostSampleSet cost);

// The sorted, de-duplicated class_id values of the evaluated rows (state != EXCLUDED).
[[nodiscard]] std::vector<std::string> classes_of(std::span<const TargetRow> rows);

// Survival samples of the KM / AJ forms (11.12 table: rows 74, 75, 100 - 249) of one run's rows of class cls.
// e = 74: acquisition delay; 75: deletion delay after F1; 100 - 249: (T_i, delta_i, J_i) in microseconds.
[[nodiscard]] std::vector<SurvivalSample> survival_samples(std::int64_t e, std::span<const TargetRow> rows,
                                                           std::string_view cls);

// EQ-11-023: the target rows of two arms in one common run that the pairs (rho, i) of K_{A,B} (MAINTAINED: both arms did
// not fail i) or K^all_{A,B,e} (PRE-FAILURE: b_{rho,i,e} > 0 in both arms) keep, matched by target_id, in TargetId
// order (paired.hpp pair_survivors). surv counts the kept pairs.
struct CommonSurvival {
  std::vector<TargetRow> a;
  std::vector<TargetRow> b;
  std::int64_t surv = 0;
};

}  // namespace sim::eval::stats
