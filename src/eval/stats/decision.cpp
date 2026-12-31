// SPDX-License-Identifier: MIT
// src/eval/stats/decision.cpp (sim_eval). CH11 EQ-11-042, EQ-11-044, EQ-11-045, EQ-11-027 (PER-CLASS-MAX).
#include "eval/stats/decision.hpp"

#include <algorithm>
#include <cmath>

#include "core/num/stat_bounds.hpp"

namespace sim::eval::stats {

double cp_upper(std::int64_t x, std::int64_t n, double a) {
  const num::Scalar r = num::cp_upper(x, n, a);
  if (!r.ok()) throw StatsError(num::rule_token(r.status));
  return r.value;
}

double cp_lower(std::int64_t x, std::int64_t n, double a) {
  const num::Scalar r = num::cp_lower(x, n, a);
  if (!r.ok()) throw StatsError(num::rule_token(r.status));
  return r.value;
}

DesignEffect design_effect(std::span<const CountRun> d) {
  DesignEffect de;
  std::int64_t r_pos = 0;  // R': runs with N_rho > 0
  for (const CountRun& r : d) {
    de.x += r.x;
    de.n += r.n;
    if (r.n > 0) ++r_pos;
  }
  // EQ-11-044 operation order: F = fl(X / N); d = fl(X_rho - fl(F N_rho)); s = sum fl(d^2) from 0.0 in run order;
  // v_C = fl(fl(fl(R' / (R' - 1)) s) / fl(N N)); v_B = fl(fl(F fl(1 - F)) / N); DEFF = max(1, fl(v_C / v_B));
  // n' = floor(fl(N / DEFF)), which can be one below an integer N / DEFF of exact arithmetic.
  if (de.n > 0) {
    const double nd = static_cast<double>(de.n);
    de.f_hat = static_cast<double>(de.x) / nd;
    if (r_pos > 1) {
      double s = 0.0;
      for (const CountRun& r : d) {
        const double dev = static_cast<double>(r.x) - de.f_hat * static_cast<double>(r.n);
        s = s + dev * dev;
      }
      const double rp = static_cast<double>(r_pos);
      de.v_c = rp / (rp - 1.0) * s / (nd * nd);
    }
    de.v_b = de.f_hat * (1.0 - de.f_hat) / nd;
  }
  // DEFF = 1 for X in {0, N} and for R' <= 1 (EQ-11-044); otherwise max(1, v_C / v_B).
  de.deff = (de.x == 0 || de.x == de.n || r_pos <= 1) ? 1.0 : std::max(1.0, de.v_c / de.v_b);
  de.n_prime = static_cast<std::int64_t>(std::floor(static_cast<double>(de.n) / de.deff));
  if (de.n > 0) {
    de.x_up = (de.x * de.n_prime + de.n - 1) / de.n;  // integer ceil
    de.x_down = (de.x * de.n_prime) / de.n;           // integer floor
  }
  return de;
}

double cp_upper_deff(std::int64_t x, std::int64_t n, double deff, double a) {
  const std::int64_t n_prime = static_cast<std::int64_t>(std::floor(static_cast<double>(n) / deff));
  const std::int64_t x_up = n > 0 ? (x * n_prime + n - 1) / n : 0;
  return cp_upper(x_up, n_prime, a);
}

namespace {

BootBounds decision_bootstrap(std::span<const CountRun> d, double a, const ResampleIndices& ix, double max_frac) {
  const auto vals = replicates(ix, [&](std::span<const std::uint32_t> idx) -> std::optional<double> {
    double sx = 0.0;
    double sn = 0.0;
    for (const std::uint32_t u : idx) {
      sx = sx + static_cast<double>(d[u].x);
      sn = sn + static_cast<double>(d[u].n);
    }
    if (sn == 0.0) return std::nullopt;
    return sx / sn;
  });
  return percentile_bounds(vals, a, max_frac);
}

DecBound dec_bound(std::span<const CountRun> d, double a, bool single_target, const ResampleIndices* ix,
                   double max_frac, bool upper) {
  DecBound out;
  out.deff = design_effect(d);
  const DesignEffect& de = out.deff;
  out.cp = upper ? cp_upper(de.x, de.n, a) : cp_lower(de.x, de.n, a);
  if (single_target) {
    out.cp_deff = out.cp;
    out.value = out.cp;
    out.boot_ok = true;  // no bootstrap term in a single-target cell
    return out;
  }
  out.cp_deff = upper ? cp_upper(de.x_up, de.n_prime, a) : cp_lower(de.x_down, de.n_prime, a);
  out.value = upper ? std::max(out.cp, out.cp_deff) : std::min(out.cp, out.cp_deff);
  if (ix != nullptr) {
    const BootBounds bb = decision_bootstrap(d, a, *ix, max_frac);
    out.boot_ok = bb.ok;
    if (bb.ok) {
      out.boot = upper ? bb.hi : bb.lo;
      out.value = upper ? std::max(out.boot, out.value) : std::min(out.boot, out.value);
    }
  }
  return out;
}

}  // namespace

DecBound dec_upper(std::span<const CountRun> d, double a, bool single_target, const ResampleIndices* ix,
                   double bootundef_max_frac) {
  return dec_bound(d, a, single_target, ix, bootundef_max_frac, true);
}

DecBound dec_lower(std::span<const CountRun> d, double a, bool single_target, const ResampleIndices* ix,
                   double bootundef_max_frac) {
  return dec_bound(d, a, single_target, ix, bootundef_max_frac, false);
}

double stage_level(const StatParams& p) noexcept { return p.two_stage ? p.alpha / 2.0 : p.alpha; }

CellDecision decide_cell(std::int64_t e, std::span<const DecisionRun> runs_in, double a_s, double f_max,
                         const StatParams& p, IndexCache& cache) {
  std::vector<DecisionRun> runs(runs_in.begin(), runs_in.end());
  std::sort(runs.begin(), runs.end(), [](const DecisionRun& l, const DecisionRun& r) { return l.run < r.run; });
  CellDecision out;
  std::vector<CountRun> d_plus;
  std::vector<CountRun> d_minus;
  std::int64_t x_ok = 0;
  std::int64_t n_ok_targets = 0;
  for (const DecisionRun& r : runs) {
    if (r.status == RunStatus::kOk && (r.x < 0 || r.x > r.n)) throw StatsError("STAT_DECISION_DOMAIN");
    if (is_abort(r.status) && r.n_max < 0) throw StatsError("STAT_DECISION_DOMAIN");
    if (r.status == RunStatus::kOk) {
      ++out.n_ok;
      x_ok += r.x;
      n_ok_targets += r.n;
      d_plus.push_back({r.run, r.x, r.n});
      d_minus.push_back({r.run, r.x, r.n});
    } else if (r.status == RunStatus::kRejected) {
      ++out.n_rejected;
    } else {  // deterministic stop: x+ = N^max, x- = 0, denominator N^max (EQ-11-045)
      ++out.n_abort;
      d_plus.push_back({r.run, r.n_max, r.n_max});
      d_minus.push_back({r.run, 0, r.n_max});
    }
  }
  if (n_ok_targets > 0) out.estimate = static_cast<double>(x_ok) / static_cast<double>(n_ok_targets);
  // CH11 11.10.6, step 2 below EQ-11-045: CP requires at least one OK run in the group and at most
  // one target per run, including the imputed counts for stopped runs.
  out.single_target =
      out.n_ok > 0 && std::all_of(d_plus.begin(), d_plus.end(), [](const CountRun& c) { return c.n <= 1; });
  out.n_runs = static_cast<std::int64_t>(d_plus.size());
  for (const CountRun& c : d_plus) out.n_targets += c.n;
  const ResampleIndices* ix = nullptr;
  if (!out.single_target && !d_plus.empty()) ix = &cache.get(e, out.n_runs);
  out.upper = dec_upper(d_plus, a_s, out.single_target, ix, p.bootundef_max_frac);
  out.lower = dec_lower(d_minus, a_s, out.single_target, ix, p.bootundef_max_frac);
  out.ci_hi = out.upper.value;
  out.ci_lo = out.lower.value;
  out.ci_level = 1.0 - a_s;
  out.method = out.single_target ? CiMethod::kCp : CiMethod::kDecMax;
  out.warnings.aborted = out.n_abort > 0;
  out.warnings.empty_cell = out.n_targets == 0;
  out.warnings.boot_undef = !out.single_target && (!out.upper.boot_ok || !out.lower.boot_ok);
  if (out.n_rejected > 0) {
    out.decision = Decision::kInvalid;
  } else if (out.ci_hi <= f_max) {
    out.decision = Decision::kPass;
  } else if (out.ci_lo > f_max) {
    out.decision = Decision::kFail;
  } else {
    out.decision = Decision::kUndecided;
  }
  return out;
}

PerClassMax per_class_max(std::span<const CellDecision> classes, bool cell_invalid) {
  PerClassMax out;
  if (cell_invalid) {
    out.decision = Decision::kInvalid;
  } else if (classes.empty()) {
    // CH12 12.10.3: a cell without a class row has a PER_CLASS_MAX row with an empty estimate, UNDECIDED.
    out.decision = Decision::kUndecided;
  } else {
    const bool all_pass = std::all_of(classes.begin(), classes.end(),
                                      [](const CellDecision& c) { return c.decision == Decision::kPass; });
    const bool any_fail = std::any_of(classes.begin(), classes.end(),
                                      [](const CellDecision& c) { return c.decision == Decision::kFail; });
    out.decision = all_pass ? Decision::kPass : (any_fail ? Decision::kFail : Decision::kUndecided);
  }
  bool defined = !classes.empty();
  double m = 0.0;
  for (const CellDecision& c : classes) {
    if (!c.estimate) {
      defined = false;
      break;
    }
    m = std::max(m, *c.estimate);
  }
  if (defined) out.estimate = m;
  return out;
}

}  // namespace sim::eval::stats
