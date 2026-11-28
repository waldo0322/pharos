// SPDX-License-Identifier: MIT
// Which binomial tail rule reproduces TV-VV-007 and TV-VV-008. The published values are SciPy 1.13.1's
// binom.cdf / binom.sf (vv_stats.py binom_p2), i.e. the exact tails: they agree with a 50-digit outward sum to
// 2e-12. The CH11 11.10.3 recurrence named by the INF-VVSTAT-v1 card, summed from j = 0 with the mirrored upper tail
// F_Bin(n - x; n, 1 - p0), misses them; the anchored rule meets them.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/num/stat_bounds.hpp"
#include "vvstat/vvstat.hpp"

namespace vv = sim::test::vvstat;

namespace {

double rel_err(double got, double want) { return std::fabs(got - want) / std::fabs(want); }

// EQ-14-009 with the card's rule as written: CH11 11.10.3 log-domain sum (num::binom_cdf, j ascending from 0) for
// the lower tail, and the upper tail computed directly as F_Bin(n - x; n, 1 - p0).
double literal_p2(std::int64_t x, std::int64_t n, double p0) {
  const double lo = sim::num::binom_cdf(x, n, p0);
  const double hi = x > 0 ? sim::num::binom_cdf(n - x, n, 1.0 - p0) : 1.0;
  return std::min(1.0, 2.0 * std::min(lo, hi));
}

// Exact tails of small cases by direct summation of exact terms (long double, binomial coefficients by products).
long double small_lower(int x, int n, long double p) {
  long double s = 0.0L;
  for (int k = 0; k <= x; ++k) {
    long double c = 1.0L;
    for (int i = 1; i <= k; ++i) c = c * static_cast<long double>(n - k + i) / static_cast<long double>(i);
    s += c * std::pow(p, static_cast<long double>(k)) * std::pow(1.0L - p, static_cast<long double>(n - k));
  }
  return s;
}

}  // namespace

TEST_CASE("The anchored rule reproduces TV-VV-007 and TV-VV-008 (rel 1e-6)", "[vvstat]") {
  struct R {
    std::int64_t x, n;
    double p0, scipy;  // vv_stats.py binom_p2 at full precision
  };
  const R rows[] = {{180610, 200000, 0.909518, 1.9521145285286654e-23},
                    {182000, 200000, 0.909518, 0.4550391323688795},
                    {95, 100000000, 1e-6, 0.6623832880083609},
                    {10180, 10000000, 1e-3, 0.0730961605201238},
                    {199991, 200000, 0.999963, 0.64869488613082},
                    {199990, 200000, 0.999994, 1.1521132049872326e-06}};
  for (const R& r : rows) {
    INFO("x = " << r.x << ", n = " << r.n << ", p0 = " << r.p0);
    const double a = vv::binom_p2(r.x, r.n, r.p0);
    // Measured: at most 1.8e-12 with the saddle-point anchor term (2.7e-7 with the lgamma form at n = 1e8).
    CHECK(rel_err(a, r.scipy) <= 1e-10);
  }
}

TEST_CASE("The CH11 recurrence as written misses TV-VV-007 row 4 and TV-VV-008", "[vvstat]") {
  // Row 4: the mirrored upper tail sums 9 989 821 terms from l_0 = n ln(1 - m), |l_0| = 6.9e7; one rounding of
  // ulp(|l_j|) per step accumulates: rel error 1.2e-2 against the tolerance 1e-6.
  const double row4 = literal_p2(10180, 10000000, 1e-3);
  CHECK(rel_err(row4, 0.0730961605201238) > 1e-3);
  CHECK(rel_err(row4, 0.0730961605201238) < 2e-2);
  // TV-VV-008 exact-transform cells (2e5 terms each): 2.6e-6 and 8.0e-6 relative in p_bin.
  CHECK(rel_err(literal_p2(199991, 200000, 0.999963), 0.64869488613082) > 1e-6);
  CHECK(rel_err(literal_p2(199990, 200000, 0.999994), 1.1521132049872326e-06) > 1e-6);
  // Through EQ-14-008 the failing example's p is off by 7.2e-6 relative.
  const double c4 = vv::chi2_1_inverse(literal_p2(199990, 200000, 0.999994));
  const double x2 = 9.72112431323127e-06 + 5.213000226983189 + 13.606428721917673 + c4 + 0.0;
  const double p = vv::chi2_upper(x2, 5.0);
  CHECK(rel_err(p, 4.720460819296024e-08) > 1e-6);
  // Rows 1 - 3 stay inside 1e-6 with the literal rule (short or well-conditioned sums).
  CHECK(rel_err(literal_p2(182000, 200000, 0.909518), 0.4550391323688795) <= 1e-6);
  CHECK(rel_err(2.0 * sim::num::binom_cdf(95, 100000000, 1e-6), 0.6623832880083609) <= 1e-6);
}

TEST_CASE("Anchored binomial tails against exact small cases and tail identities", "[vvstat][binomial]") {
  for (int n : {1, 2, 7, 20, 41, 60}) {
    for (double p : {0.01, 0.2, 0.5, 0.9, 0.999}) {
      for (int x = 0; x <= n; ++x) {
        const long double lo = small_lower(x, n, static_cast<long double>(p));
        const double got = vv::binom_lower_tail(x, n, p);
        INFO("n = " << n << ", p = " << p << ", x = " << x);
        CHECK(std::fabs(static_cast<long double>(got) - lo) <= 1e-12L * (lo > 1e-300L ? lo : 1.0L) + 1e-300L);
        const double up = vv::binom_upper_tail(x, n, p);
        const long double up_exact = 1.0L - (x > 0 ? small_lower(x - 1, n, static_cast<long double>(p)) : 0.0L);
        // The reference 1 - lower(x - 1) cancels (long double is binary64 here): absolute 1e-14 on top.
        if (up_exact > 1e-6L) CHECK(std::fabs(static_cast<long double>(up) - up_exact) <= 1e-11L * up_exact + 1e-14L);
      }
    }
  }
  CHECK(vv::binom_lower_tail(-1, 10, 0.3) == 0.0);
  CHECK(vv::binom_lower_tail(10, 10, 0.3) == 1.0);
  CHECK(vv::binom_upper_tail(0, 10, 0.3) == 1.0);
  CHECK(vv::binom_upper_tail(11, 10, 0.3) == 0.0);
  CHECK(vv::binom_lower_tail(3, 10, 0.0) == 1.0);
  CHECK(vv::binom_upper_tail(3, 10, 1.0) == 1.0);
  CHECK(vv::binom_pmf(0, 10, 0.0) == 1.0);
  CHECK_THROWS_AS(vv::binom_lower_tail(1, 10, 1.5), vv::VvError);
}

TEST_CASE("Tails that contain the mode are summed from the mode", "[vvstat][binomial]") {
  // From a far anchor the sum ran through the bulk and collected a rounding of ulp(|l_i|) per step: 0.999664561159459,
  // 0.999999964053198 and 0.9999999905092326 before. All three are 1 within 1e-12 (true values 1 - 1e-300 and closer).
  CHECK(std::fabs(vv::binom_lower_tail(99'999'999, 100'000'000, 1e-6) - 1.0) <= 1e-12);
  CHECK(std::fabs(vv::binom_lower_tail(500'000, 10'000'000, 1e-3) - 1.0) <= 1e-12);
  CHECK(std::fabs(vv::binom_upper_tail(1, 200'000, 0.999963) - 1.0) <= 1e-12);
  // Both tails at the same x add to 1 + Pr[X = x] when each is summed directly (one of them through the mode).
  struct C {
    std::int64_t x, n;
    double p;
  };
  for (const C& c : {C{100, 1000, 0.1}, C{90, 1000, 0.1}, C{110, 1000, 0.1}, C{180610, 200000, 0.909518},
                     C{182000, 200000, 0.909518}, C{95, 100000000, 1e-6}, C{10180, 10000000, 1e-3}}) {
    INFO("x = " << c.x << ", n = " << c.n << ", p = " << c.p);
    const double lo = vv::binom_lower_tail(c.x, c.n, c.p);
    const double up = vv::binom_upper_tail(c.x, c.n, c.p);
    CHECK(std::fabs(lo + up - 1.0 - vv::binom_pmf(c.x, c.n, c.p)) <= 1e-12);
  }
}

TEST_CASE("Incomplete gamma: series and continued-fraction branches agree with closed forms", "[vvstat][chi2]") {
  // chi^2_2: Q(x) = exp(-x / 2); chi^2_1: Q(x) = erfc(sqrt(x / 2)).
  for (double x : {0.1, 0.5, 1.9, 2.1, 5.0, 30.0, 300.0}) {
    INFO("x = " << x);
    CHECK(std::fabs(vv::chi2_upper(x, 2.0) - std::exp(-x / 2.0)) <= 1e-14 * std::exp(-x / 2.0) + 1e-300);
    CHECK(std::fabs(vv::chi2_upper(x, 1.0) - std::erfc(std::sqrt(x / 2.0))) <=
          1e-13 * std::erfc(std::sqrt(x / 2.0)) + 1e-300);
  }
  const vv::GammaPQ g = vv::gamma_pq(3.5, 1.0);
  CHECK(std::fabs(g.p + g.q - 1.0) <= 1e-15);
  CHECK(vv::chi2_upper(0.0, 4.0) == 1.0);
  CHECK(std::fabs(vv::chi2_upper_quantile(0.05, 1.0) - 3.8414588206941285) <= 1e-9);
  CHECK(std::fabs(vv::chi2_lower_quantile(0.5, 2.0) - 2.0 * std::log(2.0)) <= 1e-9);
  CHECK(std::fabs(vv::ncx2_upper(3.0, 4.0, 0.0) - vv::chi2_upper(3.0, 4.0)) <= 1e-15);
  CHECK(std::fabs(vv::z_quantile(0.975) - 1.959963984540054) <= 1e-12);
  CHECK(std::fabs(vv::phi(0.0) - 0.5) <= 1e-16);
}
