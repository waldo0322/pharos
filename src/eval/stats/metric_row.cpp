// SPDX-License-Identifier: MIT
// src/eval/stats/metric_row.cpp (sim_eval). CH11 11.10.1 interval-method table, 11.10.9, 11.10.12; CH12 12.10.3.
#include "eval/stats/metric_row.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

#include "eval/stats/estimators.hpp"
#include "eval/stats/target_terms.hpp"

namespace sim::eval::stats {

namespace {

MetricRow base_row(const CellInfo& cell, RowKind kind) {
  MetricRow row;
  row.cell = cell.cell;
  row.arm = cell.arm;
  row.kind = kind;
  row.n_ok = cell.n_ok;
  row.n_abort = cell.n_abort;
  row.n_rejected = cell.n_rejected;
  row.stage_max = cell.stage_max;
  row.exploratory = cell.exploratory;
  row.warnings.aborted = cell.n_abort > 0;
  return row;
}

bool cp_metric(std::int64_t e) noexcept { return (e >= 1 && e <= 7) || e == 63; }

// Least number of runs with an evaluated target, and of effective events and of effective targets without one, for which
// the bootstrap limits of a target fraction (metrics 1 - 7 and 63) stand alone in a cell with several targets per run
// (CH11 EQ-11-058).
constexpr std::int64_t kMinRuns = 30;
constexpr double kMinEffectiveEvents = 30.0;

}  // namespace

MetricRow desc_row(const CellInfo& cell, const RowSpec& spec, std::span<const RunMetric> ok_runs, const StatParams& p,
                   IndexCache& cache) {
  if (spec.form == Form::kKm || spec.form == Form::kAj) throw StatsError("STAT_FORM");
  require_ascending(ok_runs);
  MetricRow row = base_row(cell, RowKind::kDesc);
  row.e = spec.e;
  row.metric = spec.metric;
  row.group = spec.group;
  row.form = spec.form;
  std::vector<RunMetric> used;
  std::int64_t all_targets = 0;
  for (const RunMetric& r : ok_runs) {
    all_targets += r.n_targets;
    if (spec.form == Form::kMean && !r.has_y) continue;
    used.push_back(r);
  }
  row.n_runs = static_cast<std::int64_t>(used.size());
  for (const RunMetric& r : used) {
    row.n_targets += r.n_targets;
    row.n_samples += r.n;
  }
  if (metric_info(spec.e).target_level && all_targets == 0) row.warnings.empty_cell = true;
  row.estimate = estimate(spec.form, spec.p, used);
  if (!row.estimate || used.size() <= 1 || spec.no_interval) return row;

  const double a = (1.0 - p.ci_level) / 2.0;
  if (cell.single_target && spec.form == Form::kRatio && cp_metric(spec.e)) {
    double sa = 0.0;
    double sb = 0.0;
    for (const RunMetric& r : used) {
      sa = sa + r.a;
      sb = sb + r.b;
    }
    const std::int64_t x = std::llround(sa);
    const std::int64_t n = std::llround(sb);
    row.ci_lo = cp_lower(x, n, a);
    row.ci_hi = cp_upper(x, n, a);
    row.method = CiMethod::kCp;
    row.ci_level = p.ci_level;
    return row;
  }
  if (spec.form == Form::kQuant) {
    std::int64_t n_values = 0;
    for (const RunMetric& r : used) n_values += static_cast<std::int64_t>(r.samples.size());
    if (!quantile_has_interval(spec.p, n_values, a)) return row;
  }
  const ResampleIndices& ix = cache.get(spec.e, row.n_runs);
  if (spec.form == Form::kRatio && cp_metric(spec.e)) {
    std::vector<CountRun> counts;
    counts.reserve(used.size());
    for (const RunMetric& r : used) counts.push_back({r.run, std::llround(r.a), std::llround(r.b)});
    const DesignEffect de = design_effect(counts);
    const std::int64_t n_used = std::count_if(counts.begin(), counts.end(), [](const CountRun& r) { return r.n > 0; });
    if (n_used < kMinRuns || static_cast<double>(std::min(de.x, de.n - de.x)) / de.deff < kMinEffectiveEvents) {
      const DecBound lo = dec_lower(counts, a, false, &ix, p.bootundef_max_frac);
      const DecBound hi = dec_upper(counts, a, false, &ix, p.bootundef_max_frac);
      if (!lo.boot_ok || !hi.boot_ok) {
        row.warnings.boot_undef = true;
        return row;
      }
      row.ci_lo = lo.value;
      row.ci_hi = hi.value;
      row.method = CiMethod::kDecMax;
      row.ci_level = p.ci_level;
      return row;
    }
  }
  std::optional<QuantPool> pool;
  if (spec.form == Form::kQuant) pool.emplace(used);
  const auto vals = replicates(ix, [&](std::span<const std::uint32_t> idx) {
    return resample_estimate(spec.form, spec.p, used, idx, pool ? &*pool : nullptr);
  });
  const BootBounds bb = percentile_bounds(vals, a, p.bootundef_max_frac);
  if (!bb.ok) {
    row.warnings.boot_undef = true;
    return row;
  }
  row.ci_lo = bb.lo;
  row.ci_hi = bb.hi;
  row.method = CiMethod::kBootPct;
  row.ci_level = p.ci_level;
  return row;
}

std::optional<double> survival_value(const SurvivalSpec& spec, std::span<const SurvivalSample> pooled) {
  // CH11 11.10.9: an empty pooled set has no S-hat, CIF-hat or KM median (empty value); a replicate without samples is
  // an undefined replicate and is dropped (11.10 domain).
  if (pooled.empty()) return std::nullopt;
  if (spec.e == 74 || spec.e == 75) {
    const auto m = km_median(pooled);
    if (!m) return std::nullopt;
    return static_cast<double>(*m);
  }
  const std::vector<KmStep> steps = kaplan_meier(pooled);
  if (spec.e >= 100 && spec.e <= 109) return survival_at(steps, spec.tau_us);
  if (spec.e >= 200 && spec.e <= 249) {
    const std::size_t q = static_cast<std::size_t>((spec.e - 200) / 10);
    return cif_at(steps, q, spec.tau_us);
  }
  throw StatsError("STAT_FORM");
}

MetricRow survival_row(const CellInfo& cell, const SurvivalSpec& spec, std::span<const RunSurvival> runs,
                       const StatParams& p, IndexCache& cache) {
  MetricRow row = base_row(cell, RowKind::kDesc);
  row.e = spec.e;
  row.metric = spec.metric;
  row.group = spec.group;
  row.form = (spec.e >= 200) ? Form::kAj : Form::kKm;
  for (std::size_t i = 1; i < runs.size(); ++i) {
    if (!(runs[i - 1].run < runs[i].run)) throw StatsError("STAT_RUN_ORDER");
  }
  std::vector<SurvivalSample> pooled;
  for (const RunSurvival& r : runs) {
    pooled.insert(pooled.end(), r.samples.begin(), r.samples.end());
    row.n_targets += r.n_targets;
  }
  row.n_runs = static_cast<std::int64_t>(runs.size());
  row.n_samples = static_cast<std::int64_t>(pooled.size());
  if (row.n_targets == 0) row.warnings.empty_cell = true;
  row.estimate = survival_value(spec, pooled);
  if (!row.estimate || runs.size() <= 1) return row;
  const ResampleIndices& ix = cache.get(spec.e, row.n_runs);
  std::vector<SurvivalSample> rep;
  const auto vals = replicates(ix, [&](std::span<const std::uint32_t> idx) {
    rep.clear();
    for (const std::uint32_t u : idx) rep.insert(rep.end(), runs[u].samples.begin(), runs[u].samples.end());
    return survival_value(spec, rep);
  });
  const BootBounds bb = percentile_bounds(vals, (1.0 - p.ci_level) / 2.0, p.bootundef_max_frac);
  if (!bb.ok) {
    row.warnings.boot_undef = true;
    return row;
  }
  row.ci_lo = bb.lo;
  row.ci_hi = bb.hi;
  row.method = CiMethod::kBootPct;
  row.ci_level = p.ci_level;
  return row;
}

MetricRow decision_row(const CellInfo& cell, std::int64_t e, std::string metric, std::string group,
                       const CellDecision& d) {
  MetricRow row = base_row(cell, RowKind::kDecision);
  row.e = e;
  row.metric = std::move(metric);
  row.group = std::move(group);
  row.form = Form::kRatio;
  row.estimate = d.estimate;
  row.ci_lo = d.ci_lo;
  row.ci_hi = d.ci_hi;
  row.method = d.method;
  row.ci_level = d.ci_level;
  row.n_runs = d.n_runs;
  row.n_targets = d.n_targets;
  row.n_samples = d.n_targets;
  row.decision = d.decision;
  row.warnings.boot_undef = d.warnings.boot_undef;
  row.warnings.empty_cell = d.warnings.empty_cell;
  row.warnings.aborted = row.warnings.aborted || d.warnings.aborted;
  return row;
}

MetricRow per_class_max_row(const CellInfo& cell, std::int64_t e, std::string metric, const PerClassMax& pcm,
                            const CellDecision& pooled) {
  MetricRow row = base_row(cell, RowKind::kDecision);
  row.e = e;
  row.metric = std::move(metric);
  row.group = "PER_CLASS_MAX";
  row.form = Form::kRatio;
  row.estimate = pcm.estimate;
  row.method = CiMethod::kNone;
  // CH12 12.10.3: the size columns repeat the ALL DECISION row of the same metric.
  row.n_runs = pooled.n_runs;
  row.n_targets = pooled.n_targets;
  row.n_samples = pooled.n_targets;
  row.decision = pcm.decision;
  return row;
}

}  // namespace sim::eval::stats
