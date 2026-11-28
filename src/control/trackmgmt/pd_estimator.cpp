// SPDX-License-Identifier: MIT
// src/control/trackmgmt/pd_estimator.cpp (sim_control). MDL-TRK-PDEST-v1, CH07 7.9.
#include "control/trackmgmt/pd_estimator.hpp"

#include <array>
#include <cmath>
#include <limits>

#include "control/plan/expected_snr.hpp"
#include "core/constants.hpp"
#include "core/num/fmin.hpp"
#include "core/num/gammainv.hpp"

namespace sim::control {

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr int kMixMaxTerms = 5000;
// ln of the mixture stop ratio 1e-18 (EQ-07-050), the literal of core/constants.hpp (CH03 3.7.2, REQ-EXE-023: no
// transcendental function of a constant at run time). The unit's tests check that it equals std::log(1e-18) on the
// pinned toolset.
constexpr double kLnMixTail = sim::constants::PDEST_LN_MIX_TAIL;
constexpr std::size_t kMedianMax = 20;   // upper end of track_mgmt.pdest.median_window (7.9.7)

// P(n, x) by INF-NUM-v1 N4 (EQ-03-033); outside its domain (x > 700) the value is reported as not available.
StatValue p_low(std::int64_t n, double x) noexcept {
  const num::Scalar s = num::p_lower(n, x);
  return {s.ok(), s.value};
}

double binom(int a, int b) noexcept {  // C(a, b) for small non-negative integers, exact in binary64
  double r = 1.0;
  for (int i = 1; i <= b; ++i) r = r * static_cast<double>(a - b + i) / static_cast<double>(i);
  return r;
}

struct Shape {
  int n;
  int m;
  double beta;
};
Shape shape_of(double rbar, int k, PdFluct fl) noexcept {
  const double kd = static_cast<double>(k);
  if (fl == PdFluct::SW3) return {k - 2, 2, 1.0 + kd * rbar / 2.0};
  return {k - 1, 1, 1.0 + kd * rbar};
}

// SPEC-GAP: EQ-07-050 states the formulas and the branch rule, but not the order of the partial-fraction sums or of
// the log-domain mixture sum. Chosen: A terms in ascending i = 1..n, B terms in ascending j = 1..m (f: B sum first,
// then the A sum, as printed; F: A sum first, then B); the mixture keeps all log terms and adds exp(l - max) in
// ascending j. The mixture stop rule is applied to the sum being computed (ln f and F are separate calls), so a
// detection sample never evaluates P(n, z) at a large z.
StatValue pf_ln_pdf(double z, const Shape& s) noexcept {
  const double zeta = 1.0 - 1.0 / s.beta;
  const double lnz = std::log(z);
  double acc = 0.0;
  for (int j = 1; j <= s.m; ++j) {
    const int l = s.m - j;
    const double bj = std::pow(zeta, -s.n) * binom(s.n + l - 1, l) * ((l % 2 == 0) ? 1.0 : -1.0) * std::pow(zeta, -l);
    acc = acc + bj * std::exp(static_cast<double>(j - 1) * lnz - std::lgamma(static_cast<double>(j)));
  }
  for (int i = 1; i <= s.n; ++i) {
    const int l = s.n - i;
    const double ai = std::pow(-zeta, -s.m) * binom(s.m + l - 1, l) * std::pow(zeta, -l);
    acc = acc + ai * std::exp(static_cast<double>(i - 1) * lnz - std::lgamma(static_cast<double>(i)) - z * zeta);
  }
  if (!(acc > 0.0)) return {false, kNaN};
  const double v = (-z / s.beta - static_cast<double>(s.m) * std::log(s.beta)) + std::log(acc);
  return {std::isfinite(v), v};
}

StatValue pf_cdf(double z, const Shape& s) noexcept {
  const double zeta = 1.0 - 1.0 / s.beta;
  double acc = 0.0;
  for (int i = 1; i <= s.n; ++i) {
    const int l = s.n - i;
    const double ai = std::pow(-zeta, -s.m) * binom(s.m + l - 1, l) * std::pow(zeta, -l);
    const StatValue p = p_low(i, z);
    if (!p.ok) return {false, kNaN};
    acc = acc + ai * p.value;
  }
  for (int j = 1; j <= s.m; ++j) {
    const int l = s.m - j;
    const double bj = std::pow(zeta, -s.n) * binom(s.n + l - 1, l) * ((l % 2 == 0) ? 1.0 : -1.0) * std::pow(zeta, -l);
    const StatValue p = p_low(j, z / s.beta);
    if (!p.ok) return {false, kNaN};
    acc = acc + bj * std::pow(s.beta, j) * p.value;
  }
  const double v = acc / std::pow(s.beta, s.m);
  return {std::isfinite(v), v};
}

StatValue mix_ln_pdf(double z, const Shape& s, std::vector<double>& terms) noexcept {
  const double zeta = 1.0 - 1.0 / s.beta;
  const double lnz = std::log(z);
  const double lnzeta = std::log(zeta);
  const double j_pk = zeta * z / (1.0 - zeta) + static_cast<double>(s.m);
  double lw = static_cast<double>(s.m) * std::log1p(-zeta);
  terms.clear();
  double mx = -std::numeric_limits<double>::infinity();
  double run = 0.0;  // sum of exp(t - mx) so far
  for (int j = 0;; ++j) {
    if (j >= kMixMaxTerms) return {false, kNaN};
    const int sh = s.n + s.m + j;
    const double lt = lw + static_cast<double>(sh - 1) * lnz - z - std::lgamma(static_cast<double>(sh));
    terms.push_back(lt);   // within the reserved capacity (kMixMaxTerms)
    if (lt > mx) {
      run = run * std::exp(mx - lt) + 1.0;
      mx = lt;
    } else {
      run = run + std::exp(lt - mx);
    }
    if (static_cast<double>(j) > j_pk && lt < mx + std::log(run) + kLnMixTail) break;
    lw = lw + lnzeta + std::log(static_cast<double>(s.m + j) / static_cast<double>(j + 1));
  }
  double sum = 0.0;
  for (const double t : terms) sum = sum + std::exp(t - mx);
  const double v = mx + std::log(sum);
  return {std::isfinite(v), v};
}

StatValue mix_cdf(double z, const Shape& s) noexcept {
  const double zeta = 1.0 - 1.0 / s.beta;
  const double lnzeta = std::log(zeta);
  const double j_pk = zeta * z / (1.0 - zeta) + static_cast<double>(s.m);
  double lw = static_cast<double>(s.m) * std::log1p(-zeta);
  double f = 0.0;
  for (int j = 0;; ++j) {
    if (j >= kMixMaxTerms) return {false, kNaN};
    const StatValue p = p_low(s.n + s.m + j, z);
    if (!p.ok) return {false, kNaN};
    const double term = std::exp(lw) * p.value;
    f = f + term;
    if (static_cast<double>(j) > j_pk && term < 1e-18 * f) break;
    lw = lw + lnzeta + std::log(static_cast<double>(s.m + j) / static_cast<double>(j + 1));
  }
  return {std::isfinite(f), f};
}

bool use_mixture(double z, const Shape& s) noexcept {
  const double zeta = 1.0 - 1.0 / s.beta;
  return zeta <= 0.5 && zeta * z <= 50.0;
}

}  // namespace

void SampleWindow::reset(std::size_t capacity) {
  buf_.assign(capacity, PdEstSample{});
  head_ = 0;
  size_ = 0;
}

void SampleWindow::push_back(const PdEstSample& s) noexcept {
  const std::size_t cap = buf_.size();
  if (size_ < cap) {
    buf_[(head_ + size_) % cap] = s;
    ++size_;
  } else {
    buf_[head_] = s;
    head_ = (head_ + 1) % cap;
  }
}

// SPEC-GAP: EQ-07-049 is a formula, not an operation list. SW3: ln f = -a y + ln(a*a + ((a - a*a) * a) * y),
// F = P(2, a eta) + ((a*a) * eta) * exp(-a eta). SW1: ln f = -y/beta - ln beta, F = -expm1(-eta/beta).
StatValue stat_ln_pdf(double z, double rbar, int k_stat, PdFluct fluct, std::vector<double>& work) noexcept {
  if (!(z > 0.0) || k_stat < 1) return {false, kNaN};
  if (k_stat == 1) {
    if (fluct == PdFluct::SW3) {
      const double beta = 1.0 + rbar / 2.0;
      const double a = 1.0 / beta;
      const double v = -a * z + std::log(a * a + (a - a * a) * a * z);
      return {std::isfinite(v), v};
    }
    const double beta = 1.0 + rbar;
    const double v = -z / beta - std::log(beta);
    return {std::isfinite(v), v};
  }
  const Shape s = shape_of(rbar, k_stat, fluct);
  if (s.n == 0) {
    const double v = ((static_cast<double>(s.m - 1) * std::log(z) - z / s.beta) - std::lgamma(static_cast<double>(s.m))) -
                     static_cast<double>(s.m) * std::log(s.beta);
    return {std::isfinite(v), v};
  }
  return use_mixture(z, s) ? mix_ln_pdf(z, s, work) : pf_ln_pdf(z, s);
}

StatValue stat_cdf(double z, double rbar, int k_stat, PdFluct fluct) noexcept {
  if (!(z >= 0.0) || k_stat < 1) return {false, kNaN};
  if (k_stat == 1) {
    if (fluct == PdFluct::SW3) {
      const double beta = 1.0 + rbar / 2.0;
      const double a = 1.0 / beta;
      const StatValue p = p_low(2, a * z);
      if (!p.ok) return p;
      const double v = p.value + (a * a * z) * std::exp(-a * z);
      return {std::isfinite(v), v};
    }
    const double beta = 1.0 + rbar;
    return {true, -std::expm1(-z / beta)};
  }
  const Shape s = shape_of(rbar, k_stat, fluct);
  if (s.n == 0) return p_low(s.m, z / s.beta);
  return use_mixture(z, s) ? mix_cdf(z, s) : pf_cdf(z, s);
}

PdEstimator::PdEstimator(const TrackerConfig& cfg, const PlanPd& plan) : cfg_(cfg), plan_(plan) {
  mix_terms_.reserve(static_cast<std::size_t>(kMixMaxTerms));
}

double PdEstimator::log_lik(const SampleWindow& w, double u_db) const {
  // SPEC-GAP: EQ-07-051 gives 10^(u/10) g; computed as std::pow(10.0, u / 10.0) * g, then clamped (EQ-07-048).
  const double base = std::pow(10.0, u_db / 10.0);
  double s = 0.0;
  for (std::size_t i = 0; i < w.size(); ++i) {
    const PdEstSample& x = w[i];
    const double rbar = clamp_snr(base * x.g);   // EQ-07-048
    const StatValue v = x.det ? stat_ln_pdf(x.y, rbar, x.k_stat, cfg_.fluct, mix_terms_)
                              : stat_cdf(x.eta_stat, rbar, x.k_stat, cfg_.fluct);
    if (!v.ok) return kNaN;
    const double term = x.det ? v.value : std::log(v.value);
    s = s + term;
  }
  return s;
}

PdEstFit PdEstimator::fit(const SampleWindow& w, const PdEstState& prev) const {
  PdEstFit out{};
  const double ulo = kPdestULoDb;
  const double uhi = kPdestUHiDb;
  bool nonfinite = false;
  const auto ell = [&](double u) {
    const double v = log_lik(w, u);
    if (!std::isfinite(v)) nonfinite = true;
    return v;
  };
  const num::FminResult fm = num::fmin([&](double u) { return -ell(u); }, ulo, uhi, kPdestTolDb);
  double u_hat = fm.x;
  double l_hat = -fm.fx;
  const double l_lo = ell(ulo);
  const double l_hi = ell(uhi);
  // End-point comparison; ties keep the earlier of fmin, u_lo, u_hi (7.9.4).
  if (l_lo > l_hat) {
    u_hat = ulo;
    l_hat = l_lo;
  }
  if (l_hi > l_hat) {
    u_hat = uhi;
    l_hat = l_hi;
  }
  out.iterations = fm.evaluations;
  if (nonfinite) {  // W-PDEST: keep the previous u_LB, or u_lo if there is none
    out.nonfinite = true;
    out.computed = false;
    out.u_hat_db = prev.valid ? prev.u_hat_db : ulo;
    out.u_lb_db = prev.valid ? prev.u_lb_db : ulo;
    return out;
  }
  if (fm.numbound && prev.valid) {  // W-NUMBOUND at the fmin limit: keep the previous estimate
    out.numbound = true;
    out.u_hat_db = prev.u_hat_db;
    out.u_lb_db = prev.u_lb_db;
    return out;
  }
  out.numbound = fm.numbound;
  out.u_hat_db = u_hat;
  out.computed = true;
  // u_LB: l(u_lo) >= l(u_hat) - Delta gives u_lo (N6 records W-NUMBOUND); otherwise N6 real bisection.
  const num::BisectResult lb =
      num::profile_lower_bound(ell, ulo, u_hat, l_hat, sim::constants::PDEST_DELTA_L, kPdestTolDb);   // EQ-07-052
  out.iterations = out.iterations + lb.iterations;
  if (nonfinite) {
    out.nonfinite = true;
    out.u_lb_db = prev.valid ? prev.u_lb_db : ulo;
    return out;
  }
  if (lb.numbound) {
    out.numbound = true;
    if (lb.iterations > 0 && prev.valid) {  // bisection limit: keep the previous u_LB
      out.u_lb_db = prev.u_lb_db;
      return out;
    }
  }
  out.u_lb_db = lb.x;
  return out;
}

void PdEstimator::prepare(PdEstState& st) const {
  if (st.window.capacity() == 0) st.window.reset(static_cast<std::size_t>(cfg_.pdest_window));
}

PdEstFit PdEstimator::refit(PdEstState& st) const {
  // MDL-TRK-PDEST-v1: every track maintains the CMLE-LB estimate u_hat, u_LB under every variant (expected_snr_db and
  // plan_pd of 7.13.3 read it); the variant only selects the reference SNR of EQ-07-053 (pd_hat).
  const PdEstFit f = fit(st.window, st);
  st.u_hat_db = f.u_hat_db;
  st.u_lb_db = f.u_lb_db;
  st.valid = true;
  return f;
}

PdEstFit PdEstimator::insert(PdEstState& st, const PdEstSample& s, bool hit) const {
  if (!hit) {
    st.miss_run.push_back(s);
    return PdEstFit{};
  }
  prepare(st);
  for (const PdEstSample& m : st.miss_run) st.window.push_back(m);
  st.miss_run.clear();
  st.window.push_back(s);
  return refit(st);
}

PdEstFit PdEstimator::end_miss_run(PdEstState& st) const {
  prepare(st);
  for (const PdEstSample& m : st.miss_run) st.window.push_back(m);
  st.miss_run.clear();
  return refit(st);
}

double PdEstimator::median5_ref(const PdEstState& st) const noexcept {
  // EQ-07-054: v = (y~ - 1) / g, y~ = y / k (detection) or 10^(-delta_m/10) eta / k (miss); median of the last N_m
  // samples of the window followed by the current miss run; an even count takes the smaller middle value.
  const std::size_t nw = st.window.size();
  const std::size_t total = nw + st.miss_run.size();
  std::size_t nm = static_cast<std::size_t>(cfg_.median_window);
  if (nm > kMedianMax) nm = kMedianMax;
  const std::size_t first = total > nm ? total - nm : 0;
  std::array<double, kMedianMax> v{};
  std::size_t n = 0;
  const double miss_fac = std::pow(10.0, -cfg_.median_miss_offset_db / 10.0);
  for (std::size_t i = first; i < total; ++i) {
    const PdEstSample& s = i < nw ? st.window[i] : st.miss_run[i - nw];
    const double kd = static_cast<double>(s.k_stat);
    const double yt = s.det ? s.y / kd : (miss_fac * s.eta_stat) / kd;
    v[n++] = (yt - 1.0) / s.g;
  }
  if (n == 0) return kNaN;
  for (std::size_t i = 1; i < n; ++i) {   // insertion sort, ascending
    const double x = v[i];
    std::size_t j = i;
    while (j > 0 && x < v[j - 1]) {
      v[j] = v[j - 1];
      --j;
    }
    v[j] = x;
  }
  const double med = v[(n - 1) / 2];
  return med > 1e-2 ? med : 1e-2;
}

bool PdEstimator::has_estimate(const PdEstState& st) const noexcept {
  switch (cfg_.pdest) {
    case PdEstVariant::DESIGN: return true;
    case PdEstVariant::MEDIAN5: return !st.window.empty() || !st.miss_run.empty();
    case PdEstVariant::CMLE_LB: break;
  }
  return st.valid && !st.window.empty();
}

PdHat PdEstimator::pd_hat(const PdEstState& st, double g_next, int k, double eta, LookCombine comb) const {
  if (cfg_.pdest == PdEstVariant::DESIGN) return {num::Status::Ok, cfg_.pd_design};
  if (!has_estimate(st)) return {num::Status::OutOfDomain, kNaN};
  const double ref = (cfg_.pdest == PdEstVariant::MEDIAN5) ? median5_ref(st) : std::pow(10.0, st.u_lb_db / 10.0);
  const num::PdResult r = plan_.pd(ref * g_next, k, eta, comb);
  if (r.status != num::Status::Ok) return {r.status, kNaN};
  const double pd = r.pd > cfg_.pd_cap ? cfg_.pd_cap : r.pd;
  return {num::Status::Ok, pd};
}

PdHat PdEstimator::pd_plan(const PdEstState& st, double g_next, int k, double eta, LookCombine comb,
                           bool use_mle) const {
  if (!st.valid || st.window.empty()) return {num::Status::OutOfDomain, kNaN};
  const double ref = std::pow(10.0, (use_mle ? st.u_hat_db : st.u_lb_db) / 10.0);
  const num::PdResult r = plan_.pd(ref * g_next, k, eta, comb);
  if (r.status != num::Status::Ok) return {r.status, kNaN};
  return {num::Status::Ok, r.pd};
}

}  // namespace sim::control
