// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/stats/paired.hpp (sim_eval). Paired policy comparison of CH11 11.10.7 and the multiple-comparison
// adjustment of 11.10.8:
//   run set of a pair (stage-1 runs OK in both cells) and the stopped-pair rule (ADR-1104),
//   paired t interval and two-sided p (EQ-11-047), paired bootstrap of RATIO / RMS / QUANT (EQ-11-043),
//   run-value correlation r_AB, exact McNemar (EQ-11-048), Holm (EQ-11-050, used by the CH14 14.7 bundle decision),
//   and the paired-comparison row (CH11 11.10.7, CH12 12.10.3 batch_pairs.csv).

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "eval/stats/bootstrap.hpp"
#include "eval/stats/stat_types.hpp"
#include "eval/stats/target_terms.hpp"

namespace sim::eval::stats {

// EQ-11-047: D-bar, s_D and D-bar -/+ t_{1-a/2, R-1} s_D / sqrt(R) with a = 1 - level; p is the two-sided value
// 2 (1 - F_t(sqrt(R) |D-bar| / s_D; R - 1)) of CH11 11.10.7, at least 0 (nullopt for R < 2 or s_D = 0).
// s_D is exactly 0 when all differences are equal (11.10.7).
struct PairedT {
  std::int64_t r = 0;
  double mean = 0.0;
  double sd = 0.0;
  double se = 0.0;
  double t = 0.0;                // t_{1-a/2, R-1}
  std::optional<double> lo, hi;  // nullopt for R < 2
  std::optional<double> p;
};
[[nodiscard]] PairedT paired_t(std::span<const double> d, double level);

// EQ-11-048. p_2s two-sided, p_1s for "A fails more often". n10 + n01 = 0 gives 1 and 1. The sums are the log-domain
// binomial sum of CH11 11.10.3 at m = 1/2 (num::binom_cdf), with p_1s = Pr[Bin(n10 + n01, 1/2) <= n01].
struct McNemar {
  std::int64_t n10 = 0;
  std::int64_t n01 = 0;
  double p2s = 1.0;
  double p1s = 1.0;
};
[[nodiscard]] McNemar mcnemar(std::int64_t n10, std::int64_t n01);

// Pearson correlation of two run-value lists (11.10.7): nullopt for fewer than 3 pairs or a zero variance (one list
// with all values equal).
[[nodiscard]] std::optional<double> pearson(std::span<const double> x, std::span<const double> y);

// EQ-11-050 over the m p-values adjusted together. Ties in p are ordered by the caller's keys ids (byte order; the
// CH14 Algorithm 14.6 bundle passes "(TST id, sub)"). Outputs follow the input order.
struct Holm {
  std::vector<double> adjusted;
  std::vector<bool> reject;
};
[[nodiscard]] Holm holm(std::span<const double> p, std::span<const std::string> ids, double alpha);

// One stage-1 run of a cell in a paired comparison: status, N^max (scenario target count, for a stopped run of
// metric 1) and the run's metric record (ignored unless status is OK).
struct CellRun {
  RunStatus status = RunStatus::kOk;
  std::int64_t n_max = 0;
  RunMetric m;  // m.run is the run number (also for non-OK runs)
};

// Run set of 11.10.7 from the run numbers present in both cells: common = OK in both; stopped = neither REJECTED
// and at least one a deterministic stop (R^ab_{A,B}). A run REJECTED on either side is dropped from both.
struct PairRunSet {
  std::vector<std::int64_t> common;
  std::vector<std::int64_t> stopped;
};
[[nodiscard]] PairRunSet pair_run_set(std::span<const CellRun> a, std::span<const CellRun> b);

struct PairSpec {
  std::string hypothesis;            // pair.hypothesis
  std::int64_t cell_a = 0;           // compared arm (A)
  std::int64_t cell_b = 0;           // pair.base (B)
  std::int64_t e = 0;
  std::string metric;                // CH12 metric token
  Form form = Form::kRatio;
  double p_a = 0.0;                  // QUANT level of each cell (evaluation.rt.quantiles of its own configuration for
  double p_b = 0.0;                  // 28 - 30): theta_A and theta_B are each the cell's own estimate (EQ-11-047)
  bool single_target = false;        // each cell has an OK stage-1 run and N_rho <= 1 in all of them
  bool exploratory = false;
  std::optional<std::int64_t> n_surv;  // number of target pairs that both sample sets keep (EQ-11-023); the caller
                                       // passes the run metrics summed over them
};

// CH11 11.10.7 / CH12 12.10.3 batch_pairs.csv columns 1 - 17 (column 18 comparable is set by the campaign
// aggregation from the two cells).
struct PairRow {
  std::string hypothesis;
  std::int64_t cell_a = 0;
  std::int64_t cell_b = 0;
  std::int64_t e = 0;
  std::string metric;
  Form form = Form::kRatio;
  std::int64_t n_common = 0;
  std::optional<std::int64_t> n_surv;
  std::optional<double> diff;
  std::optional<double> ci_lo;
  std::optional<double> ci_hi;
  CiMethod method = CiMethod::kNone;
  std::optional<double> ci_level;
  std::optional<double> p;
  bool exploratory = false;
  std::optional<double> r_ab;
  std::int64_t n_abort = 0;      // stopped pairs |R^ab_{A,B}|
  std::int64_t n_undef = 0;      // undefined bootstrap replicates (count of W-BOOTUNDEF, not a column)
  Warnings warnings;
};

// The difference is theta_A - theta_B. a and b: the stage-1 runs of the two cells (any order). Bootstrap indices
// are those of (e, |R|) (EQ-11-043), one resample of run indices for both cells. A pair with fewer than two usable
// runs (MEAN: runs with y in both cells; McNemar: runs whose target is not excluded in either cell) gets the point
// difference only: no method, interval or p.
[[nodiscard]] PairRow pair_row(const PairSpec& spec, std::span<const CellRun> a, std::span<const CellRun> b,
                               const StatParams& p, IndexCache& cache);

// The sample sets of one cell's target rows (evaluation.acc.sample_set, evaluation.cost.sample_set).
struct SampleSets {
  AccSampleSet acc = AccSampleSet::kMaintained;
  CostSampleSet cost = CostSampleSet::kMaintained;
};

// EQ-11-023 for two cells whose sample sets may differ: the target pairs of one common run that each cell's own rule
// keeps (MAINTAINED: the target did not fail in that cell, the K_{A,B} condition; PRE-FAILURE: b_{rho,i,e} > 0 in that
// cell, the K^all_{A,B,e} condition), matched by target_id, TargetId order. With equal sample sets these are the pairs
// of K_{A,B} or K^all_{A,B,e}; excluded targets are in neither.
[[nodiscard]] CommonSurvival pair_survivors(std::int64_t e, std::span<const TargetRow> a, SampleSets sa,
                                            std::span<const TargetRow> b, SampleSets sb);

}  // namespace sim::eval::stats
