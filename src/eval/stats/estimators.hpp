// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/stats/estimators.hpp (sim_eval). Cell estimators of CH11 EQ-11-040 (RATIO, RMS, MEAN, QUANT) and the
// nearest-rank quantile of EQ-11-041, for a cell's runs and for one bootstrap resample of them (EQ-11-043).
//
// Runs are passed in ascending run number (checked: StatsError STAT_RUN_ORDER otherwise). Point estimates add the
// run values in that order, starting from 0.0, one binary64 operation each (CH03 3.9.2, CH12 12.10.4). A resample
// adds the drawn runs in draw order q = 1 .. R from 0.0, one binary64 addition each (EQ-11-043).

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "eval/stats/stat_types.hpp"

namespace sim::eval::stats {

// 1-based rank of Q_p for n samples: ceil(p * n) in binary64 for 0 < p <= 1, 1 for p = 0 (EQ-11-041).
[[nodiscard]] std::int64_t quantile_rank(std::int64_t n, double p) noexcept;

// Q_p(V) of an ascending, non-empty multiset (EQ-11-041). StatsError STAT_QUANT_DOMAIN for p > 1 (here and in
// QuantPool::quantile).
[[nodiscard]] double quantile_sorted(std::span<const double> v, double p);

// Order statistics of a pooled multiset of per-run sorted samples with run multiplicities (the QUANT form of a
// cell and of each resample), without materializing the union: binary search over the distinct pooled values.
class QuantPool {
 public:
  explicit QuantPool(std::span<const RunMetric> runs);
  // Q_p of the multiset union of runs[i].samples taken count[i] times; nullopt when that union is empty.
  [[nodiscard]] std::optional<double> quantile(std::span<const std::int64_t> count, double p) const;

 private:
  std::span<const RunMetric> runs_;
  std::vector<double> values_;  // distinct sample values of all runs, ascending
};

// theta-hat of EQ-11-040 over all runs (each once). nullopt: RATIO/RMS with sum b = 0, MEAN with no run that has y,
// QUANT with no sample. For MEAN the caller passes the runs whose y is defined (has_y), others are skipped.
[[nodiscard]] std::optional<double> estimate(Form form, double p, std::span<const RunMetric> runs);

// theta*_b of one resample: idx holds R positions into runs (draw order). pool is required for QUANT. For MEAN all
// runs must have has_y (the resampled set R is the set of runs with a defined y, EQ-11-040).
[[nodiscard]] std::optional<double> resample_estimate(Form form, double p, std::span<const RunMetric> runs,
                                                      std::span<const std::uint32_t> idx, const QuantPool* pool);

// Checks the ascending run order (StatsError STAT_RUN_ORDER).
void require_ascending(std::span<const RunMetric> runs);

}  // namespace sim::eval::stats
