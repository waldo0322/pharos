// SPDX-License-Identifier: MIT
// tests/vvstat/vvstat_tests.cpp. INF-VVSTAT-v1 decision rules of CH14: EQ-14-008 - EQ-14-019, EQ-14-024,
// EQ-14-026, EQ-14-027, EQ-14-030, EQ-14-032, and the 14.6.6 two-stage operating characteristics.
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

#include <pharos/rng.hpp>

#include "core/num/stat_bounds.hpp"
#include "core/rng/key.hpp"
#include "eval/stats/decision.hpp"
#include "eval/stats/paired.hpp"
#include "vvstat/vvstat.hpp"

namespace sim::test::vvstat {

namespace {

double t_quantile(double q, std::int64_t df) {
  const num::Scalar r = num::t_quantile(q, df);
  if (!r.ok()) throw VvError("t quantile outside the domain");
  return r.value;
}

struct MeanSd {
  double mean = 0.0;
  double sd = 0.0;
};
// EQ-14-032: a constant series has mean = that value and s = 0 exactly (decided on the values, not on the rounded
// sum).
MeanSd mean_sd(std::span<const double> v) {
  MeanSd m;
  if (!v.empty() && std::all_of(v.begin(), v.end(), [&](double x) { return x == v.front(); })) {
    m.mean = v.front();
    return m;
  }
  const double n = static_cast<double>(v.size());
  double s = 0.0;
  for (const double x : v) s = s + x;
  m.mean = s / n;
  if (v.size() >= 2) {
    double q = 0.0;
    for (const double x : v) {
      const double d = x - m.mean;
      q = q + d * d;
    }
    m.sd = std::sqrt(q / (n - 1.0));
  }
  return m;
}

}  // namespace

double binom_p2(std::int64_t x, std::int64_t n, double p0) {
  if (n < 2) throw VvError("binomial test: sample size below 2");
  return std::min(1.0, 2.0 * std::min(binom_lower_tail(x, n, p0), binom_upper_tail(x, n, p0)));
}

MultiCell multicell(std::span<const BinCell> cells, double v_min) {
  MultiCell out;
  bool zero = false;
  for (const BinCell& c : cells) {
    if (c.n < 2 || !(c.p >= 0.0 && c.p <= 1.0)) throw VvError("multi-cell test: cell outside the domain");
    if ((c.p == 0.0 && c.x != 0) || (c.p == 1.0 && c.x != c.n)) {  // impossible count: p = 0 at once
      zero = true;
      out.contrib.push_back(std::numeric_limits<double>::infinity());
      out.exact.push_back(true);
      continue;
    }
    const double nd = static_cast<double>(c.n);
    const double v = nd * c.p * (1.0 - c.p);
    if (v >= v_min) {
      const double dev = static_cast<double>(c.x) - nd * c.p;
      out.contrib.push_back(dev * dev / v);
      out.exact.push_back(false);
    } else {
      out.contrib.push_back(chi2_1_inverse(binom_p2(c.x, c.n, c.p)));
      out.exact.push_back(true);
    }
  }
  out.df = static_cast<std::int64_t>(cells.size());
  if (zero) {
    out.x2 = std::numeric_limits<double>::infinity();
    out.p = 0.0;
    return out;
  }
  for (const double c : out.contrib) out.x2 = out.x2 + c;
  out.p = chi2_upper(out.x2, static_cast<double>(out.df));
  return out;
}

Chi2Test multinomial(std::span<const std::int64_t> observed, std::span<const double> pi) {
  if (observed.size() != pi.size() || observed.size() < 2) throw VvError("multinomial: category lists differ");
  std::int64_t n = 0;
  for (const std::int64_t o : observed) n += o;
  std::vector<std::int64_t> obs(observed.begin(), observed.end());
  std::vector<double> exp(pi.size());
  for (std::size_t j = 0; j < pi.size(); ++j) exp[j] = static_cast<double>(n) * pi[j];
  // EQ-14-030 merge: the smallest expected count joins its neighbour of smaller expected count (front one on a tie).
  // SPEC-GAP: the card does not say which category is "the smallest" when several share the smallest expected count;
  // the front one is taken.
  for (;;) {
    std::size_t k = 0;
    for (std::size_t j = 1; j < exp.size(); ++j)
      if (exp[j] < exp[k]) k = j;
    if (exp[k] >= 5.0) break;
    if (exp.size() < 3) throw VvError("multinomial: categories merge down to one");
    std::size_t nb = k == 0 ? 1 : k - 1;
    if (k > 0 && k + 1 < exp.size() && exp[k + 1] < exp[k - 1]) nb = k + 1;
    const std::size_t keep = std::min(k, nb);
    const std::size_t drop = std::max(k, nb);
    exp[keep] = exp[keep] + exp[drop];
    obs[keep] += obs[drop];
    exp.erase(exp.begin() + static_cast<std::ptrdiff_t>(drop));
    obs.erase(obs.begin() + static_cast<std::ptrdiff_t>(drop));
  }
  Chi2Test out;
  for (std::size_t j = 0; j < obs.size(); ++j) {
    const double d = static_cast<double>(obs[j]) - exp[j];
    out.stat = out.stat + d * d / exp[j];
  }
  out.df = static_cast<std::int64_t>(obs.size()) - 1;
  out.p = chi2_upper(out.stat, static_cast<double>(out.df));
  return out;
}

Chi2Test variance_test(double s, std::int64_t n, double sigma0) {
  if (n < 2) throw VvError("variance test: n < 2");
  Chi2Test out;
  out.stat = static_cast<double>(n - 1) * s * s / (sigma0 * sigma0);
  out.df = n - 1;
  const GammaPQ g = gamma_pq(static_cast<double>(out.df) / 2.0, out.stat / 2.0);
  out.p = std::min(1.0, 2.0 * std::min(g.p, g.q));
  return out;
}

double band_p(double theta, double theta_ref, double b0, double se, std::int64_t units) {
  if (units < 0 || (units > 0 && units < kMinUnits)) throw VvError("band test: fewer independent units than U_min");
  const double d = std::fabs(theta - theta_ref);
  if (d <= b0) return 1.0;
  const double x = (d - b0) / se;
  // F_t of EQ-11-047 can exceed 1 by a few ulp for large x (df >= 50): p is kept at 0 or above.
  if (units > 0) return std::max(0.0, 2.0 * (1.0 - num::t_cdf(x, units - 1)));
  return std::erfc(x / std::sqrt(2.0));
}

MeanSe standard_error(std::span<const double> theta, std::int64_t u_min) {
  const std::int64_t u = static_cast<std::int64_t>(theta.size());
  if (u < u_min || u < 2) throw VvError("standard error: fewer independent units than U_min");
  MeanSe out;
  out.units = u;
  double s = 0.0;
  for (const double t : theta) s = s + t;
  out.mean = s / static_cast<double>(u);
  double q = 0.0;
  for (const double t : theta) {
    const double d = t - out.mean;
    q = q + d * d;
  }
  out.se = std::sqrt(q / (static_cast<double>(u) * static_cast<double>(u - 1)));
  return out;
}

BundleResult bundle_decide(std::span<const BundleItem> items, double alpha_f, double alpha_r) {
  std::vector<double> p0;
  std::vector<std::string> ids;
  for (const BundleItem& it : items) {
    p0.push_back(it.p0);
    ids.push_back(it.id);
  }
  const eval::stats::Holm h = eval::stats::holm(p0, ids, alpha_f);
  BundleResult out;
  out.holm = h.adjusted;
  out.rejected = h.reject;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (!h.reject[i]) {
      out.status.push_back(TestStatus::kPass);
    } else {
      if (!items[i].p1) throw VvError("bundle: an element of R_0 has no retry p-value");
      out.status.push_back(*items[i].p1 > alpha_r ? TestStatus::kRerunPass : TestStatus::kFail);
    }
  }
  return out;
}

double expected_rejections_bound(std::int64_t m, double alpha_f) {
  double sum = 0.0;
  double binom = 1.0;  // C(m, j)
  for (std::int64_t j = 1; j <= m; ++j) {
    binom = binom * static_cast<double>(m - j + 1) / static_cast<double>(j);
    sum = sum + binom * std::pow(alpha_f / static_cast<double>(m - j + 1), static_cast<double>(j));
  }
  return sum;
}

std::int64_t n_required(std::int64_t m, double p, double delta, double alpha_f, double power) {
  const double z = z_quantile(1.0 - alpha_f / (2.0 * static_cast<double>(m)));
  const double zb = z_quantile(power);
  const double v = (z + zb) * std::sqrt(p * (1.0 - p)) / delta;
  return static_cast<std::int64_t>(std::ceil(v * v));
}

MinDetect min_detectable(std::int64_t m, std::int64_t n_cell, std::int64_t n_c, double p, double alpha_f,
                         double power) {
  const double nu = static_cast<double>(n_cell);
  const double crit = chi2_upper_quantile(alpha_f / static_cast<double>(m), nu);
  double lo = 0.0;
  double hi = 1000.0;
  for (int it = 0; it < 200; ++it) {
    const double mid = (lo + hi) * 0.5;
    if (ncx2_upper(crit, nu, mid) < power) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  MinDetect out;
  out.lambda = hi;
  out.delta_one = std::sqrt(hi * (p * (1.0 - p)) / static_cast<double>(n_c));
  out.delta_all = std::sqrt(hi * (p * (1.0 - p)) / (nu * static_cast<double>(n_c)));
  return out;
}

double sd_min_detectable(std::int64_t n, bool increase, std::int64_t m, double alpha_f, double power) {
  const double nu = static_cast<double>(n - 1);
  const double half = alpha_f / static_cast<double>(m) / 2.0;
  const double c_hi = chi2_upper_quantile(half, nu);
  const double c_lo = chi2_lower_quantile(half, nu);
  auto pw = [&](double r) { return chi2_upper(c_hi / (r * r), nu) + chi2_lower(c_lo / (r * r), nu); };
  double lo = increase ? 1.0 : 0.5;
  double hi = increase ? 2.0 : 1.0;
  for (int it = 0; it < 200; ++it) {
    const double mid = (lo + hi) * 0.5;
    const bool below = pw(mid) < power;
    if (increase == below) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  return increase ? hi - 1.0 : 1.0 - lo;
}

namespace {

double jt_stat(std::span<const double> v, std::span<const std::size_t> offset) {
  double j = 0.0;
  const std::size_t k = offset.size() - 1;
  for (std::size_t g = 0; g < k; ++g) {
    for (std::size_t h = g + 1; h < k; ++h) {
      for (std::size_t a = offset[g]; a < offset[g + 1]; ++a) {
        for (std::size_t b = offset[h]; b < offset[h + 1]; ++b) {
          j = j + (v[a] < v[b] ? 1.0 : (v[a] == v[b] ? 0.5 : 0.0));
        }
      }
    }
  }
  return j;
}

}  // namespace

Jt jonckheere(std::span<const std::vector<double>> levels) {
  std::vector<double> v;
  std::vector<std::size_t> offset{0};
  std::int64_t s_n2 = 0;
  std::int64_t s_a = 0;   // sum n_i (n_i - 1)(2 n_i + 5)
  std::int64_t s_b = 0;   // sum n_i (n_i - 1)(n_i - 2)
  std::int64_t s_c = 0;   // sum n_i (n_i - 1)
  for (const std::vector<double>& l : levels) {
    v.insert(v.end(), l.begin(), l.end());
    offset.push_back(v.size());
    const std::int64_t n = static_cast<std::int64_t>(l.size());
    s_n2 += n * n;
    s_a += n * (n - 1) * (2 * n + 5);
    s_b += n * (n - 1) * (n - 2);
    s_c += n * (n - 1);
  }
  Jt out;
  out.j = jt_stat(v, offset);
  const std::int64_t n = static_cast<std::int64_t>(v.size());
  std::vector<double> sorted = v;
  std::sort(sorted.begin(), sorted.end());
  std::int64_t g_a = 0;
  std::int64_t g_b = 0;
  std::int64_t g_c = 0;
  for (std::size_t i = 0; i < sorted.size();) {
    std::size_t k = i;
    while (k < sorted.size() && sorted[k] == sorted[i]) ++k;
    const std::int64_t g = static_cast<std::int64_t>(k - i);
    g_a += g * (g - 1) * (2 * g + 5);
    g_b += g * (g - 1) * (g - 2);
    g_c += g * (g - 1);
    i = k;
  }
  const double nd = static_cast<double>(n);
  out.mean = static_cast<double>(n * n - s_n2) / 4.0;
  const std::int64_t a = n * (n - 1) * (2 * n + 5) - s_a - g_a;
  double var = static_cast<double>(a) / 72.0;
  if (n >= 3) var = var + static_cast<double>(s_b * g_b) / (36.0 * nd * (nd - 1.0) * (nd - 2.0));
  if (n >= 2) var = var + static_cast<double>(s_c * g_c) / (8.0 * nd * (nd - 1.0));
  out.var = var;
  if (!(var > 0.0)) return out;  // all values equal: p = 1
  out.z = (out.j - out.mean) / std::sqrt(var);
  out.p = norm_upper(out.z);
  return out;
}

PermP jt_permutation_p(std::span<const std::vector<double>> levels, std::uint64_t w, std::uint64_t entity,
                       std::int64_t b_count, std::uint64_t master) {
  std::vector<double> base;
  std::vector<std::size_t> offset{0};
  for (const std::vector<double>& l : levels) {
    base.insert(base.end(), l.begin(), l.end());
    offset.push_back(base.size());
  }
  const double j0 = jt_stat(base, offset);
  const std::int64_t n = static_cast<std::int64_t>(base.size());
  PermP out;
  std::vector<double> a(base.size());
  for (std::int64_t b = 0; b < b_count; ++b) {
    rng::Stream st(rng::derive_key(master, w, rng::Purpose::Test, entity, 1'000'000u + static_cast<std::uint64_t>(b)));
    a = base;
    for (std::int64_t i = n - 1; i >= 1; --i) {
      const std::int64_t u = st.uniform_int(0, i);
      std::swap(a[static_cast<std::size_t>(i)], a[static_cast<std::size_t>(u)]);
    }
    if (jt_stat(a, offset) >= j0) ++out.count;
  }
  out.p = static_cast<double>(1 + out.count) / static_cast<double>(b_count + 1);
  return out;
}

Equivalence paired_tost(std::span<const double> d, double margin_v, double alpha_t, std::int64_t u_min) {
  const std::int64_t n = static_cast<std::int64_t>(d.size());
  if (n < u_min || n < 2) throw VvError("paired equivalence: fewer runs than U_min");
  const MeanSd ms = mean_sd(d);
  Equivalence out;
  out.d = ms.mean;
  out.sd = ms.sd;
  out.se = ms.sd / std::sqrt(static_cast<double>(n));
  out.df = n - 1;
  if (out.se == 0.0) {
    out.equivalent = std::fabs(out.d) < margin_v;
    out.lo = out.hi = out.lo95 = out.hi95 = out.d;
    return out;
  }
  out.t = t_quantile(1.0 - alpha_t, n - 1);
  const double t2 = t_quantile(0.975, n - 1);
  out.lo = out.d - out.t * out.se;
  out.hi = out.d + out.t * out.se;
  out.lo95 = out.d - t2 * out.se;
  out.hi95 = out.d + t2 * out.se;
  out.equivalent = out.lo > -margin_v && out.hi < margin_v;
  return out;
}

double equiv_margin(double s_p, double delta_floor, double kappa) noexcept { return std::max(kappa * s_p, delta_floor); }

bool claim_false_deletion(std::span<const std::int64_t> x, std::int64_t n_c, double f_fd, double conf) {
  return std::all_of(x.begin(), x.end(),
                     [&](std::int64_t xc) { return eval::stats::cp_upper(xc, n_c, 1.0 - conf) <= f_fd; });
}

std::int64_t claim_max_pass_count(std::int64_t n_c, double f_fd, double conf) {
  std::int64_t best = -1;
  for (std::int64_t x = 0; x <= n_c; ++x) {
    if (eval::stats::cp_upper(x, n_c, 1.0 - conf) > f_fd) break;  // U_a(x, n) grows with x
    best = x;
  }
  return best;
}

bool claim_latency(std::span<const double> median, std::span<const double> k_ref, double c_l) {
  if (median.size() != k_ref.size()) throw VvError("latency claim: cell lists differ");
  for (std::size_t i = 0; i < median.size(); ++i) {
    if (!(median[i] <= c_l * k_ref[i])) return false;
  }
  return true;
}

SignTest sign_test_max_exceed(std::int64_t n, double level) {
  SignTest out;
  for (std::int64_t c = 0; c <= n; ++c) {
    const double cdf = binom_lower_tail(c, n, 0.5);
    if (!(cdf < level)) break;
    out.max_count = c;
    out.level = cdf;
  }
  return out;
}

namespace {
std::vector<double> mid_ranks(std::span<const double> v) {
  std::vector<std::size_t> idx(v.size());
  std::iota(idx.begin(), idx.end(), std::size_t{0});
  std::stable_sort(idx.begin(), idx.end(), [&](std::size_t l, std::size_t r) { return v[l] < v[r]; });
  std::vector<double> rank(v.size());
  for (std::size_t i = 0; i < idx.size();) {
    std::size_t k = i;
    while (k < idx.size() && v[idx[k]] == v[idx[i]]) ++k;
    const double r = (static_cast<double>(i + 1) + static_cast<double>(k)) / 2.0;  // mean of ranks i+1 .. k
    for (std::size_t q = i; q < k; ++q) rank[idx[q]] = r;
    i = k;
  }
  return rank;
}
}  // namespace

std::optional<double> spearman(std::span<const double> x, std::span<const double> y) {
  if (x.size() != y.size() || x.size() < 2) return std::nullopt;
  const std::vector<double> rx = mid_ranks(x);
  const std::vector<double> ry = mid_ranks(y);
  const MeanSd mx = mean_sd(rx);
  const MeanSd my = mean_sd(ry);
  double sab = 0.0;
  double saa = 0.0;
  double sbb = 0.0;
  for (std::size_t i = 0; i < rx.size(); ++i) {
    const double a = rx[i] - mx.mean;
    const double b = ry[i] - my.mean;
    sab = sab + a * b;
    saa = saa + a * a;
    sbb = sbb + b * b;
  }
  if (saa == 0.0 || sbb == 0.0) return std::nullopt;
  return sab / std::sqrt(saa * sbb);
}

double one_sided_t_p(std::span<const double> y) {
  const std::int64_t r = static_cast<std::int64_t>(y.size());
  if (r < 2) throw VvError("one-sided t: fewer than two runs");
  const MeanSd ms = mean_sd(y);
  if (ms.sd == 0.0) return ms.mean > 0.0 ? 0.0 : 1.0;
  const double x = ms.mean / (ms.sd / std::sqrt(static_cast<double>(r)));
  return std::max(0.0, 1.0 - num::t_cdf(x, r - 1));  // F_t can exceed 1 by a few ulp (see band_p)
}

TwoStage two_stage(double f_true, std::int64_t r1, std::int64_t r2, double a_s, double f_max) {
  auto pass_max = [&](std::int64_t n) {
    std::int64_t best = -1;
    for (std::int64_t x = 0; x <= n; ++x) {
      if (eval::stats::cp_upper(x, n, a_s) > f_max) break;
      best = x;
    }
    return best;
  };
  auto fail_min = [&](std::int64_t n) {
    for (std::int64_t x = 0; x <= n; ++x) {
      if (eval::stats::cp_lower(x, n, a_s) > f_max) return x;
    }
    return n + 1;
  };
  TwoStage out;
  out.pass1 = pass_max(r1);
  out.fail1 = fail_min(r1);
  out.pass2 = pass_max(r2);
  out.fail2 = fail_min(r2);
  const std::int64_t m = r2 - r1;
  double pf1 = 0.0;
  double pp2 = 0.0;
  double pf2 = 0.0;
  double npass2 = 0.0;
  for (std::int64_t x1 = 0; x1 <= r1; ++x1) {
    const double w = binom_pmf(x1, r1, f_true);
    if (x1 <= out.pass1) {
      out.p_pass_stage1 += w;
    } else if (x1 >= out.fail1) {
      pf1 += w;
    } else {
      out.p_extend += w;
      pp2 += w * binom_lower_tail(out.pass2 - x1, m, f_true);
      pf2 += w * binom_upper_tail(out.fail2 - x1, m, f_true);
      npass2 += w * binom_upper_tail(out.pass2 - x1 + 1, m, f_true);
    }
  }
  out.p_pass_stage2 = pp2;
  out.p_pass = out.p_pass_stage1 + pp2;
  out.p_fail = pf1 + pf2;
  out.p_undecided = out.p_extend - pp2 - pf2;
  out.expected_runs = static_cast<double>(r1) + static_cast<double>(m) * out.p_extend;
  out.p_not_pass = pf1 + npass2;
  return out;
}

}  // namespace sim::test::vvstat
