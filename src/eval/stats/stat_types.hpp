// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/stats/stat_types.hpp (sim_eval). Shared vocabulary of MDL-EVL-STAT-v1 (CH11 11.10): row forms, interval
// methods, decisions, run states, the evaluation.stat.* parameters, warnings and the per-run input record.
// Everything in src/eval/stats/ is a pure function of these inputs: no clock, no threads, no global state.

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>

namespace sim::eval::stats {

// Aggregation form of a metric row (CH11 EQ-11-040, 11.10.10; CH12 batch_cells.csv column form).
enum class Form : std::uint8_t { kRatio, kRms, kMean, kQuant, kKm, kAj };

// Interval method token (CH11 11.10.4 table; CH12 ci_method).
enum class CiMethod : std::uint8_t { kCp, kBootPct, kT, kDecMax, kMcNemar, kNone };

// Cell decision (CH11 EQ-11-045).
enum class Decision : std::uint8_t { kPass, kFail, kUndecided, kInvalid };

// Run status (CH12 12.1.3). Every ABORT_* that reaches the campaign aggregation is a deterministic stop: runs stopped
// for an environment cause block the aggregation before any statistic is computed (CH12 12.10.4).
enum class RunStatus : std::uint8_t {
  kOk, kRejected, kAbortPlugin, kAbortNumeric, kAbortResource, kAbortIo, kAbortUser };

enum class RowKind : std::uint8_t { kDesc, kDecision };

[[nodiscard]] constexpr bool is_abort(RunStatus s) noexcept {
  return s != RunStatus::kOk && s != RunStatus::kRejected;
}

[[nodiscard]] std::string_view token(Form f) noexcept;
[[nodiscard]] std::string_view token(CiMethod m) noexcept;
[[nodiscard]] std::string_view token(Decision d) noexcept;
[[nodiscard]] std::string_view token(RunStatus s) noexcept;

// Internal constants of CH11 11.10.12 (no configuration keys). evaluation.stat.cp_bisect_iter (64, EQ-11-042) and
// evaluation.stat.t_bisect_iter (200, EQ-11-047) are num::kCpBisectIter and num::kTBisectIter of the methods this
// part calls (src/core/num/stat_bounds.hpp).
inline constexpr std::int64_t kBootstrapB = 9999;     // evaluation.stat.bootstrap_b, N_boot of EQ-11-043
inline constexpr double kBootUndefMaxFrac = 0.01;     // evaluation.stat.bootundef_max_frac (11.10 domain)

// evaluation.stat.* (CH11 11.10.12) and evaluation.cap.f_max (11.7), as resolved, with the two internal constants
// above; the validation of CH10 has already checked the ranges and (N_boot + 1) a >= 1 (EQ-11-043).
struct StatParams {
  std::uint64_t master_seed = 0;        // M of the key (M, 2^64 - 1, 10, e, b)
  double alpha = 0.05;                  // evaluation.stat.alpha
  double ci_level = 0.95;               // evaluation.stat.ci_level (two-sided)
  std::int64_t n_boot = kBootstrapB;    // N_boot (internal constant)
  bool two_stage = true;                // evaluation.stat.two_stage = ON (OFF is experimental)
  std::int64_t runs_stage1 = 200;       // evaluation.stat.runs_stage1 (R_1)
  std::int64_t runs_total_stage2 = 1000;  // evaluation.stat.runs_total_stage2 (R_2)
  double bootundef_max_frac = kBootUndefMaxFrac;   // internal constant
  double f_max = 0.04;                  // evaluation.cap.f_max
};

// Warnings a row or a decision raises; the caller records each once (CH11 11.10, 11.10.1, 11.7).
struct Warnings {
  bool boot_undef = false;  // W-BOOTUNDEF
  bool empty_cell = false;  // W-EMPTYCELL
  bool aborted = false;     // W-ABORTED
};

// One run's contribution to one metric row (CH11 EQ-11-040; CH12 summary.csv / quant.csv, or a class sum of
// targets.csv rows, CH12 12.10.4). Only the members of the row's form are read.
struct RunMetric {
  std::int64_t run = 0;             // run number rho
  double a = 0.0;                   // RATIO, RMS: numerator sum a_rho
  double b = 0.0;                   // RATIO, RMS: denominator sum b_rho
  bool has_y = false;               // MEAN: y_rho is defined in this run
  double y = 0.0;                   // MEAN: run value y_rho
  std::span<const double> samples;  // QUANT: multiset V_rho in ascending order (storage owned by the caller)
  std::int64_t n = 0;               // sample count of the row (summary.csv column n)
  std::int64_t n_targets = 0;       // N_rho, the evaluated targets of the run (b of metric 1)
};

// A numerical method of INF-NUM-v1 failed, or an input broke a stated precondition. The campaign aggregation has no
// run to abort, so this is a process-level error (CH02 2.4b.6); rule is the record token.
class StatsError final : public std::runtime_error {
 public:
  explicit StatsError(const char* rule_token) : std::runtime_error(rule_token), rule(rule_token) {}
  const char* rule;
};

}  // namespace sim::eval::stats
