// SPDX-License-Identifier: MIT
// tests/vvstat/vvstat.hpp (test executables only, CH14 REQ-VV-009). INF-VVSTAT-v1 of CH14 14.7: p-values of the
// probabilistic tests, the bundle decision, sample sizes, the trend, paired equivalence and claim tests, with the
// numerical methods of the INF-VVSTAT-v1 card, plus the exact operating characteristics of the two-stage rule used by
// CH14 14.6.6. EQ-14-001 / 002 (tolerances) live in tests/harness/tv/compare.hpp.
//
// Binomial tails are the card's anchored outward sums (see binom_lower_tail()); Holm, Clopper-Pearson and the t
// distribution are the CH11 ones (sim::eval::stats, sim::num).
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace sim::test::vvstat {

// Internal constants of the INF-VVSTAT-v1 card (CH14 14.7, ADR-1403, ADR-1409): values frozen by the test protocol,
// no configuration keys.
inline constexpr double kAlphaFamily = 0.01;     // vv.alpha_family (alpha_F)
inline constexpr double kAlphaRetry = 0.01;      // vv.alpha_retry (alpha_R)
inline constexpr double kPower = 0.9;            // vv.power (1 - beta)
inline constexpr double kChi2MinVar = 25.0;      // vv.chi2_min_var (V_min)
inline constexpr std::int64_t kMinUnits = 50;    // vv.min_units (U_min)
inline constexpr double kShowAlpha = 0.01;       // vv.show_alpha (alpha_S)
inline constexpr double kEquivAlpha = 0.05;      // vv.equiv.alpha (alpha_T)
inline constexpr double kEquivKappa = 0.25;      // vv.equiv.kappa (kappa)
inline constexpr std::uint64_t kMasterV = 20261023;  // vv.seed.master (M_V)
inline constexpr std::int64_t kPermutations = 200000;  // B of the permutation p-value (card)
inline constexpr double kDeltaFloorRatio = 0.005;      // delta_floor of ratio metrics (EQ-14-032, ADR-1409)

// A probabilistic test outside its domain: the test's state is ERROR (INF-VVSTAT-v1 domain).
class VvError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// ---- distributions ------------------------------------------------------------------------------------------------

// Pr[Bin(n, p) <= x] and Pr[Bin(n, p) >= x] by the card's rule: l_i = ln Pr[Bin(n, p) = i] by Loader's saddle point;
// sum exp(l_i - l_ref) outward from x (down for the lower tail, up for the upper tail) with the grouped increment
// (ln(n-i) - ln(i+1)) + (ln p - log1p(-p)); stop at the first term past (n + 1) p below 1e-17 of the sum; the
// reference l_ref follows the largest term. A tail that contains the mode i0 = floor((n + 1) p) strictly inside
// (lower tail with x > i0, upper tail with x < i0) is summed from i0 towards both of its ends. Never one tail as 1
// minus the other.
[[nodiscard]] double binom_lower_tail(std::int64_t x, std::int64_t n, double p);
[[nodiscard]] double binom_upper_tail(std::int64_t x, std::int64_t n, double p);
// Binomial probability Pr[Bin(n, p) = x] = exp(l_x).
[[nodiscard]] double binom_pmf(std::int64_t x, std::int64_t n, double p);

// Regularized incomplete gamma P(a, y) and Q(a, y) by the card's rule: series for y < a + 1 (Q = 1 - P), modified
// Lentz continued fraction otherwise (P = 1 - Q). The tail that is not 1 minus the other is the accurate one.
struct GammaPQ {
  double p = 0.0;
  double q = 1.0;
};
[[nodiscard]] GammaPQ gamma_pq(double a, double y);
[[nodiscard]] double chi2_lower(double x, double nu);  // P of chi^2_nu at x
[[nodiscard]] double chi2_upper(double x, double nu);  // Q of chi^2_nu at x
// F^{-1}_{chi^2_1}(1 - p): smallest x in [0, 1e4] with erfc(sqrt(x / 2)) <= p, 200 bisections; 0 for p = 1.
[[nodiscard]] double chi2_1_inverse(double p);
// Smallest x with Q_{chi^2_nu}(x) <= p (upper quantile, the card's rule for EQ-14-016) and smallest x with
// P_{chi^2_nu}(x) >= p (lower quantile), 200 bisections on [0, 1e4 + 20 nu].
// SPEC-GAP: the card states the upper quantile only; the lower one (two-sided power of EQ-14-010 in TV-VV-010) uses
// the same interval and bisection.
[[nodiscard]] double chi2_upper_quantile(double p, double nu);
[[nodiscard]] double chi2_lower_quantile(double p, double nu);
// Noncentral chi-square upper tail of EQ-14-016 (Poisson mixture of Q, card rule).
[[nodiscard]] double ncx2_upper(double c, double nu, double lambda);

// Phi(z) = erfc(-z / sqrt 2) / 2; upper tail 1 - Phi(z) = erfc(z / sqrt 2) / 2; two-sided 2 [1 - Phi(|z|)].
[[nodiscard]] double phi(double z);
[[nodiscard]] double norm_upper(double z);
[[nodiscard]] double norm_p2(double z);
// z_q: Phi inverted by 200 bisections on [-40, 40] (smallest z with Phi(z) >= q).
[[nodiscard]] double z_quantile(double q);

// Kolmogorov-Smirnov asymptotic p-value Q_KS(x), x = sqrt(n) D_n (S1 bundle #1); 1 for x < 0.2.
[[nodiscard]] double ks_pvalue(double x);
// Bonferroni of sub-p-values into one bundle element: min(1, k min p) (14.7.3 notes on #1, #4, #6, #7, #20).
[[nodiscard]] double bonferroni(std::span<const double> p);

// ---- single tests -------------------------------------------------------------------------------------------------

// EQ-14-009. VvError for n < 2 (INF-VVSTAT-v1 domain).
[[nodiscard]] double binom_p2(std::int64_t x, std::int64_t n, double p0);

// EQ-14-008: chi-square cells (n p (1 - p) >= V_min) and exact-transform cells; df = number of cells. A cell whose
// expected probability is 0 or 1 and whose count differs from it gives p = 0 at once. VvError for a cell with n < 2
// or p outside [0, 1].
struct BinCell {
  std::int64_t x = 0;
  std::int64_t n = 0;
  double p = 0.0;
};
struct MultiCell {
  std::vector<double> contrib;
  std::vector<bool> exact;  // exact-transform cell
  double x2 = 0.0;
  std::int64_t df = 0;
  double p = 1.0;
};
[[nodiscard]] MultiCell multicell(std::span<const BinCell> cells, double v_min = kChi2MinVar);

struct Chi2Test {
  double stat = 0.0;
  std::int64_t df = 0;
  double p = 1.0;
};
// EQ-14-030. While some category has an expected count n pi_j below 5, the category with the smallest expected count
// is merged with the neighbour of smaller expected count (the front one on a tie); df = categories left - 1.
// VvError when the lists differ, have fewer than 2 categories, or merge down to one.
[[nodiscard]] Chi2Test multinomial(std::span<const std::int64_t> observed, std::span<const double> pi);
// EQ-14-010: X_v = (n - 1) s^2 / sigma0^2, two-sided.
[[nodiscard]] Chi2Test variance_test(double s, std::int64_t n, double sigma0);

// EQ-14-011. units = U of EQ-14-012 (t with U - 1 degrees of freedom), 0 for a closed-form standard error (Phi);
// VvError for 0 < U < U_min. The t branch is kept in [0, 1] (F_t can exceed 1 by a few ulp).
[[nodiscard]] double band_p(double theta, double theta_ref, double b0, double se, std::int64_t units);
// EQ-14-012 (U >= U_min, VvError otherwise).
struct MeanSe {
  double mean = 0.0;
  double se = 0.0;
  std::int64_t units = 0;
};
[[nodiscard]] MeanSe standard_error(std::span<const double> theta, std::int64_t u_min = kMinUnits);

// ---- bundle and design --------------------------------------------------------------------------------------------

enum class TestStatus : std::uint8_t { kPass, kRerunPass, kFail };
struct BundleItem {
  std::string id;              // "(TST id, sub)" ordering key
  double p0 = 1.0;             // first round
  std::optional<double> p1;    // retry with keys of round w = 1 (only for elements of R_0)
};
struct BundleResult {
  std::vector<double> holm;    // Holm-adjusted p0
  std::vector<bool> rejected;  // in R_0
  std::vector<TestStatus> status;
};
// EQ-14-013 / Algorithm 14.6 steps 2 and 4 (Holm of CH11 EQ-11-050 at alpha_F). VvError if an element of R_0 has no p1.
[[nodiscard]] BundleResult bundle_decide(std::span<const BundleItem> items, double alpha_f = kAlphaFamily,
                                         double alpha_r = kAlphaRetry);
// EQ-14-014: sum_j C(m, j) (alpha_F / (m - j + 1))^j (bound on E|R_0| for independent first-round p-values).
[[nodiscard]] double expected_rejections_bound(std::int64_t m, double alpha_f = kAlphaFamily);
// EQ-14-015: ceil(((z_{1 - alpha_F/(2m)} + z_{1-beta}) sigma_1 / delta)^2), sigma_1 = sqrt(p (1 - p)).
[[nodiscard]] std::int64_t n_required(std::int64_t m, double p, double delta, double alpha_f = kAlphaFamily,
                                      double power = kPower);
// EQ-14-016.
struct MinDetect {
  double lambda = 0.0;
  double delta_one = 0.0;
  double delta_all = 0.0;
};
[[nodiscard]] MinDetect min_detectable(std::int64_t m, std::int64_t n_cell, std::int64_t n_c, double p,
                                       double alpha_f = kAlphaFamily, double power = kPower);
// Relative minimum detectable deviation s / sigma0 - 1 of EQ-14-010 at two-sided level alpha_F / m and the power
// (TV-VV-010 extra line): the ratio r with power(r) = power, r > 1 (increase) or r < 1 (decrease, returned as 1 - r).
[[nodiscard]] double sd_min_detectable(std::int64_t n, bool increase, std::int64_t m = 20,
                                       double alpha_f = kAlphaFamily, double power = kPower);

// ---- trend, property and equivalence tests -----------------------------------------------------------------------

// EQ-14-017 / 018 (levels in the order of the expected increase).
struct Jt {
  double j = 0.0;
  double mean = 0.0;
  double var = 0.0;
  double z = 0.0;
  double p = 1.0;  // 1 - Phi(z), from the upper tail; 1 when Var = 0
};
[[nodiscard]] Jt jonckheere(std::span<const std::vector<double>> levels);
// Permutation p-value of INF-VVSTAT-v1 (N < 40): (1 + #{J^(b) >= J}) / (B + 1), stream key
// (M_V, w, 99, entity, 10^6 + b), Fisher-Yates i = N-1 .. 1 with uniform_int(0, i) on the levels concatenated.
struct PermP {
  std::int64_t count = 0;
  double p = 1.0;
};
[[nodiscard]] PermP jt_permutation_p(std::span<const std::vector<double>> levels, std::uint64_t w,
                                     std::uint64_t entity, std::int64_t b_count = kPermutations,
                                     std::uint64_t master = kMasterV);

// EQ-14-019.
[[nodiscard]] constexpr bool show_pass(double p0, std::optional<double> p1, double alpha_s = kShowAlpha) noexcept {
  return p0 < alpha_s || (p1.has_value() && *p1 < alpha_s);
}

// EQ-14-032 (paired differences): equivalent iff d -/+ t_{1 - alpha_T, n-1} se inside (-margin, margin); se = 0:
// |d| < margin. Differences that are all equal give d = that value and s_Delta = se = 0 exactly (no t, lo = hi = d).
// VvError for n < U_min.
struct Equivalence {
  bool equivalent = false;
  double d = 0.0;
  double sd = 0.0;        // s_Delta
  double se = 0.0;
  std::int64_t df = 0;    // n - 1
  double t = 0.0;         // t_{1 - alpha_T, n-1}
  double lo = 0.0;
  double hi = 0.0;
  double lo95 = 0.0;      // d -/+ t_{0.975, n-1} se (REF report of EQ-14-032)
  double hi95 = 0.0;
};
[[nodiscard]] Equivalence paired_tost(std::span<const double> d, double margin, double alpha_t = kEquivAlpha,
                                      std::int64_t u_min = kMinUnits);
// Delta_m = max(kappa s_P, delta_floor) of EQ-14-032 (delta_floor = kDeltaFloorRatio for ratio metrics).
[[nodiscard]] double equiv_margin(double s_p, double delta_floor, double kappa = kEquivKappa) noexcept;

// EQ-14-024. The false-deletion claim passes iff U_{1-conf}(x_c, n_c) <= F_FD in every cell; the latency claim
// iff median_c <= c_L K_c in every cell (cells with a missing median are the caller's ERROR).
[[nodiscard]] bool claim_false_deletion(std::span<const std::int64_t> x, std::int64_t n_c, double f_fd = 0.01,
                                        double conf = 0.95);
[[nodiscard]] std::int64_t claim_max_pass_count(std::int64_t n_c, double f_fd = 0.01, double conf = 0.95);
[[nodiscard]] bool claim_latency(std::span<const double> median, std::span<const double> k_ref, double c_l = 2.0);
// Sign test of TV-VV-014: the largest exceed count c with Pr[Bin(n, 1/2) <= c] < level, and that probability.
struct SignTest {
  std::int64_t max_count = -1;
  double level = 0.0;
};
[[nodiscard]] SignTest sign_test_max_exceed(std::int64_t n, double level = 0.05);

// EQ-14-026: Spearman correlation (Pearson of mid-ranks); nullopt with fewer than 2 pairs or a zero rank variance.
[[nodiscard]] std::optional<double> spearman(std::span<const double> x, std::span<const double> y);
// EQ-14-027: p = 1 - F_t(y-bar / (s_y / sqrt R'); R' - 1), at least 0; VvError for R' < 2.
[[nodiscard]] double one_sided_t_p(std::span<const double> y);

// ---- CH14 14.6.6: exact two-stage operating characteristics (single-target cells) ---------------------------------
struct TwoStage {
  std::int64_t pass1 = 0;  // stage 1 PASS iff x1 <= pass1
  std::int64_t fail1 = 0;  // stage 1 FAIL iff x1 >= fail1
  std::int64_t pass2 = 0;  // stage 2 PASS iff x <= pass2 (cumulative)
  std::int64_t fail2 = 0;
  double p_pass = 0.0;
  double p_fail = 0.0;
  double p_undecided = 0.0;
  double p_extend = 0.0;
  double expected_runs = 0.0;
  double p_pass_stage1 = 0.0;
  double p_pass_stage2 = 0.0;
  double p_not_pass = 0.0;  // 1 - p_pass, from the tails
};
// Thresholds from the CH11 decision limits (EQ-11-042, EQ-11-045 with no stopped run) at level a_s; probabilities from
// exact binomial terms.
[[nodiscard]] TwoStage two_stage(double f_true, std::int64_t r1 = 200, std::int64_t r2 = 1000, double a_s = 0.025,
                                 double f_max = 0.04);

}  // namespace sim::test::vvstat
