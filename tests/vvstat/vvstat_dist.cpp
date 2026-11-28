// SPDX-License-Identifier: MIT
// tests/vvstat/vvstat_dist.cpp. INF-VVSTAT-v1 numerical methods (CH14 14.7.3 card): binomial tails, incomplete gamma
// and chi-square tails and quantiles, noncentral chi-square, normal, Kolmogorov-Smirnov.
#include <algorithm>
#include <cmath>
#include <limits>

#include "vvstat/vvstat.hpp"

namespace sim::test::vvstat {

namespace {

// ln Gamma(n + 1) - (n + 1/2) ln n + n - ln sqrt(2 pi) for integer n >= 1 (Stirling error).
double stirlerr(double n) {
  constexpr double kS0 = 1.0 / 12.0;
  constexpr double kS1 = 1.0 / 360.0;
  constexpr double kS2 = 1.0 / 1260.0;
  constexpr double kS3 = 1.0 / 1680.0;
  constexpr double kS4 = 1.0 / 1188.0;
  if (n <= 15.0) return std::lgamma(n + 1.0) - (n + 0.5) * std::log(n) + n - 0.91893853320467274178;
  const double nn = n * n;
  if (n > 500.0) return (kS0 - kS1 / nn) / n;
  if (n > 80.0) return (kS0 - (kS1 - kS2 / nn) / nn) / n;
  if (n > 35.0) return (kS0 - (kS1 - (kS2 - kS3 / nn) / nn) / nn) / n;
  return (kS0 - (kS1 - (kS2 - (kS3 - kS4 / nn) / nn) / nn) / nn) / n;
}

// Deviance term x ln(x / m) + m - x, by its series when x is close to m (no cancellation).
double bd0(double x, double m) {
  if (std::fabs(x - m) < 0.1 * (x + m)) {
    double v = (x - m) / (x + m);
    double s = (x - m) * v;
    double ej = 2.0 * x * v;
    v = v * v;
    for (int j = 1; j < 1000; ++j) {
      ej = ej * v;
      const double s1 = s + ej / static_cast<double>(2 * j + 1);
      if (s1 == s) return s1;
      s = s1;
    }
    return s;
  }
  return x * std::log(x / m) + m - x;
}

// l_x = ln Pr[Bin(n, p) = x] in Loader's saddle-point form, as R's dbinom (INF-VVSTAT-v1); with n = 1e8 lgamma
// differences would lose 2.7e-7 (MSVC CRT), a quarter of the TV tolerance.
double log_term(std::int64_t x, std::int64_t n, double p) {
  const double nd = static_cast<double>(n);
  const double xd = static_cast<double>(x);
  if (x == 0) return nd * std::log1p(-p);
  if (x == n) return nd * std::log(p);
  const double q = 1.0 - p;
  const double lc = stirlerr(nd) - stirlerr(xd) - stirlerr(nd - xd) - bd0(xd, nd * p) - bd0(nd - xd, nd * q);
  return lc + 0.5 * std::log(nd / (6.28318530717958647692 * xd * (nd - xd)));
}

// A sum of binomial terms held as s * exp(ref).
struct LogSum {
  double ref = 0.0;  // follows the largest term so far
  double s = 1.0;
};

// INF-VVSTAT-v1: the terms i = from, from + 1 (up) or from - 1 (down), ..., to, summed outward from the anchor
// term at from; stops at the first term past the mode below 1e-17 of the sum.
LogSum outward_sum(std::int64_t from, std::int64_t to, std::int64_t n, double p, bool up) {
  const double c = std::log(p) - std::log1p(-p);
  const double mode = (static_cast<double>(n) + 1.0) * p;
  double l = log_term(from, n, p);
  LogSum out{l, 1.0};
  std::int64_t i = from;
  while (i != to) {
    if (up) {
      l = l + ((std::log(static_cast<double>(n - i)) - std::log(static_cast<double>(i + 1))) + c);
      ++i;
    } else {
      l = l - ((std::log(static_cast<double>(n - i + 1)) - std::log(static_cast<double>(i))) + c);
      --i;
    }
    double t = 1.0;
    if (l > out.ref) {
      out.s = out.s * std::exp(out.ref - l) + 1.0;
      out.ref = l;
    } else {
      t = std::exp(l - out.ref);
      out.s = out.s + t;
    }
    const bool past_mode = up ? (static_cast<double>(i) > mode) : (static_cast<double>(i) < mode);
    if (past_mode && t < 1e-17 * out.s) break;
  }
  return out;
}

// Lower tail i = 0 .. x or upper tail i = x .. n (0 < x < n). A tail without the mode i0 inside is summed from x away
// from the mode; a tail with the mode inside is summed from i0 to both of its ends (see binom_lower_tail).
double anchored_tail(std::int64_t x, std::int64_t n, double p, bool upper) {
  const double mode = std::floor((static_cast<double>(n) + 1.0) * p);
  const std::int64_t i0 = std::clamp(static_cast<std::int64_t>(mode), std::int64_t{0}, n);
  const bool through_mode = upper ? x < i0 : x > i0;
  if (!through_mode) {
    const LogSum t = outward_sum(x, upper ? n : 0, n, p, upper);
    return std::min(1.0, std::exp(t.ref) * t.s);
  }
  const LogSum bulk = outward_sum(i0, upper ? n : 0, n, p, upper);
  const LogSum rest = outward_sum(upper ? i0 - 1 : i0 + 1, x, n, p, !upper);
  const double ref = std::max(bulk.ref, rest.ref);
  return std::min(1.0, std::exp(ref) * (bulk.s * std::exp(bulk.ref - ref) + rest.s * std::exp(rest.ref - ref)));
}

void check_binom(std::int64_t n, double p) {
  if (n < 0 || !(p >= 0.0 && p <= 1.0)) throw VvError("binomial argument outside the domain");
}

}  // namespace

double binom_lower_tail(std::int64_t x, std::int64_t n, double p) {
  check_binom(n, p);
  if (x < 0) return 0.0;
  if (x >= n) return 1.0;
  if (p == 0.0) return 1.0;
  if (p == 1.0) return 0.0;
  return anchored_tail(x, n, p, false);
}

double binom_upper_tail(std::int64_t x, std::int64_t n, double p) {
  check_binom(n, p);
  if (x <= 0) return 1.0;
  if (x > n) return 0.0;
  if (p == 0.0) return 0.0;
  if (p == 1.0) return 1.0;
  return anchored_tail(x, n, p, true);
}

double binom_pmf(std::int64_t x, std::int64_t n, double p) {
  check_binom(n, p);
  if (x < 0 || x > n) return 0.0;
  if (p == 0.0) return x == 0 ? 1.0 : 0.0;
  if (p == 1.0) return x == n ? 1.0 : 0.0;
  return std::exp(log_term(x, n, p));
}

GammaPQ gamma_pq(double a, double y) {
  if (!(a > 0.0) || !(y >= 0.0) || !std::isfinite(y)) throw VvError("incomplete gamma argument outside the domain");
  GammaPQ r;
  if (y == 0.0) return r;
  const double lnpre = -y + a * std::log(y) - std::lgamma(a);
  if (y < a + 1.0) {
    double ap = a;
    double del = 1.0 / a;
    double sum = del;
    for (std::int64_t n = 1; n <= 10'000'000; ++n) {
      ap = ap + 1.0;
      del = del * (y / ap);
      sum = sum + del;
      if (del < sum * 1e-17) break;
    }
    r.p = std::min(1.0, sum * std::exp(lnpre));
    r.q = 1.0 - r.p;
  } else {
    // Modified Lentz, at most 10 000 iterations; at the cap the current approximation is used (card).
    constexpr double kTiny = 1e-300;
    double b = y + 1.0 - a;
    double c = 1.0 / kTiny;
    double d = 1.0 / b;
    double h = d;
    for (int i = 1; i <= 10000; ++i) {
      const double an = -static_cast<double>(i) * (static_cast<double>(i) - a);
      b = b + 2.0;
      d = an * d + b;
      if (std::fabs(d) < kTiny) d = kTiny;
      c = b + an / c;
      if (std::fabs(c) < kTiny) c = kTiny;
      d = 1.0 / d;
      const double del = d * c;
      h = h * del;
      if (std::fabs(del - 1.0) < 1e-16) break;
    }
    r.q = std::min(1.0, std::exp(lnpre) * h);
    r.p = 1.0 - r.q;
  }
  return r;
}

double chi2_lower(double x, double nu) { return gamma_pq(nu / 2.0, x / 2.0).p; }
double chi2_upper(double x, double nu) { return gamma_pq(nu / 2.0, x / 2.0).q; }

double chi2_1_inverse(double p) {
  if (p >= 1.0) return 0.0;
  double lo = 0.0;
  double hi = 1e4;
  for (int it = 0; it < 200; ++it) {
    const double mid = (lo + hi) * 0.5;
    if (std::erfc(std::sqrt(mid / 2.0)) <= p) {
      hi = mid;
    } else {
      lo = mid;
    }
  }
  return hi;
}

double chi2_upper_quantile(double p, double nu) {
  double lo = 0.0;
  double hi = 1e4 + 20.0 * nu;
  for (int it = 0; it < 200; ++it) {
    const double mid = (lo + hi) * 0.5;
    if (chi2_upper(mid, nu) <= p) {
      hi = mid;
    } else {
      lo = mid;
    }
  }
  return hi;
}

double chi2_lower_quantile(double p, double nu) {
  double lo = 0.0;
  double hi = 1e4 + 20.0 * nu;
  for (int it = 0; it < 200; ++it) {
    const double mid = (lo + hi) * 0.5;
    if (chi2_lower(mid, nu) >= p) {
      hi = mid;
    } else {
      lo = mid;
    }
  }
  return hi;
}

double ncx2_upper(double c, double nu, double lambda) {
  const double h = lambda / 2.0;
  double w = std::exp(-h);
  double sum = 0.0;
  for (std::int64_t j = 0; j <= 10'000'000; ++j) {
    const double term = w * chi2_upper(c, nu + 2.0 * static_cast<double>(j));  // Q(nu/2 + j, c/2)
    sum = sum + term;
    if (static_cast<double>(j) > h && (term < 1e-17 * sum || sum == 0.0)) break;
    w = w * h / static_cast<double>(j + 1);
  }
  return std::min(1.0, sum);
}

double phi(double z) { return 0.5 * std::erfc(-z / std::sqrt(2.0)); }
double norm_upper(double z) { return 0.5 * std::erfc(z / std::sqrt(2.0)); }
double norm_p2(double z) { return std::erfc(std::fabs(z) / std::sqrt(2.0)); }

// z_q: the smallest z with Phi(z) >= q, 200 bisections on [-40, 40] (card).
double z_quantile(double q) {
  double lo = -40.0;
  double hi = 40.0;
  for (int it = 0; it < 200; ++it) {
    const double mid = (lo + hi) * 0.5;
    if (phi(mid) < q) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  return hi;
}

double ks_pvalue(double x) {
  if (x < 0.2) return 1.0;
  double sum = 0.0;
  for (std::int64_t j = 1; j <= 100000; ++j) {
    const double jd = static_cast<double>(j);
    const double term = ((j % 2 == 1) ? 2.0 : -2.0) * std::exp(-2.0 * jd * jd * x * x);
    sum = sum + term;
    if (std::fabs(term) < 1e-17 * std::fabs(sum)) break;
  }
  return std::clamp(sum, 0.0, 1.0);
}

double bonferroni(std::span<const double> p) {
  if (p.empty()) return 1.0;
  const double m = *std::min_element(p.begin(), p.end());
  return std::min(1.0, m * static_cast<double>(p.size()));
}

}  // namespace sim::test::vvstat
