// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/stats/bootstrap.hpp (sim_eval). Run-level bootstrap of CH11 EQ-11-043: resample indices from the campaign
// EVAL stream K(M, 2^64 - 1, 10, e, b) (CH03 3.6.1), the percentile rank rule, and the rule for undefined replicates
// (CH11 11.10 domain: dropped, N'_boot in the ranks, W-BOOTUNDEF above the fraction kBootUndefMaxFrac or when a rank
// leaves [1, N'_boot]).
//
// The key holds neither cell nor policy, so every cell and arm with the same R uses the same indices, and a paired
// bootstrap is paired by construction (EQ-11-043). IndexCache keeps the indices per (e, R) up to a memory
// budget, dropping the least recently used set first.

#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "eval/stats/stat_types.hpp"

namespace sim::eval::stats {

// u_{b,q} for b = 1 .. N_boot and q = 1 .. R: 0-based positions into the cell's runs in ascending run number.
class ResampleIndices {
 public:
  ResampleIndices(std::uint64_t master_seed, std::int64_t e, std::int64_t r, std::int64_t n_boot);
  [[nodiscard]] std::int64_t metric() const noexcept { return e_; }
  [[nodiscard]] std::int64_t runs() const noexcept { return r_; }
  [[nodiscard]] std::int64_t n_boot() const noexcept { return n_boot_; }
  // The R draws of replicate b (1-based), in draw order q = 1 .. R.
  [[nodiscard]] std::span<const std::uint32_t> replicate(std::int64_t b) const;
  [[nodiscard]] std::size_t bytes() const noexcept { return idx_.size() * sizeof(std::uint32_t); }

 private:
  std::int64_t e_;
  std::int64_t r_;
  std::int64_t n_boot_;
  std::vector<std::uint32_t> idx_;
};

class IndexCache {
 public:
  static constexpr std::size_t kDefaultBudget = std::size_t{512} << 20;  // 512 MiB
  IndexCache(std::uint64_t master_seed, std::int64_t n_boot, std::size_t budget_bytes = kDefaultBudget)
      : master_(master_seed), n_boot_(n_boot), budget_(budget_bytes) {}
  // The campaign's cache: M = campaign.master_seed, N_boot = kBootstrapB (StatParams::n_boot).
  explicit IndexCache(const StatParams& p, std::size_t budget_bytes = kDefaultBudget)
      : IndexCache(p.master_seed, p.n_boot, budget_bytes) {}
  // Indices of metric number e for R >= 1 runs. The reference stays valid until the next get().
  const ResampleIndices& get(std::int64_t e, std::int64_t r);
  [[nodiscard]] std::int64_t n_boot() const noexcept { return n_boot_; }
  [[nodiscard]] std::uint64_t master_seed() const noexcept { return master_; }

 private:
  std::uint64_t master_;
  std::int64_t n_boot_;
  std::size_t budget_;
  std::size_t used_ = 0;
  std::list<std::unique_ptr<ResampleIndices>> lru_;  // most recently used first
};

// Percentile limits at one-sided level a on each side: lower = theta*_(floor((N'+1)a)),
// upper = theta*_(ceil((N'+1)(1-a))) = theta*_(N'+1-lower), replicates sorted by (value, replicate number). A product
// (N'+1)a within 1e-9 of an integer counts as that integer (a decimal level stored 1 ulp low keeps its exact ranks).
struct BootBounds {
  bool ok = false;             // false: W-BOOTUNDEF (no interval)
  double lo = 0.0;
  double hi = 0.0;
  std::int64_t n_defined = 0;  // N'_boot
};

// values[b-1] is replicate b; nullopt marks an undefined replicate.
[[nodiscard]] BootBounds percentile_bounds(std::span<const std::optional<double>> values, double a,
                                           double bootundef_max_frac);

// EQ-11-058: whether n values can limit their quantile of level p at tail probability a on each side. No resample leaves
// the range of the values, and all n of them lie on one side of the quantile with probability max(p, 1 - p)^n.
[[nodiscard]] bool quantile_has_interval(double p, std::int64_t n, double a) noexcept;

// Replicate values theta*_b, b = 1 .. N_boot, of f(idx) over the indices of one (e, R).
template <class F>
std::vector<std::optional<double>> replicates(const ResampleIndices& ix, F&& f) {
  std::vector<std::optional<double>> out;
  out.reserve(static_cast<std::size_t>(ix.n_boot()));
  for (std::int64_t b = 1; b <= ix.n_boot(); ++b) out.push_back(f(ix.replicate(b)));
  return out;
}

}  // namespace sim::eval::stats
