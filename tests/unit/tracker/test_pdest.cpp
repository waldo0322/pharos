// SPDX-License-Identifier: MIT
// CH07 7.14.1 TV-TRK-012, -013 (statistic distributions), TV-TRK-014 (planning P_D), TV-TRK-015 (CMLE-LB),
// TV-TRK-016 (MEDIAN5), TV-TRK-025 (window and freeze rules).
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "control/plan/expected_snr.hpp"
#include "control/plan/plan_pd.hpp"
#include "control/trackmgmt/pd_estimator.hpp"
#include "core/constants.hpp"
#include "core/num/gammainv.hpp"
#include "tracker_test_util.hpp"

using namespace sim;
using namespace sim::control;

namespace {

const double kEta1 = -std::log(1e-6);

PdEstSample sample(const tt::FakeRadar& radar, double r, int k_st, double eta, std::optional<double> y) {
  PdEstSample s{};
  s.waveform = 8;
  s.r_hat_m = r;
  s.k_stat = k_st;
  s.eta_stat = eta;
  s.det = y.has_value();
  s.y = y.has_value() ? *y : std::nan("");
  s.g = snr_scale(radar, 8, r, 0.0, 0.0);
  return s;
}

}  // namespace

TEST_CASE("TV-TRK-012 single-dwell statistic (SW3)", "[tracker][TV-TRK-012][TST-TRK-021]") {
  std::vector<double> work;
  const double rbar = std::pow(10.0, 1.73);
  CHECK(tt::rel(rbar, 53.70317963703) <= 1e-12);
  const StatValue lf = stat_ln_pdf(52.3, rbar, 1, PdFluct::SW3, work);
  REQUIRE(lf.ok);
  CHECK(tt::rel(std::exp(lf.value), 1.013743235481e-2) <= 1e-10);
  CHECK(tt::rel(lf.value, -4.591520532332) <= 1e-10);
  const StatValue f = stat_cdf(13.8155105580, rbar, 1, PdFluct::SW3);
  REQUIRE(f.ok);
  CHECK(tt::rel(1.0 - f.value, 0.9001492010440) <= 1e-10);
  CHECK(tt::rel(std::log(f.value), -2.304078217590) <= 1e-10);
  const StatValue g18 = stat_cdf(10.0, std::pow(10.0, 1.8), 1, PdFluct::SW3);
  CHECK(tt::rel(1.0 - g18.value, 0.9544985609) <= 1e-10);
}

TEST_CASE("TV-TRK-013 statistic distributions", "[tracker][TV-TRK-013][TST-TRK-021]") {
  struct Row {
    PdFluct fl;
    int k;
    double rbar, z, lnf, cdf;
  };
  const Row rows[8] = {{PdFluct::SW3, 1, 53.70317963703, 52.3, -4.591520532332, 0.5702224775081},
                       {PdFluct::SW3, 2, 5.0, 16.6884208, -3.550207291458, 0.7657363851358},
                       {PdFluct::SW3, 3, 5.0, 19.1291682, -3.515319222742, 0.6278304879637},
                       {PdFluct::SW3, 5, 200.0, 25.0, -9.386348704652, 9.418571476951e-4},
                       {PdFluct::SW3, 5, 0.05, 23.4315234, -13.04736321471, 0.9999972381076},
                       {PdFluct::SW1, 1, 20.0, 13.8155106, -3.702403894866, 0.4820525331137},
                       {PdFluct::SW1, 2, 0.3, 0.5, -1.567936394970, 0.05990942233001},
                       {PdFluct::SW1, 4, 10000.0, 300.0, -10.60408454623, 7.397317607412e-3}};
  std::vector<double> work;
  for (const Row& r : rows) {
    INFO("fluct " << static_cast<int>(r.fl) << " k " << r.k << " rbar " << r.rbar);
    const StatValue lf = stat_ln_pdf(r.z, r.rbar, r.k, r.fl, work);
    const StatValue f = stat_cdf(r.z, r.rbar, r.k, r.fl);
    REQUIRE(lf.ok);
    REQUIRE(f.ok);
    CHECK(std::fabs(lf.value - r.lnf) <= 1e-9);
    CHECK(tt::rel(f.value, r.cdf) <= 1e-9);
  }
}

TEST_CASE("TV-TRK-014 planning detection probability (EXACT through N5)", "[tracker][TV-TRK-014]") {
  const double s = 13.9793782895;
  const double ex[5][4] = {{0.445841110, 0.445841110, 0.397602705, 0.397602705},
                           {0.554575863, 0.693872446, 0.476089953, 0.582084190},
                           {0.612234072, 0.799604559, 0.518432783, 0.671409709},
                           {0.649914495, 0.854944264, 0.546765186, 0.724744650},
                           {0.677226212, 0.888101594, 0.567768144, 0.760575589}};
  const PlanPd sw3(PdFluct::SW3);
  const PlanPd sw1(PdFluct::SW1);
  for (int k = 1; k <= 5; ++k) {
    const double ek = num::q_inverse(k, 1e-6).eta;
    const num::PdResult a = sw3.pd(s, k, kEta1, LookCombine::BLAIR_OR);
    const num::PdResult b = sw3.pd(s, k, ek, LookCombine::NCI);
    const num::PdResult c = sw1.pd(s, k, kEta1, LookCombine::BLAIR_OR);
    const num::PdResult d = sw1.pd(s, k, ek, LookCombine::NCI);
    REQUIRE(a.status == num::Status::Ok);
    REQUIRE(b.status == num::Status::Ok);
    REQUIRE(c.status == num::Status::Ok);
    REQUIRE(d.status == num::Status::Ok);
    INFO("k " << k);
    CHECK(std::fabs(a.pd - ex[k - 1][0]) <= 1e-6);
    CHECK(std::fabs(b.pd - ex[k - 1][1]) <= 1e-6);
    CHECK(std::fabs(c.pd - ex[k - 1][2]) <= 1e-6);
    CHECK(std::fabs(d.pd - ex[k - 1][3]) <= 1e-6);
    // The exact single-dwell / NCI P_D (1 - F of EQ-07-049, EQ-07-050) agrees with the N5 series.
    const StatValue fb = stat_cdf(k == 1 ? kEta1 : ek, s, k, PdFluct::SW3);
    CHECK(std::fabs((1.0 - fb.value) - b.pd) <= 1e-9);
  }
  // k_max = 5: a sixth dwell is outside the domain
  CHECK(sw3.pd(s, 6, kEta1, LookCombine::BLAIR_OR).status == num::Status::OutOfDomain);
  CHECK(sw3.pd(s, 0, kEta1, LookCombine::NCI).status == num::Status::OutOfDomain);
}

TEST_CASE("TV-TRK-015 CMLE-LB estimates", "[tracker][TV-TRK-015][TST-TRK-021]") {
  const tt::FakeRadar radar;
  TrackerConfig cfg{};
  const PlanPd plan(cfg.fluct);
  const PdEstimator est(cfg, plan);
  const PdEstState none{};
  struct Case {
    SampleWindow w;
    double uhat, ulb, pd;
    double r_next;
    int k_next;
    LookCombine comb;
  };
  std::vector<Case> cases;
  {
    const std::optional<double> ys[20] = {52.3, 88.1, 31.0, 140.2, 64.5, std::nullopt, 27.7, 75.9, 46.2, std::nullopt,
                                          119.4, 38.8, 58.0, 22.6, std::nullopt, 96.3, 70.1, 33.4, std::nullopt, 61.7};
    Case c{};
    c.w.reset(20);
    for (const auto& y : ys) c.w.push_back(sample(radar, 100e3, 1, kEta1, y));
    c.uhat = 17.159455;
    c.ulb = 16.271289;
    c.pd = 0.85553149;
    c.r_next = 100e3;
    c.k_next = 1;
    c.comb = LookCombine::BLAIR_OR;
    cases.push_back(c);
  }
  {
    const std::optional<double> ys[12] = {21.0, std::nullopt, 17.5, 30.2, std::nullopt, std::nullopt,
                                          25.9, 44.1,         19.8, std::nullopt, 36.6, 28.4};
    Case c{};
    c.w.reset(20);
    for (int i = 0; i < 12; ++i) {
      const double r = (i == 11) ? 106e3 : 125e3 + static_cast<double>(i) * ((106e3 - 125e3) / 11.0);
      c.w.push_back(sample(radar, r, 1, kEta1, ys[i]));
    }
    c.uhat = 15.433592;
    c.ulb = 14.203032;
    c.pd = 0.64347000;
    c.r_next = 105e3;
    c.k_next = 1;
    c.comb = LookCombine::BLAIR_OR;
    cases.push_back(c);
  }
  {
    Case c{};
    c.w.reset(20);
    for (const double y : {480.0, 1210.0, 650.0, 300.5, 905.0}) c.w.push_back(sample(radar, 60e3, 1, kEta1, y));
    c.uhat = 19.627002;
    c.ulb = 17.972579;
    c.pd = 0.99;
    c.r_next = 60e3;
    c.k_next = 1;
    c.comb = LookCombine::BLAIR_OR;
    cases.push_back(c);
  }
  const double e3 = num::q_inverse(3, 1e-6).eta;
  {
    const std::optional<double> zs[10] = {41.0, std::nullopt, 26.3, 58.9, std::nullopt,
                                          33.2, 20.4,         std::nullopt, 47.5, 29.9};
    Case c{};
    c.w.reset(20);
    for (const auto& z : zs) c.w.push_back(sample(radar, 130e3, 3, e3, z));
    c.uhat = 13.971262;
    c.ulb = 12.664149;
    c.pd = 0.49550405;
    c.r_next = 130e3;
    c.k_next = 3;
    c.comb = LookCombine::NCI;
    cases.push_back(c);
  }
  {
    Case c{};
    c.w.reset(20);
    c.w.push_back(sample(radar, 100e3, 1, kEta1, 40.0));
    c.uhat = 15.913354;
    c.ulb = 12.221097;
    c.pd = 0.52864635;
    c.r_next = 100e3;
    c.k_next = 1;
    c.comb = LookCombine::BLAIR_OR;
    cases.push_back(c);
  }
  int idx = 0;
  for (const Case& c : cases) {
    ++idx;
    INFO("case P" << idx);
    const PdEstFit f = est.fit(c.w, none);
    CHECK(f.computed);
    CHECK(std::fabs(f.u_hat_db - c.uhat) <= 2e-4);
    CHECK(std::fabs(f.u_lb_db - c.ulb) <= 2e-4);
    PdEstState st{};
    st.window = c.w;
    st.u_hat_db = f.u_hat_db;
    st.u_lb_db = f.u_lb_db;
    st.valid = true;
    const double gn = snr_scale(radar, 8, c.r_next, 0.0, 0.0);
    const double eta = c.comb == LookCombine::NCI ? e3 : kEta1;
    const PdHat ph = est.pd_hat(st, gn, c.k_next, eta, c.comb);
    REQUIRE(ph.status == num::Status::Ok);
    CHECK(std::fabs(ph.pd - c.pd) <= 1e-5);
    if (idx == 3) {
      const PdHat raw = est.pd_plan(st, gn, 1, kEta1, LookCombine::BLAIR_OR, false);
      CHECK(std::fabs(raw.pd - 0.99822121) <= 1e-5);
    }
    if (idx == 1) {
      // Other look settings from the P1 lower bound, and the MLE value.
      const double orx[3] = {0.90115096, 0.92042389, 0.93912625};
      const double ncx[3] = {0.94249463, 0.96716946, 0.98382680};
      const int ks[3] = {2, 3, 5};
      for (int q = 0; q < 3; ++q) {
        CHECK(std::fabs(est.pd_plan(st, 1.0, ks[q], kEta1, LookCombine::BLAIR_OR, false).pd - orx[q]) <= 1e-5);
        CHECK(std::fabs(est.pd_plan(st, 1.0, ks[q], num::q_inverse(ks[q], 1e-6).eta, LookCombine::NCI, false).pd -
                        ncx[q]) <= 1e-5);
      }
      const double g130 = snr_scale(radar, 8, 130e3, 0.0, 0.0);
      CHECK(std::fabs(est.pd_plan(st, g130, 1, kEta1, LookCombine::BLAIR_OR, false).pd - 0.47399808) <= 1e-5);
      CHECK(std::fabs(est.pd_plan(st, 1.0, 1, kEta1, LookCombine::BLAIR_OR, true).pd - 0.89484838) <= 1e-5);
    }
  }
}

TEST_CASE("TV-TRK-016 MEDIAN5", "[tracker][TV-TRK-016][TST-TRK-021]") {
  const tt::FakeRadar radar;
  TrackerConfig cfg{};
  cfg.pdest = PdEstVariant::MEDIAN5;
  const PlanPd plan(cfg.fluct);
  const PdEstimator est(cfg, plan);
  PdEstState st{};
  (void)est.insert(st, sample(radar, 100e3, 1, kEta1, std::pow(10.0, 1.8)), true);
  (void)est.insert(st, sample(radar, 100e3, 1, kEta1, std::pow(10.0, 1.7)), true);
  for (int i = 0; i < 3; ++i) (void)est.insert(st, sample(radar, 100e3, 1, kEta1, std::nullopt), false);
  const double ref = est.median5_ref(st);
  CHECK(std::fabs(10.0 * std::log10(ref + 1.0) - 8.403669) <= 5e-7);
  CHECK(std::fabs(10.0 * std::log10(ref) - 7.726266) <= 5e-7);
  const PdHat ph = est.pd_hat(st, 1.0, 1, kEta1, LookCombine::BLAIR_OR);
  REQUIRE(ph.status == num::Status::Ok);
  CHECK(std::fabs(ph.pd - 0.11035003) <= 1e-7);
}

TEST_CASE("EQ-07-054 MEDIAN5 with an even sample count takes the smaller middle value", "[tracker][TV-TRK-016]") {
  const tt::FakeRadar radar;
  TrackerConfig cfg{};
  cfg.pdest = PdEstVariant::MEDIAN5;
  const PlanPd plan(cfg.fluct);
  const PdEstimator est(cfg, plan);
  PdEstState st{};
  (void)est.insert(st, sample(radar, 100e3, 1, kEta1, std::pow(10.0, 1.8)), true);
  (void)est.insert(st, sample(radar, 100e3, 1, kEta1, std::pow(10.0, 1.7)), true);
  for (int i = 0; i < 2; ++i) (void)est.insert(st, sample(radar, 100e3, 1, kEta1, std::nullopt), false);
  // v = 62.10, 49.12 (detections), 5.924 twice (misses): sorted 5.924, 5.924, 49.12, 62.10; the smaller middle value.
  const double ref = est.median5_ref(st);
  CHECK(tt::rel(ref, 5.9241575176944865) <= 1e-12);
  CHECK(std::fabs(10.0 * std::log10(ref) - 7.726266) <= 5e-7);
  CHECK(!(std::fabs(ref - 49.118723362727224) <= 1e-6));
}

TEST_CASE("MEDIAN5 and DESIGN keep the CMLE-LB estimate for the planning functions",
          "[tracker][MDL-TRK-PDEST-v1]") {
  const tt::FakeRadar radar;
  for (const PdEstVariant var : {PdEstVariant::CMLE_LB, PdEstVariant::MEDIAN5, PdEstVariant::DESIGN}) {
    TrackerConfig cfg{};
    cfg.pdest = var;
    const PlanPd plan(cfg.fluct);
    const PdEstimator est(cfg, plan);
    PdEstState st{};
    for (const double y : {52.3, 88.1, 31.0, 140.2, 64.5}) (void)est.insert(st, sample(radar, 100e3, 1, kEta1, y), true);
    INFO("variant " << static_cast<int>(var));
    REQUIRE(st.valid);
    // The same estimate under every variant: the window is the same and the fit does not depend on the variant.
    const TrackerConfig ref_cfg{};
    const PdEstimator ref_est(ref_cfg, plan);
    PdEstState ref{};
    for (const double y : {52.3, 88.1, 31.0, 140.2, 64.5}) (void)ref_est.insert(ref, sample(radar, 100e3, 1, kEta1, y), true);
    CHECK(st.u_hat_db == ref.u_hat_db);
    CHECK(st.u_lb_db == ref.u_lb_db);
    const PdHat lb = est.pd_plan(st, 1.0, 1, kEta1, LookCombine::BLAIR_OR, false);
    const PdHat mle = est.pd_plan(st, 1.0, 1, kEta1, LookCombine::BLAIR_OR, true);
    REQUIRE(lb.status == num::Status::Ok);
    REQUIRE(mle.status == num::Status::Ok);
    CHECK(mle.pd > lb.pd);   // basis 0 (MLE) and 1 (lower bound) differ under every variant
    CHECK(lb.pd == plan.pd(std::pow(10.0, st.u_lb_db / 10.0), 1, kEta1, LookCombine::BLAIR_OR).pd);
    // The existence-update P_D is the variant's.
    const PdHat ph = est.pd_hat(st, 1.0, 1, kEta1, LookCombine::BLAIR_OR);
    if (var == PdEstVariant::DESIGN) CHECK(ph.pd == cfg.pd_design);
    if (var == PdEstVariant::CMLE_LB) CHECK(ph.pd == std::min(lb.pd, cfg.pd_cap));
  }
}

TEST_CASE("7.9.4 a non-finite likelihood keeps the previous estimate, or u_lo without one (W-PDEST)",
          "[tracker][MDL-TRK-PDEST-v1]") {
  const tt::FakeRadar radar;
  const TrackerConfig cfg{};
  const PlanPd plan(cfg.fluct);
  const PdEstimator est(cfg, plan);
  SampleWindow w;
  w.reset(20);
  w.push_back(sample(radar, 100e3, 1, kEta1, 52.3));
  PdEstSample bad = sample(radar, 100e3, 1, kEta1, 40.0);
  bad.y = -1.0;   // a statistic outside the density's domain: ln f is not finite
  w.push_back(bad);
  CHECK(std::isnan(est.log_lik(w, 15.0)));
  const PdEstState none{};
  const PdEstFit f0 = est.fit(w, none);
  CHECK(f0.nonfinite);
  CHECK(!f0.computed);
  CHECK(f0.u_hat_db == kPdestULoDb);
  CHECK(f0.u_lb_db == kPdestULoDb);
  PdEstState prev{};
  prev.valid = true;
  prev.u_hat_db = 17.0;
  prev.u_lb_db = 16.0;
  const PdEstFit f1 = est.fit(w, prev);
  CHECK(f1.nonfinite);
  CHECK(f1.u_hat_db == 17.0);
  CHECK(f1.u_lb_db == 16.0);
}

TEST_CASE("EQ-07-048 / EQ-07-061 clamp of the mean SNR to [1e-2, 1e6]", "[tracker][MDL-TRK-PDEST-v1]") {
  const tt::FakeRadar radar;
  const TrackerConfig cfg{};
  const PlanPd plan(cfg.fluct);
  CHECK(plan.pd(1e7, 1, kEta1, LookCombine::BLAIR_OR).pd == plan.pd(1e6, 1, kEta1, LookCombine::BLAIR_OR).pd);
  CHECK(plan.pd(1e-3, 1, kEta1, LookCombine::BLAIR_OR).pd == plan.pd(1e-2, 1, kEta1, LookCombine::BLAIR_OR).pd);
  CHECK(plan.pd(1e5, 1, kEta1, LookCombine::BLAIR_OR).pd != plan.pd(1e6, 1, kEta1, LookCombine::BLAIR_OR).pd);
  const PdEstimator est(cfg, plan);
  SampleWindow w;
  w.reset(20);
  for (const double y : {52.3, 88.1, 31.0}) w.push_back(sample(radar, 100e3, 1, kEta1, y));
  w.push_back(sample(radar, 100e3, 1, kEta1, std::nullopt));
  CHECK(est.log_lik(w, 70.0) == est.log_lik(w, 60.0));     // 10^7 g and 10^6 g (g = 1 at R_ref) clamp to 1e6
  CHECK(est.log_lik(w, -30.0) == est.log_lik(w, -20.0));   // 10^-3 and 10^-2 clamp to 1e-2
  CHECK(est.log_lik(w, 50.0) != est.log_lik(w, 60.0));
}

TEST_CASE("EQ-07-050 mixture stop constant", "[tracker][MDL-TRK-PDEST-v1]") {
  // pd_estimator.cpp uses the shared mixture tail constant (CH03 3.7.2).
  CHECK(sim::constants::PDEST_LN_MIX_TAIL == std::log(1e-18));
}

TEST_CASE("EQ-07-048 with scan gain and scan loss", "[tracker][TV-TRK-017]") {
  tt::FakeRadar radar;
  radar.scan_gain = -0.77;
  radar.scan_loss = 0.533494;
  // At R_ref and w_ref: g = 10^(-0.077) * 0.533494^2.
  CHECK(tt::rel(snr_scale(radar, 8, 100000.0, 0.1, 0.2), 0.23837410688752498) <= 1e-12);
  // Waveform 6 at 140 km in addition.
  CHECK(tt::rel(snr_scale(radar, 6, 140000.0, 0.1, 0.2), 0.015512683965504281) <= 1e-12);
}

TEST_CASE("TV-TRK-025 P_D window and freeze rule", "[tracker][TV-TRK-025][TST-TRK-020]") {
  const tt::FakeRadar radar;
  TrackerConfig cfg{};
  const PlanPd plan(cfg.fluct);
  const PdEstimator est(cfg, plan);
  PdEstState st{};
  const auto look = [&](int n, bool hit) {
    PdEstSample s = sample(radar, 100e3, 1, kEta1, hit ? std::optional<double>(40.0 + n) : std::nullopt);
    s.look_no = n;
    (void)est.insert(st, s, hit);
  };
  const auto window_is = [&](int first, int last) {
    if (static_cast<int>(st.window.size()) != last - first + 1) return false;
    for (std::size_t i = 0; i < st.window.size(); ++i)
      if (st.window[i].look_no != first + static_cast<int>(i)) return false;
    return true;
  };
  const auto run_is = [&](std::vector<int> v) {
    if (st.miss_run.size() != v.size()) return false;
    for (std::size_t i = 0; i < v.size(); ++i)
      if (st.miss_run[i].look_no != v[i]) return false;
    return true;
  };
  for (int n = 1; n <= 22; ++n) look(n, true);
  CHECK(window_is(3, 22));
  CHECK(run_is({}));
  const std::uint64_t lb22 = std::bit_cast<std::uint64_t>(st.u_lb_db);
  look(23, false);
  look(24, false);
  look(25, false);
  CHECK(window_is(3, 22));
  CHECK(run_is({23, 24, 25}));
  CHECK(std::bit_cast<std::uint64_t>(st.u_lb_db) == lb22);
  look(26, true);
  CHECK(window_is(7, 26));
  CHECK(run_is({}));
  look(27, false);
  look(28, false);
  CHECK(window_is(7, 26));
  CHECK(run_is({27, 28}));
  (void)est.end_miss_run(st);  // opportunistic detection
  CHECK(window_is(9, 28));
  CHECK(run_is({}));
  const std::uint64_t lbo = std::bit_cast<std::uint64_t>(st.u_lb_db);
  look(29, false);
  look(30, false);
  CHECK(window_is(9, 28));
  CHECK(run_is({29, 30}));
  CHECK(std::bit_cast<std::uint64_t>(st.u_lb_db) == lbo);
}
