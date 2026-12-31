// SPDX-License-Identifier: MIT
// CH07 7.14.1: TV-TRK-001, -002, -003, -004, -005, -017, -020, -022 and the REQ-TRK-005 / -006 unit checks.
#include <bit>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <vector>
#include <cmath>
#include <cstdint>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo.hpp>

#include "control/plan/expected_snr.hpp"
#include "control/plan/plan_pd.hpp"
#include "control/tracker/association.hpp"
#include "control/tracker/gate.hpp"
#include "control/tracker/imm.hpp"
#include "control/tracker/measurement.hpp"
#include "control/tracker/motion.hpp"
#include "control/trackmgmt/coverage_exit.hpp"
#include "control/trackmgmt/pd_estimator.hpp"
#include "control/trackmgmt/track_manager.hpp"
#include "core/constants.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/linalg/linalg.hpp"
#include "core/num/gammainv.hpp"
#include "tracker_test_util.hpp"

using namespace sim;
using namespace sim::control;
using tt::near_printed;

TEST_CASE("TV-TRK-001 gate threshold, its probability mass, lower thresholds and Delta_l", "[tracker][TV-TRK-001][TST-TRK-011]") {
  // The default threshold gamma_3 = tracker.gate.gamma = 16 is exact in binary64 (0x1.0000000000000p+4) and the run uses
  // the key value as it is (REQ-TRK-011): the manager's threshold has the bits of the key value, also for other values.
  const TrackerConfig def{};
  CHECK(std::bit_cast<std::uint64_t>(def.gate_gamma) == std::bit_cast<std::uint64_t>(0x1.0000000000000p+4));
  CHECK(def.gate_form == GateForm::MODE_UNION);   // MDL-TRK-GATE-v1 default variant (7.6)
  CHECK(def.exist_pg == 0.99);                      // track_mgmt.exist.pg default (7.8.4)
  {
    const tt::FakeRadar radar;
    for (const double gamma : {16.0, 6.25, 11.344866730144372, 21.11, tt::kLegacyGamma3}) {
      TrackerConfig cfg{};
      cfg.gate_gamma = gamma;
      const TrackManager tm(cfg, radar, std::span<const ClassParams>{});
      CHECK(std::bit_cast<std::uint64_t>(tm.gamma3()) == std::bit_cast<std::uint64_t>(gamma));
    }
  }
  // The 3-dof rows (rel 1e-10; the values are documentation, no rule of the run reads them).
  CHECK(tt::rel(tt::chi2_cdf(3, 16.0), 0.99886601571021468) <= 1e-10);
  CHECK(tt::rel(tt::chi2_quantile(3, 0.9).x, 6.2513886311703232) <= 1e-10);
  CHECK(tt::rel(tt::chi2_quantile(3, 0.99).x, 11.344866730144372) <= 1e-10);
  CHECK(tt::rel(tt::chi2_quantile(3, 0.9999).x, 21.107513466160214) <= 1e-10);
  CHECK(tt::rel(tt::chi2_cdf(3, 6.25), 0.89993916688060504) <= 1e-10);
  CHECK(tt::rel(tt::chi2_cdf(3, 21.11), 0.99990011885775091) <= 1e-10);
  CHECK(tt::rel(tt::chi2_quantile(2, 0.99).x, 9.2103403720) <= 1e-10);
  CHECK(tt::rel(0.5 * tt::chi2_quantile(1, 0.80).x, 0.8211872076) <= 1e-10);
  CHECK(tt::rel(-std::log(1e-6), 13.8155105580) <= 1e-10);
  const double ek[4] = {16.6884207909, 19.1291681886, 21.3504569633, 23.4315234234};
  for (int k = 2; k <= 5; ++k) CHECK(tt::rel(num::q_inverse(k, 1e-6).eta, ek[k - 2]) <= 1e-10);
  // The quantile function at rel 1e-12 against the 17-digit values; the hex values are the bits of the pinned toolset
  // (C run-time FMA3 off) and are recorded without failing. 0x1.6b0925f3ee59fp+3 is the threshold of the
  // reference gate for tracker.gate.pg = 0.99 (tt::kLegacyGamma3).
  const double g2 = tt::chi2_quantile(2, 0.99).x;
  const double g3 = tt::chi2_quantile(3, 0.99).x;
  const double dl = 0.5 * tt::chi2_quantile(1, 0.80).x;
  CHECK(tt::rel(g2, 9.2103403719761818) <= 1e-12);
  CHECK(tt::rel(g3, 11.344866730144372) <= 1e-12);
  CHECK(tt::rel(dl, 0.82118720757490837) <= 1e-12);
  CHECK_NOFAIL(g2 == 0x1.26bb1bbb55515p+3);
  CHECK_NOFAIL(g3 == tt::kLegacyGamma3);
  CHECK_NOFAIL(dl == 0x1.a472a650db07fp-1);
  // Delta_l of the estimator is the constant PDEST_DELTA_L (CH03 3.7.2, CH07 7.9.7: conf_one_sided = 0.90): the
  // binary64 value 0x1.a472a650db07dp-1 nearest to (1/2) chi^2_{1,0.80}; the run computes no quantile.
  CHECK(constants::PDEST_DELTA_L == 0x1.a472a650db07dp-1);
  CHECK(tt::rel(constants::PDEST_DELTA_L, 0.8211872076) <= 1e-10);
  CHECK(tt::rel(dl, constants::PDEST_DELTA_L) <= 1e-15);
  // REQ-TRK-011: d2 equal to the threshold 16 passes the gate, the next binary64 value above it does not. (With the
  // default f_c = 0.5 a pair at d2 = gamma3 costs as much as leaving both unassigned, so f_c = 1 shows the pair.)
  for (const double gamma : {def.gate_gamma, tt::kLegacyGamma3}) {
    GateMatrix g{};
    g.n_t = 1;
    g.n_d = 1;
    g.d2 = {gamma};
    g.logdet = {0.0};
    GnnWork w;
    GnnResult r{};
    gnn_assign(g, gamma, AssocCost::MAHAL, 1.0, w, r);
    CHECK(r.any_gated);
    CHECK(r.pairs.size() == 1);
    g.d2 = {std::nextafter(gamma, std::numeric_limits<double>::infinity())};
    gnn_assign(g, gamma, AssocCost::MAHAL, 1.0, w, r);
    CHECK(!r.any_gated);
    CHECK(r.pairs.empty());
  }
  // Domain of the test quantile function.
  CHECK(tt::chi2_quantile(3, 1.0).status == num::Status::OutOfDomain);
  CHECK(tt::chi2_quantile(3, 0.0).status == num::Status::OutOfDomain);
  CHECK(tt::chi2_quantile(4, 0.9).status == num::Status::OutOfDomain);
  CHECK(tt::chi2_quantile(1, std::nan("")).status == num::Status::OutOfDomain);
}

TEST_CASE("TV-TRK-003, -005, -017, -022 to 17 digits", "[tracker][TV-TRK-003][TV-TRK-005][TV-TRK-017][TV-TRK-022]") {
  // The tables print fewer digits than their tolerances resolve; these are the values to 17 digits (mpmath, 40 digits),
  // checked at the TV tolerance with no printing slack.
  const auto close = [](double a, double e, double tol) {
    return e == 0.0 ? std::fabs(a) <= tol : tt::rel(a, e) <= tol;
  };
  {  // TV-TRK-003
    const Vec<7> x{{10000.0, 50000.0, 3000.0, 250.0, -100.0, 5.0, 0.2}};
    const double xm[2][7] = {{10063.098831390865, 49976.572589870953, 3001.25, 254.68548202580939, -87.380233721827042, 5.0, 0.2},
                             {10258.303374573206, 49925.582112300917, 3005.0, 264.88357753981653, -48.339325085358859, 5.0, 0.2}};
    const double f0[2][7] = {{1.0, 0.0, 0.0, 0.24989584635339164, -0.0062486980251687672, 0.0, 2.8626955779378046},
                             {1.0, 0.0, 0.0, 0.99334665397530608, -0.099667110793791844, 0.0, 32.901014833054128}};
    const double f3[2][7] = {{0.0, 0.0, 0.0, 0.99875026039496625, -0.049979169270678329, 0.0, 21.845058430456761},
                             {0.0, 0.0, 0.0, 0.98006657784124163, -0.19866933079506122, 0.0, 48.339325085358859}};
    const double dts[2] = {0.25, 1.0};
    for (int r = 0; r < 2; ++r) {
      const CtStep st = ct_step(x, dts[r]);
      for (int i = 0; i < 7; ++i) {
        INFO("dt " << dts[r] << " i " << i);
        CHECK(close(st.x.v[i], xm[r][i], 1e-10));
        CHECK(close(st.f.m[0][i], f0[r][i], 1e-10));
        CHECK(close(st.f.m[3][i], f3[r][i], 1e-10));
      }
    }
  }
  {  // TV-TRK-005
    const tt::FakeRadar radar;
    const Vec<3> p{{30000.0, 80000.0, 5000.0}};
    const Vec<3> z = h_rbe(radar.geo().site, p);
    CHECK(close(z.v[0], 85586.213843118449, 1e-10));
    CHECK(close(z.v[1], 0.35877067027057222, 1e-10));
    CHECK(close(z.v[2], 0.058453906224536843, 1e-10));
    const Mat<3, 3> h = h_jac(p);
    const double hx[3][3] = {{0.35052374270219160, 0.93472998053917760, 0.058420623783698600},
                             {1.0958904109589041e-5, -4.1095890410958904e-6, 0.0},
                             {-2.3967470415589877e-7, -6.3913254441573004e-7, 1.1664168935587073e-5}};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) CHECK(close(h.m[i][j], hx[i][j], 1e-10));
  }
  {  // TV-TRK-017
    const tt::FakeRadar radar;
    CHECK(close(snr_scale(radar, 6, 25000.0, 0.0, 0.0), 37.037037037037037, 1e-10));
    CHECK(close(snr_scale(radar, 8, 25000.0, 0.0, 0.0), 148.14814814814815, 1e-10));
    CHECK(close(snr_scale(radar, 8, 140000.0, 0.0, 0.0), 0.26030820491461891, 1e-10));
    CHECK(close(snr_scale(radar, 6, 140000.0, 0.0, 0.0), 0.065077051228654727, 1e-10));
    CHECK(close(10.0 * std::log10(snr_scale(radar, 6, 25000.0, 0.0, 0.0)), 15.686362358410127, 1e-10));
    const double uh = 17.159455;
    CHECK(close(expected_snr_db(uh, snr_scale(radar, 8, 120000.0, 0.0, 0.0), 1).snr1_db, 13.992205158095007,
                1e-10));
    CHECK(close(expected_snr_db(uh, snr_scale(radar, 6, 120000.0, 0.0, 0.0), 1).snr1_db, 7.9716052448153830,
                1e-10));
    CHECK(close(expected_snr_db(uh, snr_scale(radar, 8, 25000.0, 0.0, 0.0), 1).snr1_db, 38.866417271689751,
                1e-10));
  }
  {  // TV-TRK-022: the one-axis CWNA block
    const Mat<6, 6> qc = q_cv(0.7, std::sqrt(2.0), NoiseTime::CWNA);
    CHECK(close(qc.m[0][0], 0.22866666666666667, 1e-10));
    CHECK(close(qc.m[0][3], 0.49, 1e-10));
    CHECK(close(qc.m[3][3], 1.4, 1e-10));
  }
}

TEST_CASE("EQ-07-016 class noise sizes (aircraft defaults)", "[tracker]") {
  // The operations are exact or correctly rounded (sqrt), so the bits are compared.
  const ClassParams c{};
  const ClassNoise n = class_noise(c);
  CHECK(n.a_m == 71.393489645712805);
  CHECK(n.sigma_v_cv == 1.4278697929142561);
  CHECK(n.sigma_v_ct == 35.696744822856402);
  CHECK(n.sigma_a == 35.696744822856402);
  CHECK(n.omega_m == 0.27349223107569726);
  CHECK(n.sigma_omega == 0.13674611553784863);
  ClassParams lon{};
  lon.ct_sigma_basis = CtSigmaBasis::LON;
  CHECK(class_noise(lon).sigma_v_ct == 9.8066499999999994);
  CHECK(class_noise(lon).sigma_a == 35.696744822856402);
}

TEST_CASE("TV-TRK-002 mode transition matrices", "[tracker][TV-TRK-002][TST-TRK-009]") {
  ImmModel m{};
  m.n = 2;
  m.sojourn_s = {30.0, 10.0, 0.0};
  const double dts[6] = {0.001, 0.1, 0.25, 1.0, 2.0, 10.0};
  const double ex[6][4] = {{0.9999666689, 0.0000333311, 0.0000999933, 0.9999000067},
                           {0.9966887905, 0.0033112095, 0.0099336286, 0.9900663714},
                           {0.9918040251, 0.0081959749, 0.0245879246, 0.9754120754},
                           {0.9687933298, 0.0312066702, 0.0936200107, 0.9063799893},
                           {0.9414820846, 0.0585179154, 0.1755537462, 0.8244462538},
                           {0.8158992845, 0.1841007155, 0.5523021464, 0.4476978536}};
  for (int r = 0; r < 6; ++r) {
    const TransitionResult t = transition_matrix(m, dts[r]);
    REQUIRE(t.status == num::Status::Ok);
    CHECK(std::fabs(t.pi.m[0][0] - ex[r][0]) <= 1e-10);
    CHECK(std::fabs(t.pi.m[0][1] - ex[r][1]) <= 1e-10);
    CHECK(std::fabs(t.pi.m[1][0] - ex[r][2]) <= 1e-10);
    CHECK(std::fabs(t.pi.m[1][1] - ex[r][3]) <= 1e-10);
  }
  // Three modes (30, 10, 10 s), dt = 1 s.
  ImmModel m3{};
  m3.n = 3;
  m3.sojourn_s = {30.0, 10.0, 10.0};
  const TransitionResult t3 = transition_matrix(m3, 1.0);
  REQUIRE(t3.status == num::Status::Ok);
  const double e3[3][3] = {{0.9680177659, 0.0159911171, 0.0159911171},
                           {0.0479733512, 0.9063673126, 0.0456593362},
                           {0.0479733512, 0.0456593362, 0.9063673126}};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) CHECK(std::fabs(t3.pi.m[i][j] - e3[i][j]) <= 1e-10);
  // The stationary distribution (0.75, 0.25) does not change.
  double mu0[3];
  stationary_mu(m, mu0);
  CHECK(mu0[0] == 0.75);
  CHECK(mu0[1] == 0.25);
  for (const double dt : dts) {
    const TransitionResult t = transition_matrix(m, dt);
    const double c0 = t.pi.m[0][0] * 0.75 + t.pi.m[1][0] * 0.25;
    CHECK(std::fabs(c0 - 0.75) <= 1e-15);
  }
}

TEST_CASE("TV-TRK-003 CT transition and Jacobian", "[tracker][TV-TRK-003]") {
  const Vec<7> x{{10000.0, 50000.0, 3000.0, 250.0, -100.0, 5.0, 0.2}};
  struct Row {
    double dt;
    const char* xm[7];
    const char* f0[7];
    const char* f3[7];
  };
  const Row rows[2] = {
      {0.25,
       {"10063.098831", "49976.572590", "3001.25", "254.68548203", "-87.380233722", "5", "0.2"},
       {"1", "0", "0", "0.2498958464", "-0.0062486980", "0", "2.8626955779"},
       {"0", "0", "0", "0.9987502604", "-0.0499791693", "0", "21.8450584305"}},
      {1.0,
       {"10258.303375", "49925.582112", "3005", "264.88357754", "-48.339325085", "5", "0.2"},
       {"1", "0", "0", "0.9933466540", "-0.0996671108", "0", "32.9010148331"},
       {"0", "0", "0", "0.9800665778", "-0.1986693308", "0", "48.3393250854"}}};
  for (const Row& r : rows) {
    const CtStep st = ct_step(x, r.dt);
    for (int i = 0; i < 7; ++i) {
      CHECK(near_printed(st.x.v[i], r.xm[i], 1e-10));
      CHECK(near_printed(st.f.m[0][i], r.f0[i], 1e-10));
      CHECK(near_printed(st.f.m[3][i], r.f3[i], 1e-10));
    }
    // Central differences agree within 3e-7 relative (TV-TRK-003 / EQ-07-011 note).
    for (int k = 0; k < 7; ++k) {
      Vec<7> xp = x;
      Vec<7> xn = x;
      const double h = 1e-6 * std::max(1.0, std::fabs(x.v[k]));
      xp.v[k] += h;
      xn.v[k] -= h;
      const CtStep a = ct_step(xp, r.dt);
      const CtStep b = ct_step(xn, r.dt);
      for (int i = 0; i < 7; ++i) {
        const double fd = (a.x.v[i] - b.x.v[i]) / (2.0 * h);
        CHECK(std::fabs(fd - st.f.m[i][k]) / std::max(1.0, std::fabs(st.f.m[i][k])) <= 3e-7);
      }
    }
  }
  const CtStep s3 = ct_step(x, 3.0);
  const double sp = std::sqrt(s3.x.v[3] * s3.x.v[3] + s3.x.v[4] * s3.x.v[4]);
  // "Conserved within rel 1e-15": compared with the initial horizontal speed. The printed 269.25824035672 has 14
  // significant digits (rel 1.9e-14 from sqrt(72500)), so it is checked to its printed precision only.
  const double sp0 = std::sqrt(x.v[3] * x.v[3] + x.v[4] * x.v[4]);
  CHECK(tt::rel(sp, sp0) <= 1e-15);
  // sqrt(72500) = 269.2582403567252...: the printed value is truncated, not rounded, so it is one unit of its last
  // digit (1e-11) away, not half a unit.
  CHECK(std::fabs(sp - 269.25824035672) <= 1e-11);
}

TEST_CASE("TV-TRK-004 CT coefficient functions at the branch boundary", "[tracker][TV-TRK-004]") {
  struct Row {
    double w;
    double s, c, ds, dc;
  };
  const Row rows[4] = {
      {0.00999, 0.9999833667330003, 4.9949584583465706e-3, -3.3299667666851534e-3, 0.49998752505666691},
      {0.01001, 0.9999833000670003, 5.0049582083478761e-3, -3.3366332333529438e-3, 0.49998747505722246},
      {1e-5, 0.99999999998333333, 4.9999999999583333e-6, -3.3333333333e-6, 0.4999999999875},
      {0.3, 0.98506735553779858, 0.14887836958131327, -0.09910288804064188, 0.48880612360008769}};
  for (const Row& r : rows) {
    const CtTerms t = ct_terms(r.w, 1.0);
    CHECK(tt::rel(t.s, r.s) <= 1e-10);
    CHECK(tt::rel(t.c, r.c) <= 1e-10);
    CHECK(tt::rel(t.ds, r.ds) <= 1e-10);
    CHECK(tt::rel(t.dc, r.dc) <= 1e-10);
    // REQ-TRK-008 allows a relative error of 1e-10. The tighter checks record 2.3e-12 for ds at 0.01001
    // and 2e-15 for s, c and dc at 0.00999 and 0.3.
    if (r.w == 0.01001) {
      CHECK(tt::rel(t.ds, r.ds) <= 2.3e-12);
    } else if (r.w != 1e-5) {
      CHECK(tt::rel(t.s, r.s) <= 2e-15);
      CHECK(tt::rel(t.c, r.c) <= 2e-15);
      CHECK(tt::rel(t.dc, r.dc) <= 2e-15);
    }
  }
  const CtTerms z = ct_terms(0.0, 1.0);
  CHECK(z.s == 1.0);
  CHECK(z.c == 0.0);
  CHECK(z.ds == 0.0);
  CHECK(std::signbit(z.ds));
  CHECK(z.dc == 0.5);
  CHECK(!std::isnan(z.s + z.c + z.ds + z.dc));
}

TEST_CASE("TV-TRK-005 measurement function and Jacobian", "[tracker][TV-TRK-005]") {
  const tt::FakeRadar radar;
  const Vec<3> p{{30000.0, 80000.0, 5000.0}};
  const Vec<3> z = h_rbe(radar.geo().site, p);
  CHECK(near_printed(z.v[0], "85586.213843", 1e-10));
  CHECK(near_printed(z.v[1], "0.35877067027", 1e-10));
  CHECK(near_printed(z.v[2], "0.058453906225", 1e-10));
  const Mat<3, 3> h = h_jac(p);
  const char* ex[3][3] = {{"0.35052374270", "0.93472998054", "0.058420623784"},
                          {"1.0958904110e-5", "-4.1095890411e-6", "0"},
                          {"-2.3967470416e-7", "-6.3913254442e-7", "1.1664168936e-5"}};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) CHECK(near_printed(h.m[i][j], ex[i][j], 1e-10));
  const Vec<3> back = geo::rbe_to_enu(radar.geo().site, geo::Rbe{z.v[0], z.v[1], z.v[2]});
  double err = 0.0;
  for (int i = 0; i < 3; ++i) err = std::max(err, std::fabs(back.v[i] - p.v[i]));
  INFO("round-trip error " << err << " m");
  CHECK(err <= 1e-11);
}

TEST_CASE("REQ-TRK-005 / REQ-TRK-006 measurement covariances", "[tracker]") {
  const double sr = 25.98076211353316;
  const double sb = 1.4805e-3;
  const double se = 2.1e-3;
  const double rho = -0.25;
  const Mat<3, 3> r = meas_cov(sr, sb, se, rho);
  CHECK(std::bit_cast<std::uint64_t>(r.m[0][0]) == std::bit_cast<std::uint64_t>(sr * sr));
  CHECK(std::bit_cast<std::uint64_t>(r.m[1][1]) == std::bit_cast<std::uint64_t>(sb * sb));
  CHECK(std::bit_cast<std::uint64_t>(r.m[2][2]) == std::bit_cast<std::uint64_t>(se * se));
  CHECK(std::bit_cast<std::uint64_t>(r.m[1][2]) == std::bit_cast<std::uint64_t>((rho * sb) * se));
  CHECK(r.m[2][1] == r.m[1][2]);
  CHECK(r.m[0][1] == 0.0);
  CHECK(r.m[0][2] == 0.0);
  const Mat<3, 3> r0 = cue_cov(90.0, 0.03875, 0.03875);
  CHECK(tt::rel(r0.m[0][0], 90.0 * 90.0 / 12.0) <= 1e-15);
  CHECK(tt::rel(r0.m[1][1], 0.03875 * 0.03875 / 12.0) <= 1e-15);
  CHECK(tt::rel(r0.m[2][2], 0.03875 * 0.03875 / 12.0) <= 1e-15);
}

TEST_CASE("TV-TRK-022 process noise matrices", "[tracker][TV-TRK-022]") {
  const NoiseTime dwna = NoiseTime::DWNA;
  const Mat<6, 6> qcv = q_cv(0.5, 1.372931, dwna);
  CHECK(tt::rel(qcv.m[0][0], 2.945218016814e-2) <= 1e-10);
  CHECK(tt::rel(qcv.m[0][3], 0.1178087206726) <= 1e-10);
  CHECK(tt::rel(qcv.m[3][3], 0.4712348826902) <= 1e-10);
  const Mat<7, 7> qct = q_ct(0.5, 34.323275, 0.1367461155, dwna);
  CHECK(tt::rel(qct.m[0][0], 18.40761260509) <= 1e-10);
  CHECK(tt::rel(qct.m[6][6], 4.674875026085e-3) <= 1e-10);
  const Mat<9, 9> qca = q_ca(0.5, 34.323275, dwna);
  CHECK(tt::rel(qca.m[0][0], 18.40761260509) <= 1e-10);
  CHECK(tt::rel(qca.m[0][6], 147.2609008407) <= 1e-10);
  CHECK(tt::rel(qca.m[6][6], 1178.087206726) <= 1e-10);
  // One-axis CWNA, q = 2, dt = 0.7: closed form and the block matrix exponential of 7.3.2 (below EQ-07-008).
  const Mat<6, 6> qc = q_cv(0.7, std::sqrt(2.0), NoiseTime::CWNA);  // q = sigma^2 Delta_ref = 2
  CHECK(near_printed(qc.m[0][0], "0.2286666667", 1e-10));
  CHECK(near_printed(qc.m[0][3], "0.49", 1e-10));
  CHECK(near_printed(qc.m[3][3], "1.4", 1e-10));
  Mat<2, 2> a{};
  a.m[0][1] = 1.0;
  Mat<2, 2> bq{};
  bq.m[1][1] = 2.0;
  const VanLoan<2> vl = van_loan(a, bq, 0.7);
  REQUIRE(vl.status == num::Status::Ok);
  CHECK(tt::rel(vl.q.m[0][0], qc.m[0][0]) <= 1e-13);
  CHECK(tt::rel(vl.q.m[0][1], qc.m[0][3]) <= 1e-13);
  CHECK(tt::rel(vl.q.m[1][1], qc.m[3][3]) <= 1e-13);
}

TEST_CASE("EQ-07-012 / EQ-07-014 CWNA terms of CT and CA", "[tracker][TV-TRK-022]") {
  // Delta_ref of EQ-07-017 is the internal constant tracker.motion.cwna_dt_ref_s = 1 s (7.3.7).
  CHECK(kCwnaDtRefS == 1.0);
  // CT: the turn-rate term is q_omega dt = (sigma_omega^2 Delta_ref) dt.
  const NoiseTime cwna = NoiseTime::CWNA;
  const Mat<7, 7> qct = q_ct(0.7, 1.4, 0.2, cwna);
  CHECK(qct.m[6][6] == ((0.2 * 0.2) * 1.0) * 0.7);
  // CA: each axis block is the one-axis Van Loan result of A = [[0,1,0],[0,0,1],[0,0,0]], B_q = diag(0, 0, q_a),
  // q_a = sigma_a^2 / Delta_ref.
  const double sa = 35.0;
  const Mat<9, 9> qca = q_ca(0.7, sa, cwna);
  Mat<3, 3> a{};
  a.m[0][1] = 1.0;
  a.m[1][2] = 1.0;
  Mat<3, 3> bq{};
  bq.m[2][2] = (sa * sa) / 1.0;
  const VanLoan<3> vl = van_loan(a, bq, 0.7);
  REQUIRE(vl.status == num::Status::Ok);
  for (int ax = 0; ax < 3; ++ax)
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) {
        INFO("axis " << ax << " block (" << i << ", " << j << ")");
        CHECK(tt::rel(qca.m[3 * i + ax][3 * j + ax], vl.q.m[i][j]) <= 1e-12);
      }
  CHECK(qca.m[0][1] == 0.0);   // the axes are independent
}

TEST_CASE("TV-TRK-017 SNR scaling and expected SNR", "[tracker][TV-TRK-017]") {
  const tt::FakeRadar radar;
  const double g6_25 = snr_scale(radar, 6, 25000.0, 0.0, 0.0);
  const double g8_25 = snr_scale(radar, 8, 25000.0, 0.0, 0.0);
  const double g8_140 = snr_scale(radar, 8, 140000.0, 0.0, 0.0);
  const double g6_140 = snr_scale(radar, 6, 140000.0, 0.0, 0.0);
  CHECK(near_printed(g6_25, "37.0370370370", 1e-10));
  CHECK(near_printed(10.0 * std::log10(g6_25), "15.6864", 1e-10));
  CHECK(near_printed(g8_25, "148.1481481481", 1e-10));
  CHECK(near_printed(g8_140, "0.2603082049", 1e-10));
  CHECK(near_printed(g6_140, "0.0650770512", 1e-10));
  const double uh = 17.159455;
  CHECK(near_printed(expected_snr_db(uh, snr_scale(radar, 8, 120000.0, 0.0, 0.0), 1).snr1_db, "13.992205",
                     1e-10));
  CHECK(near_printed(expected_snr_db(uh, snr_scale(radar, 6, 120000.0, 0.0, 0.0), 1).snr1_db, "7.971605",
                     1e-10));
  CHECK(near_printed(expected_snr_db(uh, g8_25, 1).snr1_db, "38.866417", 1e-10));
  const ExpectedSnr e3 = expected_snr_db(uh, g8_25, 3);
  CHECK(std::fabs(e3.snrk_db - (e3.snr1_db + 10.0 * std::log10(3.0))) == 0.0);
}

TEST_CASE("TV-TRK-020 coverage exit boundary cases", "[tracker][TV-TRK-020]") {
  const tt::FakeRadar radar;
  const geo::GeoConfig& cfg = radar.geo();
  const double tau = tt::kTauE[8];
  const auto [rmin, rmax] = geo::range_window_m(cfg, tau);
  CHECK(std::fabs(rmin - 14030.287034) <= 5e-7);
  CHECK(std::fabs(rmax - 135865.941966) <= 5e-7);
  struct Case {
    double r, b_deg, e_deg;
    geo::CoverageReason expect;
  };
  const Case cases[9] = {{100000.0, 59.9, 10.0, geo::CoverageReason::None},
                         {100000.0, 60.1, 10.0, geo::CoverageReason::FovAngle},
                         {100000.0, 0.0, -45.1, geo::CoverageReason::FovAngle},
                         {100000.0, 0.0, 74.9, geo::CoverageReason::None},
                         {100000.0, 0.0, 75.1, geo::CoverageReason::FovAngle},
                         {14029.287, 0.0, 10.0, geo::CoverageReason::RangeWindow},
                         {14031.287, 0.0, 10.0, geo::CoverageReason::None},
                         {135864.942, 0.0, 10.0, geo::CoverageReason::None},
                         {135866.942, 0.0, 10.0, geo::CoverageReason::RangeWindow}};
  for (const Case& c : cases) {
    const Vec<3> p =
        geo::rbe_to_enu(cfg.site, geo::Rbe{c.r, geo::deg_to_rad(c.b_deg), geo::deg_to_rad(c.e_deg)});
    const geo::Coverage cov = predicted_coverage(cfg, p, tau, 0.0);
    CHECK(cov.inside == (c.expect == geo::CoverageReason::None));
    CHECK(cov.reason == c.expect);
    CHECK(std::string(geo::coverage_reason_token(cov.reason)) == geo::coverage_reason_token(c.expect));
  }
}

TEST_CASE("REQ-TRK-001 / REQ-TRK-025 no world header, no truth identifiers (TST-TRK-001 scan)", "[tracker]") {
  // The pilot tree is located from this file's path (non-ASCII folder names: through char8_t).
  const std::string here = __FILE__;
  const std::u8string u8(here.begin(), here.end());
  const std::filesystem::path root = std::filesystem::path(u8).parent_path().parent_path().parent_path().parent_path();
  std::vector<std::filesystem::path> files;
  for (const auto& e : std::filesystem::recursive_directory_iterator(root / "src" / "control")) {
    const auto ext = e.path().extension();
    if (ext == ".hpp" || ext == ".cpp") files.push_back(e.path());
  }
  files.push_back(root / "include" / "pharos" / "track_view.hpp");
  REQUIRE(files.size() >= 20);
  int hits = 0;
  for (const auto& f : files) {
    std::ifstream in(f, std::ios::binary);
    REQUIRE(in.good());
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (const char* bad : {"#include \"world/", "#include <world/", "TruthSidecar", "TruthState", "TargetId"})
      if (text.find(bad) != std::string::npos) {
        UNSCOPED_INFO(f.filename().string() << " contains " << bad);
        ++hits;
      }
  }
  CHECK(hits == 0);
}
