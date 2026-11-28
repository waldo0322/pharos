// SPDX-License-Identifier: MIT
// src/eval/stats/estimators.cpp (sim_eval). CH11 EQ-11-040, EQ-11-041.
#include "eval/stats/estimators.hpp"

#include <algorithm>
#include <cmath>

namespace sim::eval::stats {

std::int64_t quantile_rank(std::int64_t n, double p) noexcept {
  if (p <= 0.0) return 1;
  // EQ-11-041 is normative as written: binary64 product, then std::ceil (it can exceed the exact ceiling by one).
  return static_cast<std::int64_t>(std::ceil(p * static_cast<double>(n)));
}

double quantile_sorted(std::span<const double> v, double p) {
  if (v.empty()) throw StatsError("STAT_EMPTY_MULTISET");
  const std::int64_t k = quantile_rank(static_cast<std::int64_t>(v.size()), p);
  if (k > static_cast<std::int64_t>(v.size())) throw StatsError("STAT_QUANT_DOMAIN");  // p > 1
  return v[static_cast<std::size_t>(k - 1)];
}

void require_ascending(std::span<const RunMetric> runs) {
  for (std::size_t i = 1; i < runs.size(); ++i) {
    if (!(runs[i - 1].run < runs[i].run)) throw StatsError("STAT_RUN_ORDER");
  }
}

QuantPool::QuantPool(std::span<const RunMetric> runs) : runs_(runs) {
  std::size_t total = 0;
  for (const RunMetric& r : runs) total += r.samples.size();
  values_.reserve(total);
  for (const RunMetric& r : runs) values_.insert(values_.end(), r.samples.begin(), r.samples.end());
  std::sort(values_.begin(), values_.end());
  values_.erase(std::unique(values_.begin(), values_.end()), values_.end());
}

std::optional<double> QuantPool::quantile(std::span<const std::int64_t> count, double p) const {
  std::int64_t n = 0;
  for (std::size_t i = 0; i < runs_.size(); ++i) n += count[i] * static_cast<std::int64_t>(runs_[i].samples.size());
  if (n == 0) return std::nullopt;
  const std::int64_t k = quantile_rank(n, p);
  if (k > n) throw StatsError("STAT_QUANT_DOMAIN");  // p > 1
  // Smallest pooled value v with #{samples <= v} >= k (with multiplicities).
  auto count_le = [&](double v) {
    std::int64_t c = 0;
    for (std::size_t i = 0; i < runs_.size(); ++i) {
      if (count[i] == 0) continue;
      const auto& s = runs_[i].samples;
      c += count[i] * static_cast<std::int64_t>(std::upper_bound(s.begin(), s.end(), v) - s.begin());
    }
    return c;
  };
  std::size_t lo = 0;
  std::size_t hi = values_.size() - 1;  // count_le(values_.back()) = n >= k
  while (lo < hi) {
    const std::size_t mid = lo + (hi - lo) / 2;
    if (count_le(values_[mid]) >= k) {
      hi = mid;
    } else {
      lo = mid + 1;
    }
  }
  return values_[lo];
}

std::optional<double> estimate(Form form, double p, std::span<const RunMetric> runs) {
  require_ascending(runs);
  switch (form) {
    case Form::kRatio:
    case Form::kRms: {
      double sa = 0.0;
      double sb = 0.0;
      for (const RunMetric& r : runs) {
        sa = sa + r.a;
        sb = sb + r.b;
      }
      if (sb == 0.0) return std::nullopt;
      const double q = sa / sb;
      return form == Form::kRatio ? q : std::sqrt(q);
    }
    case Form::kMean: {
      double s = 0.0;
      std::int64_t k = 0;
      for (const RunMetric& r : runs) {
        if (!r.has_y) continue;
        s = s + r.y;
        ++k;
      }
      if (k == 0) return std::nullopt;
      return s / static_cast<double>(k);
    }
    case Form::kQuant: {
      const QuantPool pool(runs);
      const std::vector<std::int64_t> ones(runs.size(), 1);
      return pool.quantile(ones, p);
    }
    case Form::kKm:
    case Form::kAj:
      break;
  }
  throw StatsError("STAT_FORM");
}

std::optional<double> resample_estimate(Form form, double p, std::span<const RunMetric> runs,
                                        std::span<const std::uint32_t> idx, const QuantPool* pool) {
  switch (form) {
    case Form::kRatio:
    case Form::kRms: {
      double sa = 0.0;
      double sb = 0.0;
      for (const std::uint32_t u : idx) {
        sa = sa + runs[u].a;
        sb = sb + runs[u].b;
      }
      if (sb == 0.0) return std::nullopt;  // 0/0 is neither 0 nor redrawn (CH11 11.10 domain)
      const double q = sa / sb;
      return form == Form::kRatio ? q : std::sqrt(q);
    }
    case Form::kMean: {
      double s = 0.0;
      for (const std::uint32_t u : idx) s = s + runs[u].y;
      return s / static_cast<double>(idx.size());
    }
    case Form::kQuant: {
      if (pool == nullptr) throw StatsError("STAT_FORM");
      std::vector<std::int64_t> count(runs.size(), 0);
      for (const std::uint32_t u : idx) ++count[u];
      return pool->quantile(count, p);
    }
    case Form::kKm:
    case Form::kAj:
      break;
  }
  throw StatsError("STAT_FORM");
}

}  // namespace sim::eval::stats
