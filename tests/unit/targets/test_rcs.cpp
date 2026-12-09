// SPDX-License-Identifier: MIT
// MDL-TGT-RCSMEAN-v1, MDL-TGT-RCSFLUCT-v1, MDL-TGT-RCSCORR-v1 (CH05 5.7, 5.8): TV-TGT-028 - TV-TGT-031.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>
#include <vector>

#include "core/num/gammainv.hpp"
#include "targets_test_util.hpp"
#include "world/target/rcs_fluct.hpp"
#include "world/target/rcs_mean.hpp"

using namespace sim::world::target;

namespace {

struct Moments {
  double mean, var;
};
Moments moments(const std::vector<double>& x) {
  double m = 0.0;
  for (double v : x) m += v;
  m /= static_cast<double>(x.size());
  double s = 0.0;
  for (double v : x) s += (v - m) * (v - m);
  return Moments{m, s / static_cast<double>(x.size())};
}

}  // namespace

TEST_CASE("MDL-TGT-RCSMEAN-v1 DECLARED: mean_rcs is the declared value (5.7.1)", "[targets][rcs][TST-TGT-020]") {
  const RcsMeanSpec decl{1.7};
  CHECK(mean_rcs(decl) == 1.7);
  const RcsMeanSpec zero{};
  CHECK(mean_rcs(zero) == 0.0);
}

TEST_CASE("TV-TGT-028 RCS samples, INDEPENDENT keys (REQ-TGT-021, REQ-TGT-022)", "[targets][rcs][TV-TGT-028][TST-TGT-020]") {
  struct Case { RcsFluctVariant v; std::size_t k; double expect[4][3]; };
  const Case cases[] = {
      {RcsFluctVariant::SW1, 1, {{4.88878033414259}, {3.13242686810753}, {2.44568737515586}, {0.0830946839749196}}},
      {RcsFluctVariant::SW3, 1, {{4.03534072317162}, {2.94028259415034}, {2.48056460016389}, {0.393944922687288}}},
      {RcsFluctVariant::SW2, 3,
       {{4.88878033414259, 2.53288398783028, 3.32746568968472}, {3.13242686810753, 3.00934369890401, 4.17709441439183},
        {2.44568737515586, 5.3477687680648, 3.0102047839788}, {0.0830946839749196, 2.34503398697289, 1.50862617110773}}},
      {RcsFluctVariant::SW4, 3,
       {{4.03534072317162, 0.444800394571959, 2.5403088240891}, {2.94028259415034, 2.85956576427006, 3.60259041479354},
        {2.48056460016389, 3.373781761875, 4.30824494547913}, {0.393944922687288, 2.41102792952628, 1.80314749675108}}}};
  for (const Case& c : cases) {
    RcsFluctParams p;
    p.fluct = c.v;
    RcsSampler s(p, 20261023, 0);
    for (std::uint64_t ell = 0; ell < 4; ++ell) {
      double out[3] = {0, 0, 0};
      s.sample_look(5, ell, 0, 0, 2.0, std::span<double>(out, c.k));
      for (std::size_t i = 0; i < c.k; ++i) CHECK(tt::rel_close(out[i], c.expect[ell][i], 1e-12));
      // scan type: one sample shared by all dwells of the look
      if (c.k == 1) {
        double look[3];
        s.sample_look(5, ell, 0, 0, 2.0, look);
        CHECK((look[0] == out[0] && look[1] == out[0] && look[2] == out[0]));
      }
    }
  }
  // REQ-TGT-022: the n-th illumination gets the same sample whatever happened before (no state between calls)
  RcsFluctParams p;
  RcsSampler a(p, 20261023, 0), b(p, 20261023, 0);
  double x[1], y[1];
  for (std::uint64_t ell = 0; ell < 100; ++ell) b.sample_look(5, ell, 0, 0, 2.0, y);
  std::size_t diff = 0;
  for (std::uint64_t ell = 100; ell-- > 0;) {
    a.sample_look(5, ell, 0, 0, 2.0, x);
    b.sample_look(5, ell, 0, 0, 2.0, y);
    if (tt::bits(x[0]) != tt::bits(y[0])) ++diff;
  }
  CHECK(diff == 0);
  // SW0: no fluctuation
  RcsFluctParams p0;
  p0.fluct = RcsFluctVariant::SW0;
  RcsSampler s0(p0, 20261023, 0);
  double z[3];
  s0.sample_look(5, 0, 0, 0, 1.25, z);
  CHECK((z[0] == 1.25 && z[1] == 1.25 && z[2] == 1.25));
}

TEST_CASE("TV-TGT-029 RCS sample statistics and the Blair SW3 distribution", "[targets][rcs][TV-TGT-029]") {
  struct Case { RcsFluctVariant v; double k, mean, var, ks_p, mean_tol; };
  const Case cases[] = {{RcsFluctVariant::SW1, 1.0, 1.00065, 1.00681, 0.725, 0.0112}, {RcsFluctVariant::SW3, 2.0, 1.00037, 0.50246, 0.631, 0.0079}};
  for (const Case& c : cases) {
    RcsFluctParams p;
    p.fluct = c.v;
    RcsSampler s(p, 20261023, 0);
    std::vector<double> x(200000);
    for (std::size_t i = 0; i < x.size(); ++i) {
      double o[1];
      s.sample_look(9, i, 0, 0, 1.0, o);  // key (20261023, 0, 3, 9, i), first sample
      x[i] = o[0];
    }
    const Moments m = moments(x);
    const double k = c.k;
    const double pks = tt::ks_pvalue(x, [k](double v) {
      if (v <= 0.0) return 0.0;
      return k == 1.0 ? 1.0 - std::exp(-v) : 1.0 - (1.0 + 2.0 * v) * std::exp(-2.0 * v);
    });
    std::printf("TV-TGT-029 K=%g: mean %.5f var %.5f KS p %.3f\n", k, m.mean, m.var, pks);
    CHECK(std::fabs(m.mean - 1.0) <= c.mean_tol);
    CHECK(std::fabs(m.var / (1.0 / k) - 1.0) <= 0.03);
    CHECK(pks > 0.01);
    CHECK(std::fabs(m.mean - c.mean) <= 1e-5);  // the generator's values (record)
    CHECK(std::fabs(m.var - c.var) <= 1e-5);
    CHECK(std::fabs(pks - c.ks_p) <= 0.02);     // asymptotic KS here, SciPy's method there
  }
  // EQ-05-052: Blair eq. (2.10) equals the Gamma(2, sigma_bar / 2) CDF; 60 001 points on [0, 6], max diff < 1e-15.
  // TV-TGT-029 names the comparison CDF: the closed form -expm1(-y) - y exp(-y), y = 2 s0 (b), not a general
  // incomplete-gamma series. INF-NUM-v1 N4's series P(m, x) (num::p_lower) (a), whose own error near x = 12 is about
  // 1e-15, is recorded as well (it reaches 1.4e-15 at the upper end of the range).
  double dmax_series = 0.0, dmax_closed = 0.0, at_series = 0.0;
  for (int i = 0; i <= 60000; ++i) {
    const double s0 = 6.0 * static_cast<double>(i) / 60000.0;
    const double y = 2.0 * s0;
    const double blair = 1.0 - (1.0 + 2.0 * s0) * std::exp(-2.0 * s0);
    const sim::num::Scalar g = sim::num::p_lower(2, y);
    REQUIRE(g.ok());
    const double closed = -std::expm1(-y) - y * std::exp(-y);
    if (std::fabs(blair - g.value) > dmax_series) dmax_series = std::fabs(blair - g.value), at_series = s0;
    dmax_closed = std::max(dmax_closed, std::fabs(blair - closed));
  }
  std::printf("TV-TGT-029: Blair (2.10) vs Gamma(2, 1/2) CDF max diff: closed form %.2e, N4 series %.2e (at s0 = %.4f)\n",
              dmax_closed, dmax_series, at_series);
  CHECK(dmax_closed < 1e-15);
  CHECK(dmax_series < 2e-15);
}

TEST_CASE("TV-TGT-030 OU-GRID values", "[targets][rcs][TV-TGT-030]") {
  STATIC_REQUIRE(kOuStepUs == 10000);  // h_c of the TV: the internal constant target_model.rcs.ou_step_us (5.8.3)
  RcsFluctParams p;
  p.fluct = RcsFluctVariant::SW3;  // K = 2, scan type
  p.corr = RcsCorrVariant::OU_GRID;
  p.tau_c_s = 1.0;
  Findings f;
  CHECK(check_rcs_params(p, f));
  CHECK(f.empty());
  const double expect[6] = {1.74051543946415, 1.83187330334668, 2.22002223845272, 1.89430771843006, 2.08805567874448, 2.30053746856517};
  RcsSampler s(p, 20261023, 0);
  for (int n = 0; n < 6; ++n) CHECK(tt::rel_close(s.ou_sigma(5, n, 2.0), expect[n], 1e-12));
  // a look uses the cell of its start t_ls for every dwell (EQ-05-057): t_spawn 1 s, t_ls = 1.0349 s -> n = 3
  double out[3];
  s.sample_look(5, 999, 1000000, 1034900, 2.0, out);
  CHECK((out[0] == s.ou_sigma(5, 3, 2.0) && out[2] == out[0]));
  // a cell before the current one is recomputed from a checkpoint, bit for bit
  const double far = s.ou_sigma(5, 9000, 2.0);
  RcsSampler fresh(p, 20261023, 0);
  CHECK(tt::bits(s.ou_sigma(5, 4100, 2.0)) == tt::bits(fresh.ou_sigma(5, 4100, 2.0)));
  CHECK(tt::bits(s.ou_sigma(5, 9000, 2.0)) == tt::bits(far));
  CHECK(tt::bits(s.ou_sigma(5, 2, 2.0)) == tt::bits(fresh.ou_sigma(5, 2, 2.0)));
}

// Bits of the TV-TGT-030 case (value set C1).
TEST_CASE("TV-TGT-030 OU-GRID bits and the EQ-05-057 cell boundary", "[targets][rcs][TV-TGT-030]") {
  RcsFluctParams p;
  p.fluct = RcsFluctVariant::SW3;
  p.corr = RcsCorrVariant::OU_GRID;
  p.tau_c_s = 1.0;
  const double c1[6] = {0x1.bd926b7aae7bap+0, 0x1.d4f5a6184a1b4p+0, 0x1.1c29b04f46091p+1,
                        0x1.e4f159c337adfp+0, 0x1.0b45689237a13p+1, 0x1.267803035ae20p+1};
  RcsSampler s(p, 20261023, 0);
  for (int n = 0; n < 6; ++n) CHECK(tt::bits(s.ou_sigma(5, n, 2.0)) == tt::bits(c1[n]));
  // floor, not nearest: t_spawn 1 s, look start 1.039999 s is cell 3, 1.040000 s is cell 4
  double o[2];
  s.sample_look(5, 0, 1000000, 1039999, 2.0, o);
  CHECK(tt::bits(o[0]) == tt::bits(c1[3]));
  CHECK(tt::bits(o[1]) == tt::bits(c1[3]));
  s.sample_look(5, 0, 1000000, 1040000, 2.0, o);
  CHECK(tt::bits(o[0]) == tt::bits(c1[4]));
}

TEST_CASE("OU-GRID: a look that starts before the spawn uses cell 0", "[targets][rcs]") {
  // CH06 EQ-06-013: with BLAIR-20HZ a look that starts at 9.96 s evaluates its dwells at ceil(9.96 / 0.05) * 0.05 =
  // 10 s, where a target spawned at 10 s is alive, so the sensor asks for the RCS of a look with t_ls < t_spawn.
  RcsFluctParams p;
  p.fluct = RcsFluctVariant::SW3;
  p.corr = RcsCorrVariant::OU_GRID;
  p.tau_c_s = 1.0;
  RcsSampler s(p, 20261023, 0);
  double out[3] = {0.0, 0.0, 0.0};
  s.sample_look(5, 0, 10000000, 9960000, 2.0, out);
  for (double x : out) CHECK(tt::bits(x) == tt::bits(0x1.bd926b7aae7bap+0));  // sigma_0 of TV-TGT-030
  s.sample_look(5, 0, 10000000, 9999999, 2.0, out);
  CHECK(tt::bits(out[0]) == tt::bits(0x1.bd926b7aae7bap+0));
  s.sample_look(5, 0, 10000000, 10010000, 2.0, out);
  CHECK(tt::bits(out[0]) == tt::bits(0x1.d4f5a6184a1b4p+0));  // sigma_1: the cells after it are unchanged
}

TEST_CASE("OU-GRID: a target with its own target.rcs.tau_c_s (5.8.3)", "[targets][rcs]") {
  RcsFluctParams run;
  run.fluct = RcsFluctVariant::SW3;
  run.corr = RcsCorrVariant::OU_GRID;
  run.tau_c_s = 1.0;
  RcsFluctParams own = run;
  own.tau_c_s = 4.0;
  RcsSampler s(run, 20261023, 0), s_run(run, 20261023, 0), s_own(own, 20261023, 0);
  s.set_target(5, RcsTargetParams{4.0});
  bool differs = false;
  for (int n = 0; n < 6; ++n) {
    CHECK(tt::bits(s.ou_sigma(5, n, 2.0)) == tt::bits(s_own.ou_sigma(5, n, 2.0)));   // the target's own value
    CHECK(tt::bits(s.ou_sigma(6, n, 2.0)) == tt::bits(s_run.ou_sigma(6, n, 2.0)));   // other targets: the run value
    differs = differs || tt::bits(s.ou_sigma(5, n, 2.0)) != tt::bits(s_run.ou_sigma(5, n, 2.0));
  }
  CHECK(differs);
}

TEST_CASE("TV-TGT-031 OU-GRID statistics", "[targets][rcs][TV-TGT-031]") {
  RcsFluctParams p;
  p.fluct = RcsFluctVariant::SW3;
  p.corr = RcsCorrVariant::OU_GRID;
  p.tau_c_s = 1.0;
  RcsSampler s(p, 20261023, 0);
  const int nt = 400, ng = 3000;
  std::vector<std::vector<double>> x(nt, std::vector<double>(ng));
  std::vector<double> all;
  all.reserve(static_cast<std::size_t>(nt) * ng);
  for (int t = 0; t < nt; ++t)
    for (int n = 0; n < ng; ++n) {
      x[static_cast<std::size_t>(t)][static_cast<std::size_t>(n)] = s.ou_sigma(static_cast<sim::world::TargetId>(t), n, 1.0);
      all.push_back(x[static_cast<std::size_t>(t)][static_cast<std::size_t>(n)]);
    }
  const Moments m = moments(all);
  std::printf("TV-TGT-031: mean %.4f var %.4f", m.mean, m.var);
  CHECK(std::fabs(m.mean - 1.0) <= 0.03);
  CHECK(std::fabs(m.var - 0.5) <= 0.03);
  CHECK(std::fabs(m.mean - 1.0151) <= 0.00006);  // the generator's values (record)
  CHECK(std::fabs(m.var - 0.5209) <= 0.00006);
  const int lags[4] = {10, 50, 100, 300};
  const double calc[4] = {0.9070, 0.6106, 0.3761, 0.0621};
  for (int li = 0; li < 4; ++li) {
    const int lag = lags[li];
    // SPEC-GAP: TV-TGT-031 says "the lag correlation of the samples of the per-target grid rows joined together",
    // which could also mean pairs across the joins. The generator v_rng.py pairs (n, n + lag) inside every target
    // and pools the pairs; that reading is used (it reproduces the stated values to 4 digits).
    double sx = 0, sy = 0, cnt = 0;
    for (const auto& row : x)
      for (int n = 0; n + lag < ng; ++n) sx += row[static_cast<std::size_t>(n)], sy += row[static_cast<std::size_t>(n + lag)], cnt += 1;
    const double mx = sx / cnt, my = sy / cnt;
    double sxy = 0, sxx = 0, syy = 0;
    for (const auto& row : x)
      for (int n = 0; n + lag < ng; ++n) {
        const double a = row[static_cast<std::size_t>(n)] - mx, b = row[static_cast<std::size_t>(n + lag)] - my;
        sxy += a * b, sxx += a * a, syy += b * b;
      }
    const double r = sxy / std::sqrt(sxx * syy);
    const double theory = std::exp(-lag * 0.01);
    std::printf(" | lag %d corr %.4f", lag, r);
    CHECK(std::fabs(r - theory) <= 0.03);
    CHECK(std::fabs(r - calc[li]) <= 0.00006);
  }
  std::printf("\n");
}

TEST_CASE("RCS variant combination rules (5.8.2, CFG_COMBINATION)", "[targets][rcs]") {
  {
    RcsFluctParams p;
    p.fluct = RcsFluctVariant::SW4;
    p.corr = RcsCorrVariant::OU_GRID;
    p.tau_c_s = 1.0;
    Findings f;
    CHECK_FALSE(check_rcs_params(p, f));
    CHECK(count_rule(f, kRuleCfgCombination) == 1);
  }
}
