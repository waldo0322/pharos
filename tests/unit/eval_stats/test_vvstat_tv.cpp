// SPDX-License-Identifier: MIT
// INF-VVSTAT-v1 statistics vectors (TST-VV-005). Full-precision reference values come from independent
// Python calculations outside this repository. Rounded values are checked within half a last digit.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/num/stat_bounds.hpp"
#include "eval/stats/decision.hpp"
#include "vvstat/vvstat.hpp"

namespace vv = sim::test::vvstat;

namespace {
bool rel_ok(double got, double want, double rel) { return std::fabs(got - want) <= rel * std::fabs(want); }
bool printed(double got, double shown, double half_unit) { return std::fabs(got - shown) <= half_unit; }
}  // namespace

TEST_CASE("TV-VV-007 EQ-14-009 exact binomial p-values", "[vvstat][TV-VV-007][TST-VV-005]") {
  struct R {
    std::int64_t x, n;
    double p0, want, shown, half;
  };
  const R rows[] = {{180610, 200000, 0.909518, 1.9521145285286654e-23, 1.9521e-23, 0.00005e-23},
                    {182000, 200000, 0.909518, 0.4550391323688795, 0.455039, 5e-7},
                    {95, 100000000, 1e-6, 0.6623832880083609, 0.662383, 5e-7},
                    {10180, 10000000, 1e-3, 0.0730961605201238, 0.0730962, 5e-8}};
  for (const R& r : rows) {
    INFO("x = " << r.x << ", n = " << r.n);
    const double p = vv::binom_p2(r.x, r.n, r.p0);
    CHECK(rel_ok(p, r.want, 1e-6));
    CHECK(printed(p, r.shown, r.half));
  }
}

TEST_CASE("TV-VV-007 EQ-14-010, EQ-14-011, EQ-14-030 and the chi-square(1) transform", "[vvstat][TV-VV-007][TST-VV-005]") {
  const vv::Chi2Test v1 = vv::variance_test(1.0021, 400000, 1.0);
  CHECK(rel_ok(v1.stat, 401680.75979559, 1e-12));
  CHECK(printed(v1.stat, 401680.76, 0.005));
  CHECK(rel_ok(v1.p, 0.06032873950006132, 1e-6));
  const vv::Chi2Test v2 = vv::variance_test(1.0060, 400000, 1.0);
  CHECK(rel_ok(v2.stat, 404813.387964, 1e-12));
  CHECK(rel_ok(v2.p, 8.232565685135552e-08, 1e-6));
  CHECK(printed(v2.p, 8.2326e-8, 0.00005e-8));

  CHECK(vv::band_p(1.0021, 1.0, 0.005, 0.0011, 100) == 1.0);
  CHECK(rel_ok(vv::band_p(1.0071, 1.0, 0.005, 0.0011, 100), 0.05914614777782839, 1e-6));
  CHECK(rel_ok(vv::band_p(1.0120, 1.0, 0.005, 0.0011, 100), 6.163176009578762e-09, 1e-6));
  CHECK(rel_ok(vv::band_p(20.2510, 20.2332, 0.0, 0.0110, 100), 0.10880517701448432, 1e-6));
  CHECK(printed(vv::band_p(20.2510, 20.2332, 0.0, 0.0110, 100), 0.108805, 5e-7));
  CHECK(vv::band_p(1.035, 1.0, 0.05, 0.0102, 200) == 1.0);
  CHECK(rel_ok(vv::band_p(1.087, 1.0, 0.05, 0.0102, 200), 0.0003637370639829281, 1e-6));
  CHECK(rel_ok(vv::band_p(1.0071, 1.0, 0.005, 0.0011, 0), 0.05625036528195439, 1e-6));

  std::vector<std::int64_t> ok{10050, 9921, 10012, 9987, 10102, 9968, 9890, 10035, 10011, 9944,
                               10077, 9958, 10003, 9982, 10061, 9925, 10019, 9970, 10044, 10041};
  const std::vector<double> pi(20, 1.0 / 20.0);
  const vv::Chi2Test m1 = vv::multinomial(ok, pi);
  CHECK(rel_ok(m1.stat, 5.9314, 1e-9));
  CHECK(m1.df == 19);
  CHECK(rel_ok(m1.p, 0.9980860948070848, 1e-6));
  ok.front() = 10450;
  ok.back() = 9641;
  const vv::Chi2Test m2 = vv::multinomial(ok, pi);
  CHECK(rel_ok(m2.stat, 38.6514, 1e-9));
  CHECK(rel_ok(m2.p, 0.004898743542125275, 1e-6));
  CHECK(printed(m2.p, 0.00489874, 5e-9));

  CHECK(vv::chi2_1_inverse(1.0) == 0.0);
  CHECK(rel_ok(vv::chi2_1_inverse(0.5), 0.4549364231195724, 1e-6));
  CHECK(rel_ok(vv::chi2_1_inverse(0.05), 3.8414588206941285, 1e-6));
  CHECK(rel_ok(vv::chi2_1_inverse(1e-6), 23.928126976934827, 1e-6));
}

TEST_CASE("EQ-14-030 merges a category below 5 expected into its smaller neighbour", "[vvstat]") {
  // n = 100, expected (2, 48, 3, 47): 2 joins 48, then 3 joins 47 (smaller of 50 and 47) -> (50, 50), df = 1.
  const std::vector<std::int64_t> oa{3, 45, 4, 48};
  const std::vector<double> pa{0.02, 0.48, 0.03, 0.47};
  const vv::Chi2Test a = vv::multinomial(oa, pa);
  CHECK(a.df == 1);
  CHECK(rel_ok(a.stat, 0.16, 1e-12));                      // (48 - 50)^2 / 50 + (52 - 50)^2 / 50
  CHECK(rel_ok(a.p, 0.6891565167793516, 1e-9));            // erfc(sqrt(0.08))
  // Expected (10, 3, 10, 77): the neighbours of 3 tie at 10, the front one takes it -> (13, 10, 77), df = 2.
  const std::vector<std::int64_t> ob{12, 2, 9, 77};
  const std::vector<double> pb{0.10, 0.03, 0.10, 0.77};
  const vv::Chi2Test b = vv::multinomial(ob, pb);
  CHECK(b.df == 2);
  CHECK(rel_ok(b.stat, 1.0 / 13.0 + 0.1, 1e-12));
  CHECK(rel_ok(b.p, 0.9153383153788032, 1e-9));            // exp(-X^2 / 2)
  // Expected (3, 7): merging would leave one category.
  const std::vector<std::int64_t> oc{4, 6};
  const std::vector<double> pc{0.3, 0.7};
  CHECK_THROWS_AS(vv::multinomial(oc, pc), vv::VvError);
}

TEST_CASE("TV-VV-008 EQ-14-008 multi-cell goodness of fit", "[vvstat][TV-VV-008][TST-VV-005]") {
  const std::vector<vv::BinCell> pass{{181876, 200000, 0.909518}, {168571, 200000, 0.842239},
                                      {153310, 200000, 0.766008}, {199999, 200000, 0.999994},
                                      {199991, 200000, 0.999963}};
  const std::vector<vv::BinCell> fail{{181904, 200000, 0.909518}, {168820, 200000, 0.842239},
                                      {153900, 200000, 0.766008}, {199990, 200000, 0.999994},
                                      {199993, 200000, 0.999963}};
  const double cpass[] = {0.046282272856660575, 0.5711582074345355, 0.3277889083627133, 0.0, 0.2075495153127646};
  const double cfail[] = {9.72112431323127e-06, 5.213000226983189, 13.606428721917673, 23.655580614697186, 0.0};
  const vv::MultiCell a = vv::multicell(pass);
  const vv::MultiCell b = vv::multicell(fail);
  for (std::size_t i = 0; i < 5; ++i) {
    INFO("cell " << i + 1);
    if (cpass[i] == 0.0) {
      CHECK(a.contrib[i] == 0.0);
    } else {
      CHECK(rel_ok(a.contrib[i], cpass[i], 1e-6));
    }
    if (cfail[i] == 0.0) {
      CHECK(b.contrib[i] == 0.0);
    } else {
      CHECK(rel_ok(b.contrib[i], cfail[i], 1e-6));
    }
    CHECK(a.exact[i] == (i >= 3));  // n p (1 - p) = 1.2 and 7.4 < 25: exact transform
  }
  CHECK(a.df == 5);
  CHECK(rel_ok(a.x2, 1.152778903966674, 1e-6));
  CHECK(rel_ok(a.p, 0.9493265692080056, 1e-6));
  CHECK(printed(a.p, 0.949327, 5e-7));
  CHECK(rel_ok(b.x2, 42.475019284722364, 1e-6));
  CHECK(rel_ok(b.p, 4.720460819296024e-08, 1e-6));
  CHECK(printed(b.p, 4.7205e-8, 0.00005e-8));
  // A cell with expected probability 1 and a different count gives p = 0 at once.
  const std::vector<vv::BinCell> sure{{9, 10, 1.0}};
  CHECK(vv::multicell(sure).p == 0.0);
}

TEST_CASE("Deterministic binomial cells contribute no degrees of freedom", "[vvstat][TST-VV-005]") {
  SECTION("two random cells and two deterministic cells") {
    const vv::BinCell cells[] = {{0, 10, 0.0}, {55, 100, 0.5}, {10, 10, 1.0}, {45, 100, 0.5}};
    const auto result = vv::multicell(cells);
    CHECK(result.df == 2);
    CHECK(result.x2 == 2.0);
    CHECK(rel_ok(result.p, std::exp(-1.0), 1e-12));  // chi-square with two degrees of freedom
  }
  SECTION("only matching deterministic cells") {
    const vv::BinCell cells[] = {{0, 10, 0.0}, {10, 10, 1.0}};
    const auto result = vv::multicell(cells);
    CHECK(result.df == 0);
    CHECK(result.p == 1.0);
  }
  SECTION("an impossible count before a random cell") {
    const vv::BinCell cells[] = {{1, 10, 0.0}, {50, 100, 0.5}};
    const auto result = vv::multicell(cells);
    CHECK(result.df == 1);
    CHECK(result.p == 0.0);
  }
}

TEST_CASE("TV-VV-009 bundle decision and Holm thresholds", "[vvstat][TV-VV-009][TST-VV-005]") {
  const std::vector<vv::BundleItem> items{
      {"T1", 0.0004, 0.0002}, {"T2", 0.0019, 0.41}, {"T3", 0.0122, std::nullopt},
      {"T4", 0.23, std::nullopt}, {"T5", 0.0011, 0.0087}, {"T6", 0.65, std::nullopt}};
  const vv::BundleResult r = vv::bundle_decide(items);
  const double holm[] = {0.0024, 0.0076, 0.0366, 0.46, 0.0055, 0.65};
  const bool rej[] = {true, true, false, false, true, false};
  const vv::TestStatus st[] = {vv::TestStatus::kFail, vv::TestStatus::kRerunPass, vv::TestStatus::kPass,
                               vv::TestStatus::kPass, vv::TestStatus::kFail, vv::TestStatus::kPass};
  for (std::size_t i = 0; i < 6; ++i) {
    INFO(items[i].id);
    CHECK(std::fabs(r.holm[i] - holm[i]) <= 1e-15);  // binary64 products of the decimal p
    CHECK(r.rejected[i] == rej[i]);
    CHECK(r.status[i] == st[i]);
  }
  const double thr[] = {5.0000e-4, 5.2632e-4, 5.5556e-4, 5.8824e-4, 6.2500e-4};
  for (int k = 1; k <= 5; ++k) CHECK(printed(vv::kAlphaFamily / (20 - k + 1), thr[k - 1], 0.00005e-4));
  const double e = vv::expected_rejections_bound(20);
  CHECK(printed(e, 0.0100528, 5e-8));
  CHECK(printed(vv::kAlphaRetry * e, 1.0053e-4, 0.00005e-4));
  CHECK(printed(1.0 - std::pow(1.0 - vv::kAlphaFamily / 20.0, 20.0), 0.0099526, 5e-8));
  std::vector<vv::BundleItem> missing{{"T1", 0.0001, std::nullopt}};
  CHECK_THROWS_AS(vv::bundle_decide(missing), vv::VvError);
}

TEST_CASE("TV-VV-010 sample sizes and minimum detectable deviations", "[vvstat][TV-VV-010][TST-VV-005]") {
  struct N {
    std::int64_t m;
    double p, delta;
    std::int64_t n;
  };
  const N rows[] = {{20, 0.5, 0.005, 226796},     {20, 0.9, 0.005, 81647},       {20, 0.99, 0.002, 56132},
                    {20, 1e-3, 5e-5, 9062760},    {20, 1e-4, 5e-6, 90709237},   {40, 0.5, 0.005, 244413},
                    {60, 0.5, 0.005, 254660}};
  for (const N& r : rows) {
    INFO("m = " << r.m << ", p = " << r.p);
    CHECK(vv::n_required(r.m, r.p, r.delta) == r.n);
  }
  CHECK(printed(vv::z_quantile(1.0 - 0.01 / 40.0) + vv::z_quantile(0.9), 4.7623, 0.00005));
  const vv::MinDetect a = vv::min_detectable(20, 25, 200000, 0.5);
  CHECK(rel_ok(a.lambda, 49.441521845145736, 1e-4));
  CHECK(rel_ok(a.delta_one, 0.007861418593767423, 1e-4));
  CHECK(rel_ok(a.delta_all, 0.0015722837187534847, 1e-4));
  CHECK(printed(a.lambda, 49.4415, 0.00005));
  const vv::MinDetect b = vv::min_detectable(20, 35, 100000, 0.5);
  CHECK(rel_ok(b.lambda, 55.42338664379515, 1e-4));
  CHECK(rel_ok(b.delta_one, 0.011771086042056097, 1e-4));
  CHECK(rel_ok(vv::sd_min_detectable(20000, true), 0.024009, 1e-4));
  CHECK(rel_ok(vv::sd_min_detectable(400000, true), 0.005334, 1e-4));
  CHECK(rel_ok(vv::sd_min_detectable(20000, false), 0.023617, 1e-4));
  CHECK(rel_ok(vv::sd_min_detectable(400000, false), 0.005315, 1e-4));
}

TEST_CASE("TV-VV-011 Jonckheere-Terpstra statistic and permutation p-values", "[vvstat][TV-VV-011][TST-VV-005]") {
  const std::vector<std::vector<double>> c1{{12.1, 11.4, 13.0, 12.7, 11.9}, {13.5, 12.9, 14.2, 13.1, 13.8},
                                            {15.0, 14.1, 14.4, 16.2, 15.5}, {15.9, 17.3, 16.6, 15.5, 18.0}};
  const std::vector<std::vector<double>> c2{{1, 2, 2, 3}, {2, 3, 3, 4}, {3, 4, 5, 5}};
  const vv::Jt j1 = vv::jonckheere(c1);
  CHECK(j1.j == 145.5);
  CHECK(j1.mean == 75.0);
  CHECK(rel_ok(j1.var, 220.6359649122807, 1e-6));
  CHECK(rel_ok(j1.z, 4.746253865198033, 1e-6));
  CHECK(rel_ok(j1.p, 1.036093040512029e-06, 1e-6));
  const vv::Jt j2 = vv::jonckheere(c2);
  CHECK(j2.j == 42.0);
  CHECK(j2.mean == 24.0);
  CHECK(rel_ok(j2.var, 43.87878787878788, 1e-6));
  CHECK(rel_ok(j2.z, 2.7173475855238847, 1e-6));
  CHECK(rel_ok(j2.p, 0.003290372851100908, 1e-6));
  // Key (M_V, 0, 99, 14005, 10^6 + b), b = 0 .. 199 999 (TST-VV-005: a = 14, n = 5).
  const vv::PermP q1 = vv::jt_permutation_p(c1, 0, 14005);
  CHECK(q1.count == 0);
  CHECK(rel_ok(q1.p, 4.9999750001249995e-06, 1e-12));
  const vv::PermP q2 = vv::jt_permutation_p(c2, 0, 14005);
  CHECK(q2.count == 616);
  CHECK(rel_ok(q2.p, 0.0030849845750771246, 1e-12));
  const std::vector<std::vector<double>> flat{{1.0, 1.0}, {1.0, 1.0}};
  CHECK(vv::jonckheere(flat).p == 1.0);  // Var = 0
}

TEST_CASE("TV-VV-014 claim thresholds and power (EQ-14-024)", "[vvstat][TV-VV-014]") {
  CHECK(vv::claim_max_pass_count(3000) == 20);
  CHECK(rel_ok(sim::eval::stats::cp_upper(20, 3000, 0.05), 0.009672700568887513, 1e-6));
  const double rates[] = {0.001, 0.003, 0.005, 0.007, 0.01, 0.0125};
  const double cell[] = {0.9999999999888024, 0.999570848268457,   0.9175527795287115,
                         0.4706696442263031, 0.03461489740314794, 0.0012386439973505316};
  for (int i = 0; i < 6; ++i) CHECK(rel_ok(vv::binom_lower_tail(20, 3000, rates[i]), cell[i], 1e-6));
  const double all16[] = {0.9999999998208384, 0.9931556286410832, 0.25240437739562105};
  const double all64[] = {0.9999999992833537, 0.972902306764834, 0.00405870540692379};
  for (int i = 0; i < 3; ++i) {
    const double c = vv::binom_lower_tail(20, 3000, rates[i]);
    CHECK(rel_ok(std::pow(c, 16.0), all16[i], 1e-6));
    CHECK(rel_ok(std::pow(c, 64.0), all64[i], 1e-6));
  }
  const vv::SignTest s = vv::sign_test_max_exceed(500);
  CHECK(s.max_count == 231);
  CHECK(rel_ok(s.level, 0.048945014013812176, 1e-6));
  const std::vector<std::int64_t> x_ok{20, 3, 0};
  const std::vector<std::int64_t> x_bad{20, 21};
  CHECK(vv::claim_false_deletion(x_ok, 3000));
  CHECK_FALSE(vv::claim_false_deletion(x_bad, 3000));
  const std::vector<double> med{5, 8};
  const std::vector<double> kr{3, 4};
  CHECK(vv::claim_latency(med, kr));
  const std::vector<double> med2{7, 8};
  CHECK_FALSE(vv::claim_latency(med2, kr));
}

TEST_CASE("TV-VV-016 two-stage rule part and the S1 bundle #20 examples (14.6.6)", "[vvstat][TV-VV-016]") {
  const vv::TwoStage t = vv::two_stage(0.04);
  CHECK(t.pass1 == 2);
  CHECK(t.fail1 == 15);
  CHECK(t.pass2 == 27);
  CHECK(t.fail2 == 54);
  CHECK(std::fabs(t.p_pass - 0.028427) <= 1e-6);
  CHECK(std::fabs(t.p_fail - 0.030787) <= 1e-6);
  CHECK(std::fabs(t.p_undecided - 0.940786) <= 1e-6);
  CHECK(std::fabs(t.p_extend - 0.972261) <= 1e-6);
  CHECK(std::fabs(t.expected_runs - 977.81) <= 0.005);
  const vv::TwoStage f1 = vv::two_stage(0.01);
  CHECK(rel_ok(f1.p_not_pass, 1.8184726284772692e-06, 1e-6));
  CHECK(printed(f1.p_not_pass, 1.818473e-6, 0.0000005e-6));
  // #20 (ii): p_u = 1 - F_Bin(x_u - 1; 20 000, 0.05) by the upper-tail rule.
  CHECK(rel_ok(vv::binom_upper_tail(1000, 20000, 0.05), 0.5045301822496133, 1e-6));
  CHECK(rel_ok(vv::binom_upper_tail(1080, 20000, 0.05), 0.005343303048749377, 1e-6));
  CHECK(vv::binom_upper_tail(1118, 20000, 0.05) <= 1e-4);
  CHECK(vv::binom_upper_tail(1117, 20000, 0.05) > 1e-4);
}

TEST_CASE("TV-VV-018 paired equivalence (EQ-14-032)", "[vvstat][TV-VV-018][TST-VV-005]") {
  // Delta_m = max(kappa s_P, delta_floor), kappa = 0.25, delta_floor = 0.005 for ratio metrics.
  CHECK(vv::equiv_margin(0.0, vv::kDeltaFloorRatio) == 0.005);
  CHECK(vv::equiv_margin(0.1, vv::kDeltaFloorRatio) == 0.025);
  std::vector<double> d;
  for (int r = 1; r <= 50; ++r) d.push_back(0.02 + 0.1 * std::sin(static_cast<double>(r)));
  const vv::Equivalence c1 = vv::paired_tost(d, 0.05);
  CHECK(rel_ok(c1.d, 0.019801754400984, 1e-9));
  CHECK(rel_ok(c1.sd, 0.071593391533360, 1e-9));
  CHECK(rel_ok(c1.se, 0.010124834528277, 1e-9));
  CHECK(rel_ok(c1.t, 1.6765508926169, 1e-9));
  CHECK(rel_ok(c1.lo, 0.0028269540350, 1e-9));
  CHECK(rel_ok(c1.hi, 0.0367765547670, 1e-9));
  CHECK(c1.equivalent);
  CHECK(rel_ok(c1.lo95, -0.00054486234707, 1e-9));
  CHECK(rel_ok(c1.hi95, 0.040148371149, 1e-9));
  CHECK_FALSE(vv::paired_tost(d, 0.03).equivalent);
  const std::vector<double> zeros(50, 0.0);
  const vv::Equivalence c3 = vv::paired_tost(zeros, 0.001);
  CHECK(c3.sd == 0.0);
  CHECK(c3.equivalent);
  // Case 4: fifty times 0.002, as printed: mean 0.002, s_Delta = se_Delta = 0, no t and no interval (se = 0 branch).
  const std::vector<double> c(50, 0.002);
  const vv::Equivalence c4 = vv::paired_tost(c, 0.001);
  CHECK(c4.d == 0.002);
  CHECK(c4.sd == 0.0);
  CHECK(c4.se == 0.0);
  CHECK(c4.t == 0.0);
  CHECK(c4.lo == c4.d);
  CHECK(c4.hi == c4.d);
  CHECK_FALSE(c4.equivalent);
  CHECK(vv::paired_tost(c, 0.0021).equivalent);
  const std::vector<double> few(49, 0.0);
  CHECK_THROWS_AS(vv::paired_tost(few, 0.001), vv::VvError);  // n < U_min = 50
}

TEST_CASE("EQ-14-019 SHOW, EQ-14-026 Spearman, EQ-14-027 one-sided t, EQ-14-012", "[vvstat]") {
  CHECK(vv::show_pass(0.005, std::nullopt));
  CHECK(vv::show_pass(0.2, 0.004));
  CHECK_FALSE(vv::show_pass(0.2, 0.3));
  CHECK_FALSE(vv::show_pass(0.2, std::nullopt));
  const std::vector<double> x{1, 2, 2, 4, 5};
  const std::vector<double> y{10, 20, 30, 30, 50};
  // Mid-ranks (1, 2.5, 2.5, 4, 5) and (1, 2, 3.5, 3.5, 5): Pearson of the ranks.
  CHECK(std::fabs(*vv::spearman(x, y) - 8.75 / std::sqrt(9.5 * 9.5)) <= 1e-15);
  const std::vector<double> yy{0.1, 0.3, 0.2, 0.4};
  const double mean = 0.25;
  const double sd = std::sqrt(((0.15 * 0.15) + (0.05 * 0.05) * 2 + (0.15 * 0.15)) / 3.0);
  const double tx = mean / (sd / 2.0);
  CHECK(std::fabs(vv::one_sided_t_p(yy) - (1.0 - sim::num::t_cdf(tx, 3))) <= 1e-12);
  const std::vector<double> pos(3, 0.5);
  CHECK(vv::one_sided_t_p(pos) == 0.0);
  const std::vector<double> one{0.5};
  CHECK_THROWS_AS(vv::one_sided_t_p(one), vv::VvError);
  std::vector<double> units;
  for (int u = 0; u < 50; ++u) units.push_back(static_cast<double>(u % 5));
  const vv::MeanSe se = vv::standard_error(units);
  CHECK(se.mean == 2.0);
  CHECK(std::fabs(se.se - std::sqrt(100.0 / (50.0 * 49.0))) <= 1e-15);
  CHECK_THROWS_AS(vv::standard_error(std::vector<double>(49, 1.0)), vv::VvError);
}

TEST_CASE("t-based p-values stay in [0, 1]; inputs outside the INF-VVSTAT-v1 domain are ERROR",
          "[vvstat]") {
  // num::t_cdf caps A at 1 (EQ-11-047). The maximum with zero is a guard.
  for (double se : {0.01, 0.012, 0.015, 0.017, 0.0172, 0.0175}) {
    INFO("se = " << se);
    const double p = vv::band_p(1.2, 1.0, 0.0, se, 200);  // true p below 1e-22
    CHECK(p >= 0.0);
    CHECK(p <= 1e-14);
  }
  for (int start = 0; start < 2; ++start) {
    std::vector<double> y;
    for (int i = 0; i < 200; ++i) y.push_back(((i + start) % 2 == 0) ? 1.0 + 1.004 : 1.0 - 1.004);
    const double p = vv::one_sided_t_p(y);
    CHECK(p >= 0.0);
    CHECK(p <= 1e-15);
  }
  CHECK_THROWS_AS(vv::band_p(1.2, 1.0, 0.0, 0.01, 1), vv::VvError);   // U = 1 < U_min
  CHECK_THROWS_AS(vv::band_p(1.2, 1.0, 0.0, 0.01, 49), vv::VvError);
  CHECK_THROWS_AS(vv::band_p(1.2, 1.0, 0.0, 0.01, -1), vv::VvError);
  CHECK_NOTHROW(vv::band_p(1.2, 1.0, 0.0, 0.01, 50));
  CHECK_THROWS_AS(vv::binom_p2(0, 1, 0.5), vv::VvError);  // n < 2
  CHECK_NOTHROW(vv::binom_p2(0, 2, 0.5));
  const std::vector<vv::BinCell> small{{1, 1, 0.5}};
  CHECK_THROWS_AS(vv::multicell(small), vv::VvError);
  const std::vector<vv::BinCell> bad_p{{1, 10, 1.5}};
  CHECK_THROWS_AS(vv::multicell(bad_p), vv::VvError);
}

TEST_CASE("S1 bundle #1 helpers: KS p-value and Bonferroni (TV-EXE-016 record)", "[vvstat][TV-EXE-016]") {
  CHECK(rel_ok(vv::ks_pvalue(1.0), 0.26999967167735456, 1e-12));
  CHECK(rel_ok(vv::ks_pvalue(1.2272), 0.0983707732962606, 1e-12));
  CHECK(rel_ok(vv::ks_pvalue(0.6688), 0.7623454452237858, 1e-12));
  CHECK(vv::ks_pvalue(0.1) == 1.0);
  CHECK(rel_ok(vv::norm_p2(1.8297), 0.0672948109122797, 1e-12));
  // The CH03 record of TV-EXE-016 (largest |z| 1.83, sqrt(n) D_n in 0.669 - 1.227) gives the element p = 1: 20 p-values
  // (mean and variance z of the 7 samples, KS of 6 samples, CH14 14.7.3 S1 bundle #1).
  std::vector<double> p(20, 1.0);
  p[0] = vv::norm_p2(1.8297);
  p[1] = vv::ks_pvalue(1.2272);
  CHECK(vv::bonferroni(p) == 1.0);
  CHECK(vv::bonferroni(p) > vv::kAlphaFamily / 20.0);
}
