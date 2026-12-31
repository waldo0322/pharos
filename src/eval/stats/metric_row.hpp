// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/stats/metric_row.hpp (sim_eval). MetricRow of CH11 11.10.12 / 11.12 (22 columns in CH12
// batch_cells.csv) and the builders that apply the interval methods of 11.10.1:
//   desc_row      DESC row of a RATIO / RMS / MEAN / QUANT metric, for group ALL or CLASS:<class>
//   survival_row  DESC row of a KM / AJ metric (74, 75, 100 - 249) from pooled target samples (11.10.9)
//   decision_row  DECISION row from a CellDecision (EQ-11-045); per_class_max_row for the PER_CLASS_MAX row
// Paired-comparison rows are PairRow in paired.hpp.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "eval/stats/bootstrap.hpp"
#include "eval/stats/decision.hpp"
#include "eval/stats/stat_types.hpp"
#include "eval/stats/survival.hpp"

namespace sim::eval::stats {

// Cell-level facts the rows repeat.
struct CellInfo {
  std::int64_t cell = 0;
  std::string arm;
  std::int64_t n_ok = 0;        // OK runs of the cell (both stages)
  std::int64_t n_abort = 0;     // ABORT_* runs
  std::int64_t n_rejected = 0;  // REJECTED runs
  std::int64_t stage_max = 1;
  bool exploratory = false;
  bool single_target = false;   // at least one OK run and N_rho <= 1 in every OK run (11.10.1)
};

struct MetricRow {
  std::int64_t cell = 0;
  std::string arm;
  RowKind kind = RowKind::kDesc;
  std::optional<std::int64_t> e;
  std::string metric;           // CH12 metric token
  std::string group = "ALL";    // ALL, CLASS:<class>, PER_CLASS_MAX
  Form form = Form::kRatio;
  std::optional<double> estimate;
  std::optional<double> ci_lo;
  std::optional<double> ci_hi;
  CiMethod method = CiMethod::kNone;
  std::optional<double> ci_level;
  std::int64_t n_runs = 0;
  std::int64_t n_targets = 0;
  std::int64_t n_samples = 0;
  std::int64_t n_ok = 0;
  std::int64_t n_abort = 0;
  std::int64_t n_rejected = 0;
  std::int64_t stage_max = 1;
  std::optional<Decision> decision;
  bool exploratory = false;
  Warnings warnings;
};

struct RowSpec {
  std::int64_t e = 0;
  std::string metric;
  std::string group = "ALL";
  Form form = Form::kRatio;
  double p = 0.0;            // QUANT level
  bool no_interval = false;  // rows 31, 33, 77
};

// DESC row over the cell's OK runs (ascending run number). MEAN uses the runs with has_y. Interval: NONE for R <= 1,
// an undefined estimate, no_interval or a quantile of too few values; CP for metrics 1 - 7 and 63 of a single-target
// cell, DEC_MAX for them in another cell with few runs, events or targets without one (EQ-11-058); BOOT_PCT otherwise
// (NONE with W-BOOTUNDEF when the bootstrap gives no interval).
[[nodiscard]] MetricRow desc_row(const CellInfo& cell, const RowSpec& spec, std::span<const RunMetric> ok_runs,
                                 const StatParams& p, IndexCache& cache);

// Survival inputs of one OK run (ascending run number): the run's samples of the row (survival_samples()).
struct RunSurvival {
  std::int64_t run = 0;
  std::vector<SurvivalSample> samples;
  std::int64_t n_targets = 0;  // evaluated target rows of the run (of the class for a class row)
};
struct SurvivalSpec {
  std::int64_t e = 0;          // 74, 75 (KM median), 100 + j (S-hat), 200 + 10 q' + j (CIF-hat of cause q')
  std::string metric;
  std::string group = "ALL";
  std::int64_t tau_us = 0;     // report time tau_j of evaluation.survival.report_times_s (100 - 249), llround(1e6 tau_j)
                               // (CH11 11.10.9)
};
[[nodiscard]] MetricRow survival_row(const CellInfo& cell, const SurvivalSpec& spec, std::span<const RunSurvival> runs,
                                     const StatParams& p, IndexCache& cache);

// The value of a KM / AJ row on pooled samples (nullopt: no sample, or KM median undefined).
[[nodiscard]] std::optional<double> survival_value(const SurvivalSpec& spec, std::span<const SurvivalSample> pooled);

[[nodiscard]] MetricRow decision_row(const CellInfo& cell, std::int64_t e, std::string metric, std::string group,
                                     const CellDecision& d);
[[nodiscard]] MetricRow per_class_max_row(const CellInfo& cell, std::int64_t e, std::string metric,
                                          const PerClassMax& pcm, const CellDecision& pooled);

}  // namespace sim::eval::stats
