// SPDX-License-Identifier: MIT
// TV-EXE-016 (CH03 3.5.7): moments and Kolmogorov-Smirnov fit of the distribution transforms,
// judged with the fixed thresholds of REQ-EXE-015 and, for information, the Bonferroni p-value of
// CH14 S1 bundle element #1 (35 p-values: 26 moment z, 9 KS).
#include <pharos/rng.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/constants.hpp"
#include "core/rng/key.hpp"

using sim::rng::derive_key;
using sim::rng::Purpose;
using sim::rng::Stream;
namespace k = sim::constants;

namespace {

constexpr std::int64_t kN = 1000000;
constexpr double kZCrit = 3.2905;   // two-sided 99.9 %
constexpr double kKsCrit = 1.9495;  // Kolmogorov 0.999 quantile

Stream row_stream(int d) { return Stream(derive_key(1, 0, Purpose::Test, 100 + static_cast<std::uint64_t>(d), 0)); }

// Neumaier-compensated sum, so the result does not depend on summation details at this size.
double compensated_sum(const std::vector<double>& xs, double shift) {
  double s = 0.0;
  double c = 0.0;
  for (double x0 : xs) {
    const double x = (x0 - shift) * (x0 - shift);
    const double t = s + x;
    c += (std::fabs(s) >= std::fabs(x)) ? (s - t) + x : (x - t) + s;
    s = t;
  }
  return s + c;
}

double plain_sum(const std::vector<double>& xs) {
  double s = 0.0;
  double c = 0.0;
  for (double x : xs) {
    const double t = s + x;
    c += (std::fabs(s) >= std::fabs(x)) ? (s - t) + x : (x - t) + s;
    s = t;
  }
  return s + c;
}

double ks_sqrtn_d(std::vector<double> xs, const std::function<double(double)>& cdf) {
  std::sort(xs.begin(), xs.end());
  const double n = static_cast<double>(xs.size());
  double d = 0.0;
  for (std::size_t i = 0; i < xs.size(); ++i) {
    const double f = cdf(xs[i]);
    const double hi = static_cast<double>(i + 1) / n - f;
    const double lo = f - static_cast<double>(i) / n;
    d = std::max(d, std::max(hi, lo));
  }
  return std::sqrt(n) * d;
}

double normal_two_sided_p(double z) { return std::erfc(std::fabs(z) * k::INV_SQRT2); }

double kolmogorov_survival(double lambda) {  // asymptotic Q_KS(lambda)
  double s = 0.0;
  for (int j = 1; j <= 100; ++j) {
    const double term = std::exp(-2.0 * j * j * lambda * lambda);
    s += (j % 2 == 1) ? term : -term;
    if (term < 1e-300) break;
  }
  return std::clamp(2.0 * s, 0.0, 1.0);
}

struct Sample {
  std::string name;
  std::vector<double> xs;
  double mu, s2, mu4;
  std::function<double(double)> cdf;  // empty: no KS row
  double ref_z_mean, ref_z_var, ref_ks;  // tv_rng.py values (ref_ks < 0: none)
};

std::vector<double> draw(int d, const std::function<double(Stream&)>& f) {
  Stream s = row_stream(d);
  std::vector<double> xs(static_cast<std::size_t>(kN));
  for (double& x : xs) x = f(s);
  return xs;
}

}  // namespace

TEST_CASE("TV-EXE-016 distribution moments and KS fit", "[base][rng][TV-EXE-016]") {
  const double two_pi = k::TWO_PI;
  std::vector<Sample> rows;
  rows.push_back({"1 uniform01", draw(1, [](Stream& s) { return s.uniform01(); }), 0.5, 1.0 / 12, 1.0 / 80,
                  [](double x) { return std::clamp(x, 0.0, 1.0); }, 0.5467535863501357, -0.5626152001646607,
                  0.6687639297427994});
  rows.push_back({"2 uniform(-2,3)", draw(2, [](Stream& s) { return s.uniform(-2.0, 3.0); }), 0.5, 25.0 / 12,
                  625.0 / 80, [](double x) { return std::clamp((x + 2.0) / 5.0, 0.0, 1.0); }, 0.40023194565994796,
                  -1.802803548246429, 0.8880467043870521});
  rows.push_back({"3 uniform_int(-3,5)", draw(3, [](Stream& s) { return static_cast<double>(s.uniform_int(-3, 5)); }),
                  1.0, 80.0 / 12, 236.0 / 3, {}, -0.10379595367837657, -0.8523242813226324, -1.0});
  rows.push_back({"4 normal", draw(4, [](Stream& s) { return s.normal(); }), 0.0, 1.0, 3.0,
                  [](double x) { return 0.5 * std::erfc(-x * k::INV_SQRT2); }, -1.0820794587234475,
                  1.8297293460664483, 0.8053905660342919});
  {
    Stream s = row_stream(5);
    std::vector<double> re(static_cast<std::size_t>(kN));
    std::vector<double> im(static_cast<std::size_t>(kN));
    for (std::size_t i = 0; i < re.size(); ++i) {
      const std::pair<double, double> z = s.complex_normal();
      re[i] = z.first;
      im[i] = z.second;
    }
    const auto cdf_half = [](double x) { return 0.5 * std::erfc(-x); };  // N(0, 1/2)
    rows.push_back({"5 complex_normal re", std::move(re), 0.0, 0.5, 0.75, cdf_half, 0.9946760292586223,
                    -1.0204237652802937, 0.7885511351945484});
    rows.push_back({"5 complex_normal im", std::move(im), 0.0, 0.5, 0.75, cdf_half, -0.29214829405932746,
                    0.579793077052957, 0.7702710454451367});
  }
  rows.push_back({"6 exponential", draw(6, [](Stream& s) { return s.exponential(); }), 1.0, 1.0, 9.0,
                  [](double x) { return x <= 0.0 ? 0.0 : -std::expm1(-x); }, -0.3604125651109902,
                  1.0880429901029287, 0.7244038057102609});
  rows.push_back({"7 gamma(2)", draw(7, [](Stream& s) { return s.gamma(2.0); }), 2.0, 2.0, 24.0,
                  [](double x) { return x <= 0.0 ? 0.0 : 1.0 - std::exp(-x) * (1.0 + x); }, 0.8974541068305126,
                  -0.19506167329792454, 0.8081016631673044});
  rows.push_back({"8 gamma(0.5)", draw(8, [](Stream& s) { return s.gamma(0.5); }), 0.5, 0.5, 15.0 / 4,
                  [](double x) { return x <= 0.0 ? 0.0 : std::erf(std::sqrt(x)); }, -1.6068242844337024,
                  -0.45791632802188387, 1.2271679546176362});
  rows.push_back({"9 bernoulli(0.3)", draw(9, [](Stream& s) { return s.bernoulli(0.3) ? 1.0 : 0.0; }), 0.3, 0.21,
                  0.0777, {}, -0.7899487626542345, -0.7895188118792817, -1.0});
  rows.push_back({"10 phase", draw(10, [](Stream& s) { return s.phase(); }), k::PI, two_pi * two_pi / 12,
                  two_pi * two_pi * two_pi * two_pi / 80,
                  [two_pi](double x) { return std::clamp(x / two_pi, 0.0, 1.0); }, -0.3608495803747018,
                  -1.6259888998397223, 0.6891717741600578});
  rows.push_back({"11 binomial(445,0.01)", draw(11, [](Stream& s) { return static_cast<double>(s.binomial(445, 0.01)); }),
                  4.45, 4.4055, 4.4055 * (1 + 3 * 443 * 0.0099), {}, -0.2286881359719459, 0.9636493956678722, -1.0});
  {
    const double w[] = {0.5, 0.25, 0.25};
    rows.push_back({"12 categorical([0.5,0.25,0.25])",
                    draw(12, [&w](Stream& s) { return static_cast<double>(s.categorical(w, 3)); }), 0.75, 0.6875,
                    0.76953125, {}, 1.1891607430147508, -0.1565253654915014, -1.0});
  }
  REQUIRE(rows.size() == 13);

  const double n = static_cast<double>(kN);
  double max_abs_z = 0.0;
  double ks_min = 1e300;
  double ks_max = 0.0;
  double p_min = 1.0;
  int p_count = 0;
  for (const Sample& r : rows) {
    INFO(r.name);
    const double m = plain_sum(r.xs) / n;
    const double v = compensated_sum(r.xs, m) / (n - 1.0);
    const double z_mean = (m - r.mu) / std::sqrt(r.s2 / n);
    const double z_var = (v - r.s2) / std::sqrt((r.mu4 - r.s2 * r.s2) / n);
    INFO("mean " << m << ", var " << v << ", z_mean " << z_mean << ", z_var " << z_var);
    CHECK(std::fabs(z_mean) <= kZCrit);
    CHECK(std::fabs(z_var) <= kZCrit);
    CHECK(std::fabs(z_mean - r.ref_z_mean) < 1e-6);  // same samples as the generator script
    CHECK(std::fabs(z_var - r.ref_z_var) < 1e-6);
    max_abs_z = std::max({max_abs_z, std::fabs(z_mean), std::fabs(z_var)});
    p_min = std::min({p_min, normal_two_sided_p(z_mean), normal_two_sided_p(z_var)});
    p_count += 2;
    if (r.cdf) {
      const double ks = ks_sqrtn_d(r.xs, r.cdf);
      INFO("sqrt(n) D_n " << ks);
      CHECK(ks <= kKsCrit);
      CHECK(std::fabs(ks - r.ref_ks) < 1e-6);
      ks_min = std::min(ks_min, ks);
      ks_max = std::max(ks_max, ks);
      p_min = std::min(p_min, kolmogorov_survival(ks));
      ++p_count;
    }
  }
  // CH03 3.5.7 record: max |z| 1.83 (row 4 variance), sqrt(n) D_n in 0.669 - 1.227.
  CHECK(std::round(max_abs_z * 100.0) / 100.0 == 1.83);
  CHECK(std::round(ks_min * 1000.0) / 1000.0 == 0.669);
  CHECK(std::round(ks_max * 1000.0) / 1000.0 == 1.227);
  // CH14 S1 bundle #1: Bonferroni over 35 p-values. Above alpha_F = 0.01 the element cannot be
  // rejected in round 0 whatever the other 19 elements give.
  CHECK(p_count == 35);
  const double p_bundle = std::min(1.0, p_min * p_count);
  INFO("bundle #1 p = " << p_bundle);
  CHECK(p_bundle > 0.01);
  WARN("TV-EXE-016: max |z| = " << max_abs_z << ", sqrt(n) D_n in [" << ks_min << ", " << ks_max
                                << "], S1 bundle #1 p = " << p_bundle);
}
