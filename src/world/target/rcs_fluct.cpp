// SPDX-License-Identifier: MIT
// src/world/target/rcs_fluct.cpp (sim_world). MDL-TGT-RCSFLUCT-v1 and MDL-TGT-RCSCORR-v1 (CH05 5.8).
#include "world/target/rcs_fluct.hpp"

#include <algorithm>
#include <cmath>

#include "core/errors.hpp"
#include "core/rng/key.hpp"
#include "core/time.hpp"

namespace sim::world::target {

namespace {
constexpr std::int64_t kOuCheckpointStride = 4096;  // SPEC-GAP: 5.8.2 lets the grid values be stored from n = 0 on
                                                    // but gives no storage rule; checkpoints every 4 096 cells, as
                                                    // the truth grid (5.1a.6), bound the memory and the recomputation.
}  // namespace

double rcs_dof(const RcsFluctParams& p) {
  switch (p.fluct) {
    case RcsFluctVariant::SW0: return 0.0;
    case RcsFluctVariant::SW1:
    case RcsFluctVariant::SW2: return 1.0;
    case RcsFluctVariant::SW3:
    case RcsFluctVariant::SW4: return 2.0;
  }
  return 0.0;
}

bool rcs_is_pulse(const RcsFluctParams& p) {
  return p.fluct == RcsFluctVariant::SW2 || p.fluct == RcsFluctVariant::SW4;
}

RcsFluctParams with_target(const RcsFluctParams& run, const RcsTargetParams& tgt) {
  RcsFluctParams p = run;
  p.tau_c_s = tgt.tau_c_s;
  return p;
}

bool check_rcs_params(const RcsFluctParams& p, Findings& findings) {
  bool ok = true;
  auto err = [&](const char* rule, const Msg& m) {
    add_finding(findings, rule, Severity::Error, kNoTarget, -1, m);
    ok = false;
  };
  if (p.corr == RcsCorrVariant::OU_GRID && p.fluct != RcsFluctVariant::SW0) {
    if (rcs_is_pulse(p))
      err(kRuleCfgCombination, Msg() << "a pulse-type RCS fluctuation with MDL-TGT-RCSCORR-v1:OU-GRID (CH10 combination rule 2)");
    if (!(p.tau_c_s > 0.0)) err(kRuleCfgRequired, Msg() << "OU-GRID needs target.rcs.tau_c_s > 0 (CH05 5.8.3)");
  }
  return ok;
}

RcsSampler::RcsSampler(const RcsFluctParams& p, std::uint64_t master, std::uint64_t run, rng::DrawSlot* slot)
    : p_(p), master_(master), run_(run), slot_(slot), run_values_(derive(p)) {}

RcsSampler::Derived RcsSampler::derive(const RcsFluctParams& p) const {
  Derived d;
  d.k = rcs_dof(p);
  d.pulse = rcs_is_pulse(p);
  if (p.corr == RcsCorrVariant::OU_GRID && p.fluct != RcsFluctVariant::SW0 && p.tau_c_s > 0.0) {
    d.k_int = static_cast<int>(d.k);
    const double h_c = sim::to_seconds(kOuStepUs);
    d.ou_a = std::exp(-h_c / (2.0 * p.tau_c_s));  // EQ-05-054, once
    d.ou_b = std::sqrt(1.0 - d.ou_a * d.ou_a);
  }
  return d;
}

void RcsSampler::set_target(TargetId tid, const RcsTargetParams& tp) {
  if (ou_.count(tid) != 0)
    core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, -1, "INTERNAL",
                         "RCS parameters of target {} set after its first look", tid);
  target_values_[tid] = derive(with_target(p_, tp));
}

const RcsSampler::Derived& RcsSampler::of(TargetId tid) const {
  const auto it = target_values_.find(tid);
  return it == target_values_.end() ? run_values_ : it->second;
}

void RcsSampler::ou_advance(const Derived& d, TargetId tid, std::int64_t& n, std::vector<double>& re,
                            std::vector<double>& im) const {
  const std::int64_t next = n + 1;
  // grid cell n: stream RNG(master, run, 3 RCS, TargetId, n), complex_normal() for j = 1..K in order (5.8.2)
  rng::Stream s(rng::derive_key(master_, run_, rng::Purpose::Rcs, tid, static_cast<std::uint64_t>(next)), slot_);
  for (std::size_t j = 0; j < re.size(); ++j) {
    const std::pair<double, double> w = s.complex_normal();
    if (next == 0) {
      re[j] = w.first;
      im[j] = w.second;
    } else {
      re[j] = d.ou_a * re[j] + d.ou_b * w.first;  // z <- a z + b w, real and imaginary parts separately
      im[j] = d.ou_a * im[j] + d.ou_b * w.second;
    }
  }
  n = next;
}

double RcsSampler::ou_sum(const std::vector<double>& re, const std::vector<double>& im) const {
  double sum = 0.0;
  for (std::size_t j = 0; j < re.size(); ++j) sum = sum + (re[j] * re[j] + im[j] * im[j]);  // j ascending
  return sum;
}

double RcsSampler::ou_sigma(TargetId tid, std::int64_t n, double sigma_bar) {
  const Derived& d = of(tid);
  if (d.k_int < 1 || n < 0)
    core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, -1, "INTERNAL",
                         "OU-GRID value {} of target {} without an OU grid", n, tid);
  OuTarget& t = ou_[tid];
  if (t.re.empty()) {
    t.re.assign(static_cast<std::size_t>(d.k_int), 0.0);
    t.im.assign(static_cast<std::size_t>(d.k_int), 0.0);
  }
  const double scale = sigma_bar / d.k;  // sigma_n = (sigma_bar / K) * (sum_j |z_j,n|^2) (5.8.2)
  if (n >= t.n) {
    while (t.n < n) {
      ou_advance(d, tid, t.n, t.re, t.im);
      if (t.n % kOuCheckpointStride == 0 && t.cps.size() == static_cast<std::size_t>(t.n / kOuCheckpointStride)) {
        std::vector<double> cp(t.re);
        cp.insert(cp.end(), t.im.begin(), t.im.end());
        t.cps.push_back(std::move(cp));
      }
    }
    return scale * ou_sum(t.re, t.im);
  }
  // An earlier cell: recompute from its checkpoint with the same recursion (no cell is skipped, 5.8.2).
  const std::size_t m = static_cast<std::size_t>(n / kOuCheckpointStride);
  const std::vector<double>& cp = t.cps[m];
  std::vector<double> re(cp.begin(), cp.begin() + d.k_int), im(cp.begin() + d.k_int, cp.end());
  std::int64_t cur = static_cast<std::int64_t>(m) * kOuCheckpointStride;
  while (cur < n) ou_advance(d, tid, cur, re, im);
  return scale * ou_sum(re, im);
}

void RcsSampler::sample_look(TargetId tid, std::uint64_t ell, Time t_spawn_us, Time t_ls_us, double sigma_bar,
                             std::span<double> out) {
  if (p_.fluct == RcsFluctVariant::SW0) {  // no fluctuation, no draws
    std::fill(out.begin(), out.end(), sigma_bar);
    return;
  }
  if (p_.corr == RcsCorrVariant::OU_GRID) {
    const std::int64_t cell = core::floor_div(t_ls_us - t_spawn_us, kOuStepUs);  // EQ-05-057
    // A look with t_ls < t_spawn (it straddles the spawn, CH06 EQ-06-013) uses cell 0: n = max(0, floor(...)) (5.8.2);
    // its mean RCS query(n, t_ls).rcs_mean_m2 is the spawn value (5.1.3).
    const std::int64_t n = std::max<std::int64_t>(cell, 0);
    std::fill(out.begin(), out.end(), ou_sigma(tid, n, sigma_bar));
    return;
  }
  // INDEPENDENT: stream RNG(master, run, 3 RCS, TargetId, ell) (EQ-05-053); sigma = (sigma_bar * G) / K for the scan
  // and the pulse type (EQ-05-050 and its operation order, 5.8.1).
  const Derived& d = of(tid);
  rng::Stream s(rng::derive_key(master_, run_, rng::Purpose::Rcs, tid, ell), slot_);
  if (d.pulse) {
    for (double& x : out) {  // dwell i takes the (i + 1)-th draw (5.8.2)
      const double g = s.gamma(d.k);
      x = (sigma_bar * g) / d.k;
    }
    return;
  }
  const double g = s.gamma(d.k);
  std::fill(out.begin(), out.end(), (sigma_bar * g) / d.k);
}

}  // namespace sim::world::target
