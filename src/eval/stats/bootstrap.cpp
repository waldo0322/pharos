// SPDX-License-Identifier: MIT
// src/eval/stats/bootstrap.cpp (sim_eval). CH11 EQ-11-043.
#include "eval/stats/bootstrap.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include <pharos/rng.hpp>

#include "core/rng/key.hpp"

namespace sim::eval::stats {

ResampleIndices::ResampleIndices(std::uint64_t master_seed, std::int64_t e, std::int64_t r, std::int64_t n_boot)
    : e_(e), r_(r), n_boot_(n_boot) {
  if (r < 1 || r > static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()) || n_boot < 1 || e < 0) {
    throw StatsError("STAT_BOOT_DOMAIN");
  }
  idx_.resize(static_cast<std::size_t>(r) * static_cast<std::size_t>(n_boot));
  std::size_t k = 0;
  for (std::int64_t b = 1; b <= n_boot; ++b) {
    rng::Stream st(rng::derive_key(master_seed, rng::kCampaignRun, rng::Purpose::Eval, static_cast<std::uint64_t>(e),
                                   static_cast<std::uint64_t>(b)));
    for (std::int64_t q = 0; q < r; ++q) idx_[k++] = static_cast<std::uint32_t>(st.uniform_int(0, r - 1));
  }
}

std::span<const std::uint32_t> ResampleIndices::replicate(std::int64_t b) const {
  const std::size_t r = static_cast<std::size_t>(r_);
  return std::span<const std::uint32_t>(idx_).subspan(static_cast<std::size_t>(b - 1) * r, r);
}

const ResampleIndices& IndexCache::get(std::int64_t e, std::int64_t r) {
  for (auto it = lru_.begin(); it != lru_.end(); ++it) {
    if ((*it)->metric() == e && (*it)->runs() == r) {
      lru_.splice(lru_.begin(), lru_, it);
      return *lru_.front();
    }
  }
  auto fresh = std::make_unique<ResampleIndices>(master_, e, r, n_boot_);
  const std::size_t need = fresh->bytes();
  while (!lru_.empty() && used_ + need > budget_) {
    used_ -= lru_.back()->bytes();
    lru_.pop_back();
  }
  used_ += need;
  lru_.push_front(std::move(fresh));
  return *lru_.front();
}

BootBounds percentile_bounds(std::span<const std::optional<double>> values, double a, double bootundef_max_frac) {
  BootBounds out;
  std::vector<std::pair<double, std::size_t>> def;  // (value, replicate number), sorted below
  def.reserve(values.size());
  for (std::size_t i = 0; i < values.size(); ++i) {
    if (values[i]) def.emplace_back(*values[i], i + 1);
  }
  const std::int64_t n_all = static_cast<std::int64_t>(values.size());
  const std::int64_t n_def = static_cast<std::int64_t>(def.size());
  out.n_defined = n_def;
  if (n_all == 0) return out;
  const double undef_frac = static_cast<double>(n_all - n_def) / static_cast<double>(n_all);
  if (undef_frac > bootundef_max_frac) return out;
  // EQ-11-043 rank rule: y = (N' + 1) a in binary64 is taken as the nearest integer when it is within 1e-9 of one,
  // else floor(y), as the lower rank; the upper rank is (N' + 1) - lower.
  const std::int64_t m = n_def + 1;
  const double y = static_cast<double>(m) * a;
  const double y_int = std::round(y);
  const std::int64_t r_lo = static_cast<std::int64_t>(std::fabs(y - y_int) <= 1e-9 ? y_int : std::floor(y));
  const std::int64_t r_hi = m - r_lo;
  if (r_lo < 1 || r_lo > n_def || r_hi < 1 || r_hi > n_def) return out;
  std::sort(def.begin(), def.end());  // value ascending, then replicate number ascending
  out.ok = true;
  out.lo = def[static_cast<std::size_t>(r_lo - 1)].first;
  out.hi = def[static_cast<std::size_t>(r_hi - 1)].first;
  return out;
}

bool quantile_has_interval(double p, std::int64_t n, double a) noexcept {
  const double q = std::max(p, 1.0 - p);
  if (q >= 1.0) return false;  // a maximum or a minimum
  double one_side = 1.0;
  for (std::int64_t i = 0; i < n && one_side > a; ++i) one_side = one_side * q;
  return one_side <= a;
}

}  // namespace sim::eval::stats
