// SPDX-License-Identifier: MIT
// src/eval/stats/paired.cpp (sim_eval). CH11 11.10.7 (EQ-11-047, EQ-11-048) and 11.10.8 (EQ-11-050).
#include "eval/stats/paired.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

#include "core/num/stat_bounds.hpp"
#include "eval/stats/estimators.hpp"

namespace sim::eval::stats {

namespace {

double t_quantile_or_throw(double q, std::int64_t df) {
  const num::Scalar r = num::t_quantile(q, df);
  if (!r.ok()) throw StatsError(num::rule_token(r.status));
  return r.value;
}

struct MeanSd {
  double mean = 0.0;
  double sd = 0.0;
};

bool all_equal(std::span<const double> v) noexcept {
  return std::all_of(v.begin(), v.end(), [&](double x) { return x == v.front(); });
}

// CH11 11.10.7: a zero variance (s_D = 0, a constant run-value list of r_AB) is decided on the values, not on the
// rounded sum of squares. All values equal gives s = 0 exactly; the mean stays the run-order sum.
MeanSd mean_sd(std::span<const double> d) {
  MeanSd m;
  const double r = static_cast<double>(d.size());
  double s = 0.0;
  for (const double v : d) s = s + v;
  m.mean = s / r;
  if (d.size() >= 2 && !all_equal(d)) {
    double q = 0.0;
    for (const double v : d) {
      const double dev = v - m.mean;
      q = q + dev * dev;
    }
    m.sd = std::sqrt(q / (r - 1.0));
  }
  return m;
}

}  // namespace

PairedT paired_t(std::span<const double> d, double level) {
  PairedT out;
  out.r = static_cast<std::int64_t>(d.size());
  if (out.r == 0) return out;
  const MeanSd ms = mean_sd(d);
  out.mean = ms.mean;
  out.sd = ms.sd;
  if (out.r < 2) return out;
  out.se = out.sd / std::sqrt(static_cast<double>(out.r));
  const double a = 1.0 - level;
  out.t = t_quantile_or_throw(1.0 - a / 2.0, out.r - 1);
  out.lo = out.mean - out.t * out.se;
  out.hi = out.mean + out.t * out.se;
  if (out.sd > 0.0) {
    const double x = std::sqrt(static_cast<double>(out.r)) * std::fabs(out.mean) / out.sd;
    // num::t_cdf caps A at 1 (EQ-11-047). The maximum with zero is a guard.
    out.p = std::max(0.0, 2.0 * (1.0 - num::t_cdf(x, out.r - 1)));
  }
  return out;
}

McNemar mcnemar(std::int64_t n10, std::int64_t n01) {
  McNemar out;
  out.n10 = n10;
  out.n01 = n01;
  const std::int64_t n = n10 + n01;
  if (n == 0) return out;
  const std::int64_t k = std::min(n10, n01);
  out.p2s = std::min(1.0, 2.0 * num::binom_cdf(k, n, 0.5));
  out.p1s = num::binom_cdf(n01, n, 0.5);
  return out;
}

std::optional<double> pearson(std::span<const double> x, std::span<const double> y) {
  const std::size_t n = std::min(x.size(), y.size());
  if (n < 3 || all_equal(x.first(n)) || all_equal(y.first(n))) return std::nullopt;  // a zero variance (see mean_sd)
  double sx = 0.0;
  double sy = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    sx = sx + x[i];
    sy = sy + y[i];
  }
  const double mx = sx / static_cast<double>(n);
  const double my = sy / static_cast<double>(n);
  double sab = 0.0;
  double saa = 0.0;
  double sbb = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    const double dx = x[i] - mx;
    const double dy = y[i] - my;
    sab = sab + dx * dy;
    saa = saa + dx * dx;
    sbb = sbb + dy * dy;
  }
  if (saa == 0.0 || sbb == 0.0) return std::nullopt;
  return sab / std::sqrt(saa * sbb);
}

Holm holm(std::span<const double> p, std::span<const std::string> ids, double alpha) {
  const std::size_t m = p.size();
  if (ids.size() != m) throw StatsError("STAT_HOLM_IDS");
  std::vector<std::size_t> order(m);
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::sort(order.begin(), order.end(), [&](std::size_t l, std::size_t r) {
    if (p[l] != p[r]) return p[l] < p[r];
    return ids[l] < ids[r];
  });
  Holm out;
  out.adjusted.assign(m, 0.0);
  out.reject.assign(m, false);
  double run = 0.0;
  for (std::size_t j = 0; j < m; ++j) {  // rank j + 1
    const std::size_t i = order[j];
    run = std::max(run, std::min(1.0, static_cast<double>(m - j) * p[i]));
    out.adjusted[i] = run;
  }
  for (std::size_t i = 0; i < m; ++i) out.reject[i] = out.adjusted[i] <= alpha;
  return out;
}

PairRunSet pair_run_set(std::span<const CellRun> a, std::span<const CellRun> b) {
  std::map<std::int64_t, const CellRun*> bm;
  for (const CellRun& r : b) bm[r.m.run] = &r;
  std::vector<const CellRun*> as;
  for (const CellRun& r : a) as.push_back(&r);
  std::sort(as.begin(), as.end(), [](const CellRun* l, const CellRun* r) { return l->m.run < r->m.run; });
  PairRunSet out;
  for (const CellRun* ra : as) {
    const auto it = bm.find(ra->m.run);
    if (it == bm.end()) continue;
    const CellRun* rb = it->second;
    if (ra->status == RunStatus::kRejected || rb->status == RunStatus::kRejected) continue;
    if (ra->status == RunStatus::kOk && rb->status == RunStatus::kOk) {
      out.common.push_back(ra->m.run);
    } else {
      out.stopped.push_back(ra->m.run);
    }
  }
  return out;
}

namespace {

// The run record of one side: the run's own record if OK, else the metric-1 imputation x+ = N^max (EQ-11-045).
RunMetric side_metric(const CellRun& r) {
  if (r.status == RunStatus::kOk) return r.m;
  RunMetric m;
  m.run = r.m.run;
  m.a = static_cast<double>(r.n_max);
  m.b = static_cast<double>(r.n_max);
  m.n = r.n_max;
  m.n_targets = r.n_max;
  return m;
}

void ratio_pairs(std::span<const RunMetric> ma, std::span<const RunMetric> mb, std::vector<double>& xa,
                 std::vector<double>& xb) {
  for (std::size_t i = 0; i < ma.size(); ++i) {
    if (ma[i].b > 0.0 && mb[i].b > 0.0) {
      xa.push_back(ma[i].a / ma[i].b);
      xb.push_back(mb[i].a / mb[i].b);
    }
  }
}

}  // namespace

PairRow pair_row(const PairSpec& spec, std::span<const CellRun> a, std::span<const CellRun> b, const StatParams& p,
                 IndexCache& cache) {
  PairRow row;
  row.hypothesis = spec.hypothesis;
  row.cell_a = spec.cell_a;
  row.cell_b = spec.cell_b;
  row.e = spec.e;
  row.metric = spec.metric;
  row.form = spec.form;
  row.n_surv = spec.n_surv;
  row.exploratory = spec.exploratory;
  const PairRunSet sets = pair_run_set(a, b);
  row.n_common = static_cast<std::int64_t>(sets.common.size());
  row.n_abort = static_cast<std::int64_t>(sets.stopped.size());
  // Stopped-pair rule: only metric 1 is compared (with imputation); every other row is undefined (method NONE).
  if (!sets.stopped.empty() && spec.e != 1) return row;
  if (spec.form == Form::kKm || spec.form == Form::kAj) return row;  // KM and AJ are not compared in pairs

  std::map<std::int64_t, const CellRun*> am;
  std::map<std::int64_t, const CellRun*> bm;
  for (const CellRun& r : a) am[r.m.run] = &r;
  for (const CellRun& r : b) bm[r.m.run] = &r;
  std::vector<std::int64_t> runs = sets.common;
  runs.insert(runs.end(), sets.stopped.begin(), sets.stopped.end());
  std::sort(runs.begin(), runs.end());
  std::vector<RunMetric> ma;
  std::vector<RunMetric> mb;
  for (const std::int64_t r : runs) {
    ma.push_back(side_metric(*am.at(r)));
    mb.push_back(side_metric(*bm.at(r)));
  }

  // CH11 11.10.1: metric 1 uses McNemar when each cell has an OK stage-one run and every OK stage-one run
  // in both cells has at most one evaluated target. Otherwise a MEAN metric uses the paired t test
  // and a RATIO, RMS or QUANT metric the paired bootstrap.
  if (spec.single_target && spec.e == 1) {  // exact McNemar on the runs' failure indicators (EQ-11-048)
    std::int64_t n10 = 0;
    std::int64_t n01 = 0;
    std::vector<RunMetric> ua;
    std::vector<RunMetric> ub;
    for (std::size_t i = 0; i < ma.size(); ++i) {
      if (ma[i].b == 0.0 || mb[i].b == 0.0) continue;  // target excluded (policy-independent, EQ-11-002)
      const bool fa = ma[i].a >= 1.0;
      const bool fb = mb[i].a >= 1.0;
      if (fa && !fb) ++n10;
      if (!fa && fb) ++n01;
      ua.push_back(ma[i]);
      ub.push_back(mb[i]);
    }
    const auto fa = estimate(Form::kRatio, 0.0, ua);
    const auto fb = estimate(Form::kRatio, 0.0, ub);
    if (fa && fb) row.diff = *fa - *fb;
    // Fewer than two usable pairs: the point estimate only (no test, no p). From two on, p_2s, 1 without a
    // discordant pair (EQ-11-048).
    if (ua.size() < 2) return row;
    const McNemar mc = mcnemar(n10, n01);
    row.method = CiMethod::kMcNemar;
    row.p = mc.p2s;
    std::vector<double> xa;
    std::vector<double> xb;
    ratio_pairs(ua, ub, xa, xb);
    row.r_ab = pearson(xa, xb);
    return row;
  }

  // 11.10.7: MEAN pairs are the common runs where y is defined in both cells.
  if (spec.form == Form::kMean) {  // paired t on the run values (EQ-11-047)
    std::vector<double> d;
    std::vector<double> ya;
    std::vector<double> yb;
    for (std::size_t i = 0; i < ma.size(); ++i) {
      if (!ma[i].has_y || !mb[i].has_y) continue;
      d.push_back(ma[i].y - mb[i].y);
      ya.push_back(ma[i].y);
      yb.push_back(mb[i].y);
    }
    if (d.empty()) return row;
    const PairedT pt = paired_t(d, p.ci_level);
    row.diff = pt.mean;
    if (pt.lo && pt.hi) {
      row.ci_lo = pt.lo;
      row.ci_hi = pt.hi;
      row.method = CiMethod::kT;
      row.ci_level = p.ci_level;
    }
    row.p = pt.p;
    row.r_ab = pearson(ya, yb);
    return row;
  }

  // RATIO, RMS, QUANT: paired bootstrap, both arms computed in binary64 on the same resample, then subtracted; each
  // arm's QUANT estimate at its own level.
  const auto ta = estimate(spec.form, spec.p_a, ma);
  const auto tb = estimate(spec.form, spec.p_b, mb);
  if (ta && tb) row.diff = *ta - *tb;
  if (spec.form != Form::kQuant) {
    std::vector<double> xa;
    std::vector<double> xb;
    ratio_pairs(ma, mb, xa, xb);
    row.r_ab = pearson(xa, xb);
  }
  const std::int64_t r = static_cast<std::int64_t>(ma.size());
  // Without a difference there is no interval to reject, as for a DESC row without an estimate.
  if (!row.diff || r < 2) return row;
  const double tail = (1.0 - p.ci_level) / 2.0;
  if (spec.form == Form::kQuant) {  // a maximum, or a quantile of too few values, on either side has no interval
    std::int64_t na = 0;
    std::int64_t nb = 0;
    for (const RunMetric& x : ma) na += static_cast<std::int64_t>(x.samples.size());
    for (const RunMetric& x : mb) nb += static_cast<std::int64_t>(x.samples.size());
    if (!quantile_has_interval(spec.p_a, na, tail) || !quantile_has_interval(spec.p_b, nb, tail)) return row;
  }
  const ResampleIndices& ix = cache.get(spec.e, r);
  std::optional<QuantPool> pa;
  std::optional<QuantPool> pb;
  if (spec.form == Form::kQuant) {
    pa.emplace(ma);
    pb.emplace(mb);
  }
  const auto vals = replicates(ix, [&](std::span<const std::uint32_t> idx) -> std::optional<double> {
    const auto va = resample_estimate(spec.form, spec.p_a, ma, idx, pa ? &*pa : nullptr);
    const auto vb = resample_estimate(spec.form, spec.p_b, mb, idx, pb ? &*pb : nullptr);
    if (!va || !vb) return std::nullopt;
    return *va - *vb;
  });
  const BootBounds bb = percentile_bounds(vals, tail, p.bootundef_max_frac);
  row.n_undef = static_cast<std::int64_t>(vals.size()) - bb.n_defined;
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

namespace {

// Whether one cell keeps a target row of a common run under its own sample set (EQ-11-023).
bool kept(std::int64_t e, const TargetRow& t, SampleSets s) {
  if (s.acc == AccSampleSet::kMaintained) return t.state != TargetState::kFailed;   // delta = 0
  const std::optional<TargetTerm> q = target_term(e, t, s.acc, s.cost);
  return q && q->b > 0.0;
}

}  // namespace

CommonSurvival pair_survivors(std::int64_t e, std::span<const TargetRow> a, SampleSets sa, std::span<const TargetRow> b,
                              SampleSets sb) {
  std::map<std::uint32_t, const TargetRow*> bm;
  for (const TargetRow& t : b) bm[t.target_id] = &t;
  std::vector<const TargetRow*> as;
  for (const TargetRow& t : a) as.push_back(&t);
  std::sort(as.begin(), as.end(), [](const TargetRow* l, const TargetRow* r) { return l->target_id < r->target_id; });
  CommonSurvival out;
  for (const TargetRow* ta : as) {
    const auto it = bm.find(ta->target_id);
    if (it == bm.end()) continue;
    const TargetRow* tb = it->second;
    if (ta->state == TargetState::kExcluded || tb->state == TargetState::kExcluded) continue;
    if (!kept(e, *ta, sa) || !kept(e, *tb, sb)) continue;
    out.a.push_back(*ta);
    out.b.push_back(*tb);
    ++out.surv;
  }
  return out;
}

}  // namespace sim::eval::stats
