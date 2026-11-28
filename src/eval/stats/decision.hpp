// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/stats/decision.hpp (sim_eval). Failure-fraction decisions of CH11 11.10.3 - 11.10.6:
//   Clopper-Pearson limits (EQ-11-042, through INF-NUM-v1 N13 of the num unit),
//   the design effect and the decision bounds U^dec, L^dec (EQ-11-044, interval method DEC_MAX),
//   the cell decision with abort imputation D+ / D- and INVALID (EQ-11-045), the two-stage level a_s,
//   and the PER-CLASS-MAX combination of class decisions (EQ-11-027 below, CH12 12.10.3).

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "eval/stats/bootstrap.hpp"
#include "eval/stats/stat_types.hpp"

namespace sim::eval::stats {

// U_a(x, n) and L_a(x, n) of EQ-11-042 (one-sided level 1 - a). StatsError with the num rule token when N13 fails.
[[nodiscard]] double cp_upper(std::int64_t x, std::int64_t n, double a);
[[nodiscard]] double cp_lower(std::int64_t x, std::int64_t n, double a);

// (X_rho, N_rho) of one run: failed and evaluated targets (EQ-11-024), or imputed values (EQ-11-045).
struct CountRun {
  std::int64_t run = 0;
  std::int64_t x = 0;
  std::int64_t n = 0;
};

// Second line of EQ-11-044. Sums in the given (ascending run) order.
struct DesignEffect {
  std::int64_t x = 0;       // X
  std::int64_t n = 0;       // N
  double f_hat = 0.0;       // X / N
  double v_c = 0.0;
  double v_b = 0.0;
  double deff = 1.0;        // DEFF
  std::int64_t n_prime = 0; // n' = floor(N / DEFF)
  std::int64_t x_up = 0;    // ceil(X n' / N)
  std::int64_t x_down = 0;  // floor(X n' / N)
};
[[nodiscard]] DesignEffect design_effect(std::span<const CountRun> d);

// U^dec_a(D) or L^dec_a(D) of EQ-11-044 on one run data set D (ascending run number). single_target: N_rho <= 1 for
// every run (decided on D+, EQ-11-045). ix: resample indices of the metric for |D| runs (multi-target only).
struct DecBound {
  double value = 0.0;
  double boot = 0.0;      // bootstrap term (multi-target, when boot_ok)
  bool boot_ok = false;   // false: W-BOOTUNDEF, the max / min is over the other two terms
  double cp = 0.0;        // U_a(X, N) or L_a(X, N)
  double cp_deff = 0.0;   // U_a(x_up, n') or L_a(x_down, n')
  DesignEffect deff;
};
[[nodiscard]] DecBound dec_upper(std::span<const CountRun> d, double a, bool single_target, const ResampleIndices* ix,
                                 double bootundef_max_frac);
[[nodiscard]] DecBound dec_lower(std::span<const CountRun> d, double a, bool single_target, const ResampleIndices* ix,
                                 double bootundef_max_frac);

// Third term from given parts (TV-EVL-009 gives the bootstrap limit and DEFF as inputs): U_a(ceil(X n'/N), n') with
// n' = floor(N / DEFF).
[[nodiscard]] double cp_upper_deff(std::int64_t x, std::int64_t n, double deff, double a);

// One run of a decision cell (or of one class of it): status, (X_rho, N_rho) for OK runs, and N^max_rho, the scenario
// target count of scenario.resolved.toml (groups expanded; of that class for a class row), used for stopped runs.
struct DecisionRun {
  std::int64_t run = 0;
  RunStatus status = RunStatus::kOk;
  std::int64_t x = 0;
  std::int64_t n = 0;
  std::int64_t n_max = 0;
};

struct CellDecision {
  Decision decision = Decision::kUndecided;
  std::optional<double> estimate;  // F-hat over the OK runs (the DESC point estimate)
  double ci_lo = 0.0;              // L^dec_{a_s}(D-)
  double ci_hi = 0.0;              // U^dec_{a_s}(D+)
  double ci_level = 0.0;           // one-sided 1 - a_s
  CiMethod method = CiMethod::kCp; // CP (single-target cell) or DEC_MAX
  bool single_target = true;
  std::int64_t n_runs = 0;         // |R u R_ab|
  std::int64_t n_targets = 0;      // denominator sum of D+
  std::int64_t n_ok = 0;
  std::int64_t n_abort = 0;
  std::int64_t n_rejected = 0;
  Warnings warnings;
  DecBound upper;                  // diagnostics of U^dec(D+)
  DecBound lower;                  // diagnostics of L^dec(D-)
};

// a_s of EQ-11-045: alpha / 2 with the two-stage rule ON, alpha with OFF.
[[nodiscard]] double stage_level(const StatParams& p) noexcept;

// EQ-11-045 for metric e (1 or 3) of one cell (or one class of it). runs: the cell's runs up to the current stage,
// any order (sorted here by run number). Uses resample indices of (e, |R u R_ab|) from the cache. StatsError
// STAT_DECISION_DOMAIN for an OK run without 0 <= x <= n or a stopped run with n_max < 0.
// CH12 12.10.3: the estimate of a DECISION row is F-hat over the OK runs; an INVALID cell keeps the limits computed
// from D+ and D- of its OK and stopped runs (REJECTED runs carry no data); only the decision is forced to INVALID.
[[nodiscard]] CellDecision decide_cell(std::int64_t e, std::span<const DecisionRun> runs, double a_s, double f_max,
                                       const StatParams& p, IndexCache& cache);

// PER_CLASS_MAX row of CH12 12.10.3 / EQ-11-027: estimate = max of the class estimates (nullopt if any is undefined
// or there is no class), decision = PASS if all PASS, FAIL if any FAIL, otherwise UNDECIDED; INVALID if the cell is.
struct PerClassMax {
  std::optional<double> estimate;
  Decision decision = Decision::kUndecided;
};
[[nodiscard]] PerClassMax per_class_max(std::span<const CellDecision> classes, bool cell_invalid);

// Two-stage rule (EQ-11-045): only UNDECIDED cells go to stage 2; INVALID cells never do.
[[nodiscard]] constexpr bool extend_to_stage2(Decision d) noexcept { return d == Decision::kUndecided; }

}  // namespace sim::eval::stats
