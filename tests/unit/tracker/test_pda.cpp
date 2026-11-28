// SPDX-License-Identifier: MIT
// CH07 7.14.1 TV-TRK-021 (IPDA existence, false alarms ON), TV-TRK-023 (PDA association probabilities and mode
// likelihood) and TV-TRK-028 (IPDA-PDA state update with a measurement covariance per detection).
#include <cmath>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "control/tracker/association.hpp"
#include "control/tracker/gate.hpp"
#include "control/tracker/imm.hpp"
#include "control/tracker/measurement.hpp"
#include "control/trackmgmt/existence.hpp"
#include "core/num/gammainv.hpp"
#include "exist_calc.hpp"
#include "tracker_test_util.hpp"

using namespace sim;
using namespace sim::control;
using tt::near_printed;

namespace {

const double kEta = -std::log(1e-6);

linalg::VarMat diag3(double a, double b, double c) {
  linalg::VarMat m = linalg::VarMat::zeros(3, 3);
  m.m[0][0] = a;
  m.m[1][1] = b;
  m.m[2][2] = c;
  return m;
}
linalg::VarVec v3(double a, double b, double c) {
  linalg::VarVec v = linalg::VarVec::zeros(3);
  v.v[0] = a;
  v.v[1] = b;
  v.v[2] = c;
  return v;
}

std::vector<PdaHypIn> tv021_hyp(double s1, double s2, const double* rho) {
  std::vector<PdaHypIn> h(2);
  h[0].nu = v3(15.0, 1e-3, -0.5e-3);
  h[1].nu = v3(-60.0, -2.5e-3, 1.5e-3);
  h[0].r = diag3(675.0, s1 * s1, s1 * s1);
  h[1].r = diag3(675.0, s2 * s2, s2 * s2);
  h[0].rho = rho[0];
  h[1].rho = rho[1];
  return h;
}

bool close_state(double a, const char* e) { return near_printed(a, e, 1e-9, 1e-6); }

// pda_mode with fresh storage.
PdaModeOut pda(const linalg::VarVec& xm, const linalg::VarMat& pm, const linalg::VarMat& h, const std::vector<PdaHypIn>& hyp,
               double pd, double pg) {
  PdaWork w;
  PdaModeOut o;
  pda_mode(xm, pm, h, hyp, pd, pg, w, o);
  return o;
}

}  // namespace

TEST_CASE("TV-TRK-021 IPDA existence with false alarms ON", "[tracker][TV-TRK-021]") {
  const FaDensity f1 = fa_density(1, kEta, 90.0, 1e-3, -0.5e-3, 48.0, 48.0);
  const FaDensity f2 = fa_density(1, kEta, 90.0, -2.5e-3, 1.5e-3, 48.0, 48.0);
  REQUIRE(f1.status == num::Status::Ok);
  CHECK(tt::rel(f1.rbar_fa, 14.81551055796) <= 1e-9);
  CHECK(tt::rel(f1.sigma_b, 3.956401067e-3) <= 1e-9);
  CHECK(tt::rel(f1.rho, 1.0855164720e-4) <= 1e-9);
  CHECK(tt::rel(f2.rho, 8.6111476027e-5) <= 1e-9);
  const double rho[2] = {f1.rho, f2.rho};
  const PdaModeOut o = pda(linalg::VarVec::zeros(3), diag3(925.0, 3e-6, 3e-6), linalg::VarMat::identity(3), tv021_hyp(1e-3, 2.5e-3, rho),
                                0.8, 0.99);
  REQUIRE(o.status == num::Status::Ok);
  CHECK(tt::rel(o.d2[0], 0.453125) <= 1e-9);
  CHECK(tt::rel(o.d2[1], 3.168918918919) <= 1e-9);
  CHECK(tt::rel(o.n_ij[0], 316.38462562) <= 1e-9);
  CHECK(tt::rel(o.n_ij[1], 35.188963385) <= 1e-9);
  CHECK(tt::rel(1.0 - o.d, -2.658594604608e6) <= 1e-9);
  const double p = exist_hit_fa_on(0.95, o.d);
  CHECK(tt::rel(p, 0.9999999802032) <= 1e-9);
  CHECK(tt::rel(tt::exist_one_minus_fa_on(0.95, o.d), 1.9796760e-8) <= 1e-7);
  CHECK(tt::rel(1.0 - p, 1.9796760e-8) <= 1e-7);
  // No detection in the gate: Dbar = 1 - P_D P_G, the EQ-07-042 miss update.
  CHECK(tt::rel(exist_hit_fa_on(0.95, 1.0 - 0.8 * 0.99), 0.798061389338) <= 1e-9);
  CHECK(tt::rel(exist_miss(0.95, 0.8 * 0.99), 0.798061389338) <= 1e-9);
  // GNN case (EQ-07-044 second form): first assigned detection 1, S_c = S_1.
  const GateEval g1 = gate_eval_s(Vec<3>{{15.0, 1e-3, -0.5e-3}}, Vec<3>{}, Mat<3, 3>{{{1600.0, 0, 0}, {0, 4e-6, 0}, {0, 0, 4e-6}}});
  const double n1 = gauss_density(g1);
  CHECK(tt::rel(n1, 316.38462562) <= 1e-9);
  const double dg1 = dbar_gnn(0.8, 0.99, n1, 1.0, f1.rho);
  const double dg3 = dbar_gnn(0.8, 0.99, n1, 3.0, f1.rho);
  CHECK(tt::rel(dg1, 2.331680168858e6) <= 1e-9);
  CHECK(tt::rel(dg3, 7.772268616194e5) <= 1e-9);
  CHECK(tt::rel(exist_hit_fa_on(0.95, dg1), 0.9999999774276) <= 1e-9);
  CHECK(tt::rel(tt::exist_one_minus_fa_on(0.95, dg1), 2.2572383e-8) <= 1e-7);
  CHECK(tt::rel(exist_hit_fa_on(0.95, dg3), 0.9999999322829) <= 1e-9);
  CHECK(tt::rel(tt::exist_one_minus_fa_on(0.95, dg3), 6.7717134e-8) <= 1e-7);
}

TEST_CASE("EQ-07-036 false-alarm density of an NCI statistic (k_st = 3, 5)", "[tracker][TV-TRK-021]") {
  // P_fa 1e-6, eta_k of N4, dr 90 m, (db, de) = (1e-3, -0.5e-3), k_m = 48 on both axes.
  struct Row {
    std::int64_t k;
    double rbar, sigma, rho;
  };
  const Row rows[2] = {{3, 20.2332057616135, 3.517794855e-3, 1.35863352594e-4},
                       {5, 24.6159822970174, 3.27071987592e-3, 1.55925656969e-4}};
  for (const Row& r : rows) {
    const double eta = num::q_inverse(static_cast<int>(r.k), 1e-6).eta;
    const FaDensity f = fa_density(r.k, eta, 90.0, 1e-3, -0.5e-3, 48.0, 48.0);
    REQUIRE(f.status == num::Status::Ok);
    INFO("k " << r.k);
    CHECK(tt::rel(f.rbar_fa, r.rbar) <= 1e-9);
    CHECK(tt::rel(f.sigma_b, r.sigma) <= 1e-9);
    CHECK(tt::rel(f.sigma_e, r.sigma) <= 1e-9);
    CHECK(tt::rel(f.rho, r.rho) <= 1e-9);
  }
}

TEST_CASE("TV-TRK-023 PDA association probabilities and mode likelihood", "[tracker][TV-TRK-023]") {
  const double rho[2] = {fa_density(1, kEta, 90.0, 1e-3, -0.5e-3, 48.0, 48.0).rho,
                         fa_density(1, kEta, 90.0, -2.5e-3, 1.5e-3, 48.0, 48.0).rho};
  const PdaModeOut m1 = pda(linalg::VarVec::zeros(3), diag3(925.0, 3e-6, 3e-6), linalg::VarMat::identity(3),
                                 tv021_hyp(1e-3, 2.5e-3, rho), 0.8, 0.99);
  CHECK(tt::rel(m1.d, 2.658595604608e6) <= 1e-9);
  CHECK(tt::rel(m1.b0, 7.823679526118e-8) <= 1e-9);
  CHECK(tt::rel(m1.beta[0], 0.8770344601551) <= 1e-9);
  CHECK(tt::rel(m1.beta[1], 0.1229654616081) <= 1e-9);
  CHECK(std::fabs(m1.b0 + m1.beta[0] + m1.beta[1] - 1.0) <= 1e-15);
  std::vector<PdaHypIn> h2 = tv021_hyp(1e-3, 2.5e-3, rho);
  h2[0].nu = v3(15.0 - 10.0, 1e-3 - 0.5e-3, -0.5e-3);
  h2[1].nu = v3(-60.0 - 10.0, -2.5e-3 - 0.5e-3, 1.5e-3);
  const PdaModeOut m2 = pda(linalg::VarVec::zeros(3), diag3(2500.0, 1.2e-5, 1.2e-5), linalg::VarMat::identity(3), h2, 0.8, 0.99);
  CHECK(tt::rel(m2.d2[0], 0.04633555421) <= 1e-9);
  CHECK(tt::rel(m2.d2[1], 2.159745442779) <= 1e-9);
  CHECK(tt::rel(m2.n_ij[0], 84.694136122) <= 1e-9);
  CHECK(tt::rel(m2.n_ij[1], 20.970689009) <= 1e-9);
  CHECK(tt::rel(m2.d, 8.189996265156e5) <= 1e-9);
  CHECK(tt::rel(m2.b0, 2.539683697841e-7) <= 1e-9);
  CHECK(tt::rel(m2.beta[0], 0.7621197352043) <= 1e-9);
  CHECK(tt::rel(m2.beta[1], 0.2378800108273) <= 1e-9);
  const double cbar[2] = {0.75, 0.25};
  const double lnd[2] = {std::log(m1.d), std::log(m2.d)};
  double mu[2];
  mode_probabilities(2, cbar, lnd, mu);
  CHECK(tt::rel(mu[0], 0.9068766897217) <= 1e-9);
  CHECK(tt::rel(mu[1], 0.09312331027835) <= 1e-9);
  const double dbar = 0.0 + cbar[0] * m1.d + cbar[1] * m2.d;
  CHECK(tt::rel(dbar, 2.198696610085e6) <= 1e-9);
  CHECK(tt::rel(exist_hit_fa_on(0.95, dbar), 0.9999999760624) <= 1e-9);
  CHECK(tt::rel(tt::exist_one_minus_fa_on(0.95, dbar), 2.3937626e-8) <= 1e-7);
}

TEST_CASE("TV-TRK-028 IPDA-PDA state update, R per detection", "[tracker][TV-TRK-028]") {
  const tt::FakeRadar radar;
  const geo::Site& site = radar.geo().site;
  const Vec<6> xm{{30000.0, 80000.0, 5000.0, -150.0, -250.0, 0.0}};
  linalg::VarMat pm = linalg::VarMat::zeros(6, 6);
  const double ax[3][3] = {{80.0, 30.0, 1200.0}, {80.0, 30.0, 1200.0}, {60.0, 10.0, 300.0}};
  for (int i = 0; i < 3; ++i) {
    pm.m[i][i] = ax[i][0] * ax[i][0];
    pm.m[i + 3][i + 3] = ax[i][1] * ax[i][1];
    pm.m[i][i + 3] = ax[i][2];
    pm.m[i + 3][i] = ax[i][2];
  }
  const Vec<3> pos{{xm.v[0], xm.v[1], xm.v[2]}};
  const Vec<3> zhat = h_rbe(site, pos);
  CHECK(tt::rel(zhat.v[0], 85586.213843118) <= 1e-12);
  CHECK(tt::rel(zhat.v[1], 0.35877067027057) <= 1e-12);
  CHECK(tt::rel(zhat.v[2], 0.058453906224537) <= 1e-12);
  const Mat<3, 3> hp = h_jac(pos);
  linalg::VarMat h = linalg::VarMat::zeros(3, 6);
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) h.m[i][j] = hp.m[i][j];
  const linalg::VarMat hph = linalg::mul(h, linalg::mul(pm, linalg::transpose(h)));
  CHECK(tt::rel(hph.m[0][0], 6390.44368601) <= 1e-9);
  CHECK(tt::rel(hph.m[1][1], 8.76712328767e-7) <= 1e-9);
  CHECK(tt::rel(hph.m[2][2], 4.92772193037e-7) <= 1e-9);
  CHECK(tt::rel(hph.m[0][2], -1.90799847038e-3) <= 1e-9);
  const double nus[2][3] = {{15.0, 1e-3, -0.5e-3}, {-60.0, -2.5e-3, 1.5e-3}};
  const double sig[2] = {1e-3, 2.5e-3};
  const double rho[2] = {1.0855164720e-4, 8.6111476027e-5};
  const auto hyps = [&](bool warn2, bool equal_r) {
    std::vector<PdaHypIn> hy(2);
    for (int i = 0; i < 2; ++i) {
      const Vec<3> z{{zhat.v[0] + nus[i][0], zhat.v[1] + nus[i][1], zhat.v[2] + nus[i][2]}};  // binary64 addition
      const double s = equal_r ? sig[0] : sig[i];
      hy[static_cast<std::size_t>(i)].nu = linalg::to_var(innovation3(z, zhat));
      hy[static_cast<std::size_t>(i)].r = linalg::to_var(meas_cov(90.0 / std::sqrt(12.0), s, s, 0.0));
      hy[static_cast<std::size_t>(i)].r.m[0][0] = 675.0;
      hy[static_cast<std::size_t>(i)].rho = rho[i];
    }
    hy[1].domain_warn = warn2;
    return hy;
  };
  const PdaModeOut o = pda(linalg::to_var(xm), pm, h, hyps(false, false), 0.8, 0.99);
  REQUIRE(o.status == num::Status::Ok);
  CHECK(tt::rel(o.d2[0], 0.7295198375958) <= 1e-9);
  CHECK(tt::rel(o.d2[1], 1.713049934899) <= 1e-9);
  CHECK(tt::rel(o.n_ij[0], 313.41992331) <= 1e-9);
  CHECK(tt::rel(o.n_ij[1], 46.273158752) <= 1e-9);
  CHECK(tt::rel(o.d, 2.739721762979e6) <= 1e-9);
  CHECK(tt::rel(o.b0, 7.592011817064e-8) <= 1e-9);
  CHECK(tt::rel(o.beta[0], 0.8430895561430) <= 1e-9);
  CHECK(tt::rel(o.beta[1], 0.1569103679369) <= 1e-9);
  CHECK(tt::rel(exist_hit_fa_on(0.95, o.d), 0.9999999807894) <= 1e-9);
  CHECK(tt::rel(tt::exist_one_minus_fa_on(0.95, o.d), 1.9210556e-8) <= 1e-7);
  const char* x1[6] = {"30042.4433745", "79999.5083661", "4986.47197638", "-142.041867282", "-250.092181364",
                       "-1.12733530159"};
  const char* x2[6] = {"29956.1415663", "79957.8799929", "5007.46764301", "-158.223456317", "-257.897501325",
                       "0.622303584201"};
  const char* xp[6] = {"30028.9017228", "79992.9764428", "4989.76641518", "-144.580926975", "-251.316916984",
                       "-0.852798734678"};
  const char* sd[6] = {"65.9871470271", "35.1353380475", "51.1079342832", "28.7763963168", "26.8029869354",
                       "9.65085666415"};
  for (int a = 0; a < 6; ++a) {
    CHECK(close_state(o.x_hyp[0].v[a], x1[a]));
    CHECK(close_state(o.x_hyp[1].v[a], x2[a]));
    CHECK(close_state(o.x.v[a], xp[a]));
    CHECK(close_state(std::sqrt(o.p.m[a][a]), sd[a]));
  }
  CHECK(tt::rel(o.p.m[0][3], 816.43191990) <= 1e-9);
  // Detection 2 domain_warn: D and beta unchanged; its hypothesis keeps the prediction.
  const PdaModeOut w = pda(linalg::to_var(xm), pm, h, hyps(true, false), 0.8, 0.99);
  CHECK(w.d == o.d);
  CHECK(w.beta[1] == o.beta[1]);
  const char* xw[6] = {"30035.7835658", "79999.5855086", "4988.59466457", "-143.290581419", "-250.077717145",
                       "-0.950444619044"};
  const char* sw[6] = {"61.866106232", "42.607809227", "51.1863666513", "28.4527250386", "27.1813088255",
                       "9.65374284459"};
  for (int a = 0; a < 6; ++a) {
    CHECK(close_state(w.x.v[a], xw[a]));
    CHECK(close_state(std::sqrt(w.p.m[a][a]), sw[a]));
  }
  // R_2 = R_1.
  const PdaModeOut e = pda(linalg::to_var(xm), pm, h, hyps(false, true), 0.8, 0.99);
  CHECK(tt::rel(e.d, 2.603858449420e6) <= 1e-9);
  CHECK(tt::rel(e.beta[0], 0.8870800198909) <= 1e-9);
  CHECK(tt::rel(e.beta[1], 0.1129199002277) <= 1e-9);
  const char* xe[6] = {"30024.8450866", "79997.5057924", "4992.51900272", "-145.34154627", "-250.467663919",
                       "-0.623416440347"};
  const char* se[6] = {"74.1546131838", "31.522062697", "51.9250019365", "29.4672858801", "26.6445617641",
                       "9.68109764284"};
  for (int a = 0; a < 6; ++a) {
    CHECK(close_state(e.x.v[a], xe[a]));
    CHECK(close_state(std::sqrt(e.p.m[a][a]), se[a]));
  }
}
