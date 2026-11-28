// SPDX-License-Identifier: MIT
// src/eval/stats/survival.cpp (sim_eval). CH11 EQ-11-017, EQ-11-018, EQ-11-055.
#include "eval/stats/survival.hpp"

#include <algorithm>
#include <limits>

#include "eval/stats/stat_types.hpp"

namespace sim::eval::stats {

std::vector<KmStep> kaplan_meier(std::span<const SurvivalSample> samples) {
  std::vector<SurvivalSample> v(samples.begin(), samples.end());
  std::stable_sort(v.begin(), v.end(), [](const SurvivalSample& l, const SurvivalSample& r) { return l.t_us < r.t_us; });
  std::vector<KmStep> out;
  double s = 1.0;
  std::array<double, kCauseCount> cif{};
  const std::int64_t total = static_cast<std::int64_t>(v.size());
  std::size_t i = 0;
  while (i < v.size()) {
    const std::int64_t u = v[i].t_us;
    const std::int64_t n_at_risk = total - static_cast<std::int64_t>(i);  // T_j >= u
    std::int64_t d = 0;
    std::array<std::int64_t, kCauseCount> dq{};
    std::size_t j = i;
    for (; j < v.size() && v[j].t_us == u; ++j) {
      if (!v[j].event) continue;
      ++d;
      if (v[j].cause < kCauseCount) ++dq[v[j].cause];
    }
    if (d > 0) {
      const double nr = static_cast<double>(n_at_risk);
      for (std::size_t q = 0; q < kCauseCount; ++q) {  // S-hat(u_{m-1}) d_{q,m} / n_m
        if (dq[q] > 0) cif[q] = cif[q] + s * static_cast<double>(dq[q]) / nr;
      }
      s = s * (1.0 - static_cast<double>(d) / nr);
      out.push_back({u, n_at_risk, d, s, cif});
    }
    i = j;
  }
  return out;
}

namespace {

const KmStep* last_step_at(std::span<const KmStep> steps, std::int64_t t_us) noexcept {
  const KmStep* last = nullptr;
  for (const KmStep& k : steps) {
    if (k.u_us > t_us) break;
    last = &k;
  }
  return last;
}

// Unsigned integer of any size in 32-bit limbs, least significant first: the products of risk-set counts in the exact
// median test below.
class BigUint {
 public:
  explicit BigUint(std::uint32_t v) : limbs_{v} {}

  void mul(std::uint32_t f) {
    std::uint64_t carry = 0;
    for (std::uint32_t& l : limbs_) {
      const std::uint64_t t = static_cast<std::uint64_t>(l) * f + carry;
      l = static_cast<std::uint32_t>(t);
      carry = t >> 32;
    }
    if (carry != 0) limbs_.push_back(static_cast<std::uint32_t>(carry));
    while (limbs_.size() > 1 && limbs_.back() == 0) limbs_.pop_back();
  }

  [[nodiscard]] bool less_equal(const BigUint& o) const noexcept {
    if (limbs_.size() != o.limbs_.size()) return limbs_.size() < o.limbs_.size();
    for (std::size_t i = limbs_.size(); i-- > 0;) {
      if (limbs_[i] != o.limbs_[i]) return limbs_[i] < o.limbs_[i];
    }
    return true;
  }

 private:
  std::vector<std::uint32_t> limbs_;
};

std::uint32_t limb_factor(std::int64_t v) {
  if (v < 0 || v > static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max())) {
    throw StatsError("STAT_KM_DOMAIN");
  }
  return static_cast<std::uint32_t>(v);
}

// S-hat <= 1/2 in exact arithmetic: 2 prod(rest) <= prod(first), one factor pair per block of event times without a
// censoring between them (inside a block n_{m+1} = n_m - d_m, so the product telescopes to rest / first).
bool at_most_half(std::span<const std::int64_t> rest, std::span<const std::int64_t> first) {
  BigUint num(2);
  BigUint den(1);
  for (const std::int64_t r : rest) num.mul(limb_factor(r));
  for (const std::int64_t f : first) den.mul(limb_factor(f));
  return num.less_equal(den);
}

}  // namespace

double survival_at(std::span<const KmStep> steps, std::int64_t t_us) noexcept {
  const KmStep* k = last_step_at(steps, t_us);
  return k == nullptr ? 1.0 : k->s;
}

double cif_at(std::span<const KmStep> steps, std::size_t cause, std::int64_t t_us) noexcept {
  const KmStep* k = last_step_at(steps, t_us);
  return (k == nullptr || cause >= kCauseCount) ? 0.0 : k->cif[cause];
}

// EQ-11-055: S-hat(u_m) <= 0.5 is decided exactly as the rational test 2 prod(n_j - d_j) <= prod n_j. The binary64
// product decides only outside a band around 0.5 that covers its rounding error (at most 3 ulp per step while
// S-hat > 1/2, so 1e-9 holds to 2e6 steps); inside the band the integer products decide.
std::optional<std::int64_t> km_median(std::span<const SurvivalSample> samples) {
  const std::vector<KmStep> steps = kaplan_meier(samples);
  std::vector<std::int64_t> rest;   // n_m - d_m at the last event time of each block
  std::vector<std::int64_t> first;  // n_m at the first event time of each block
  for (std::size_t m = 0; m < steps.size(); ++m) {
    const KmStep& k = steps[m];
    if (m > 0 && steps[m - 1].n_at_risk - steps[m - 1].d == k.n_at_risk) {
      rest.back() = k.n_at_risk - k.d;
    } else {
      first.push_back(k.n_at_risk);
      rest.push_back(k.n_at_risk - k.d);
    }
    const double band = std::max(1e-9, 5e-16 * static_cast<double>(m + 1));
    if (k.s - 0.5 > band) continue;
    if (0.5 - k.s > band || at_most_half(rest, first)) return k.u_us;
  }
  return std::nullopt;
}

}  // namespace sim::eval::stats
