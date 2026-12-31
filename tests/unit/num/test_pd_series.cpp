// SPDX-License-Identifier: MIT
// INF-NUM-v1 N5 PD-MIXTURE-SERIES (CH03 3.10.5): TV-EXE-009 (NCI), TV-EXE-010 (BLAIR-OR and N_tr), the
// closed forms, the [D] facts of 3.10.5 and the shape domain m in {1, 2}.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/num/gammainv.hpp"
#include "core/num/pd_series.hpp"
#include "num_test_util.hpp"

using numtest::bits;
using sim::num::Fluct;
using sim::num::Status;

namespace {

double eta_k(std::int64_t k, double pfa) {
  const auto r = sim::num::q_inverse(k, pfa);
  REQUIRE(r.status == Status::Ok);
  return r.eta;
}

struct Model {
  const char* name;
  Fluct f;
  std::int64_t m;
};
constexpr Model kSW0{"SW0", Fluct::None, 1};
constexpr Model kSW1{"SW1", Fluct::Scan, 1};
constexpr Model kSW3{"SW3", Fluct::Scan, 2};
constexpr Model kSW2{"SW2", Fluct::Pulse, 1};
constexpr Model kSW4{"SW4", Fluct::Pulse, 2};

// x argument of pd_nci for equal per-dwell R-bar: X-bar = k R-bar (scan, SW0), R-bar (pulse).
double x_arg(const Model& md, std::int64_t k, double rbar) {
  return md.f == Fluct::Pulse ? rbar : static_cast<double>(k) * rbar;
}

}  // namespace

TEST_CASE("TV-EXE-009 NCI Pd, Pfa = 1e-6, abs 1e-13", "[num][N5][TV-EXE-009]") {
  struct Row {
    Model md;
    std::int64_t k;
    double pd10, pd20;
  };
  const Row rows[] = {
      {kSW0, 1, 0.24804927573644275, 1.0},
      {kSW0, 2, 0.7871358777894357, 1.0},
      {kSW0, 5, 0.9998908192436844, 1.0},
      {kSW1, 1, 0.2848035868435803, 0.8721557721439984},
      {kSW1, 2, 0.47430886948426665, 0.9249279578544919},
      {kSW1, 5, 0.6837033652376217, 0.9619647248305687},
      {kSW3, 1, 0.2918820910828369, 0.9652566475339911},
      {kSW3, 2, 0.5521088104243749, 0.987763704386024},
      {kSW3, 5, 0.813624744011294, 0.9968411222892758},
      {kSW2, 5, 0.9348424787996548, 0.999995381642751},
      {kSW4, 2, 0.6215291075937436, 0.9994534615942826},
      {kSW4, 5, 0.9784192612832533, 0.9999999996133048},
  };
  double worst = 0.0;
  for (const Row& r : rows) {
    const double e = eta_k(r.k, 1e-6);
    for (const auto& [rbar, expect] : {std::pair{10.0, r.pd10}, std::pair{100.0, r.pd20}}) {
      INFO(r.md.name << " k = " << r.k << " Rbar = " << rbar);
      const auto pd = sim::num::pd_nci(r.k, e, r.md.f, r.md.m, x_arg(r.md, r.k, rbar));
      REQUIRE(pd.status == Status::Ok);
      CHECK(std::fabs(pd.pd - expect) <= 1e-13);
      worst = std::fabs(pd.pd - expect) > worst ? std::fabs(pd.pd - expect) : worst;
      // the per-dwell interface (sum of R-bar_i) gives the same result within the tolerance
      const std::vector<double> dw(static_cast<std::size_t>(r.k), rbar);
      const auto pd2 = sim::num::pd_nci_dwells(e, r.md.f, r.md.m, dw);
      REQUIRE(pd2.status == Status::Ok);
      CHECK(std::fabs(pd2.pd - expect) <= 1e-13);
    }
  }
  INFO("largest |Pd - TV| = " << worst);
  CHECK(worst <= 1e-13);
}

TEST_CASE("TV-EXE-010 BLAIR-OR scan Pd (abs 1e-13) and N_tr (exact)", "[num][N5][TV-EXE-010]") {
  struct Row {
    Model md;
    std::int64_t k;
    std::int64_t n_tr;
    double pd10, pd20;
  };
  const Row rows[] = {
      {kSW1, 2, 80, 0.36114301743886734, 0.897586163612866},
      {kSW1, 5, 136, 0.4576695210224895, 0.9219537711742264},
      {kSW3, 2, 80, 0.39521904632089755, 0.9777049382775248},
      {kSW3, 5, 136, 0.5298186295987395, 0.9870495058292691},
  };
  const double eta = -std::log(1e-6);
  for (const Row& r : rows) {
    INFO(r.md.name << " k = " << r.k);
    sim::num::DTable t;
    REQUIRE(sim::num::build_d_table(r.k, eta, t) == Status::Ok);
    CHECK(t.n1 == 61);  // [D] 3.10.5: N_1 = 61 at Pfa = 1e-6
    CHECK(t.n_tr() == r.n_tr);
    const auto p10 = sim::num::pd_blairor_scan(t, r.md.m, 10.0);
    const auto p20 = sim::num::pd_blairor_scan(t, r.md.m, 100.0);
    REQUIRE(p10.status == Status::Ok);
    CHECK(std::fabs(p10.pd - r.pd10) <= 1e-13);
    CHECK(std::fabs(p20.pd - r.pd20) <= 1e-13);
  }
}

TEST_CASE("N5 D table: N_tr of the other k, D non-increasing", "[num][N5]") {
  // N_tr for k = 1, 3, 6 at Pfa = 1e-6 and k = 6 at 1e-12 from the 3.10.5 rules run in the generation
  // environment (independent Python calculation, CH03 3.10.5); the spec states only k = 2 and k = 5.
  const double eta6 = -std::log(1e-6);
  const std::int64_t expect[7] = {0, 56, 80, 100, 0, 136, 152};
  for (const std::int64_t k : {1, 3, 6}) {
    sim::num::DTable t;
    REQUIRE(sim::num::build_d_table(k, eta6, t) == Status::Ok);
    CHECK(t.n_tr() == expect[k]);
  }
  sim::num::DTable t12;
  REQUIRE(sim::num::build_d_table(6, -std::log(1e-12), t12) == Status::Ok);
  CHECK(t12.n1 == 90);
  CHECK(t12.n_tr() == 261);
  sim::num::DTable t5;
  REQUIRE(sim::num::build_d_table(5, eta6, t5) == Status::Ok);
  for (std::size_t i = 1; i < t5.d.size(); ++i) CHECK(t5.d[i] <= t5.d[i - 1] * (1.0 + 1e-12));
  CHECK(sim::num::build_d_table(0, eta6, t5) == Status::OutOfDomain);
  CHECK(sim::num::build_d_table(2, 701.0, t5) == Status::OutOfDomain);
}

TEST_CASE("N5 closed forms: SW3 k = 1, SW1, SW2, SW2 = SW3 at k = 2", "[num][N5]") {
  const double e1 = -std::log(1e-6);
  for (const double rbar : {1.0, 10.0, 19.952623149688797, 100.0}) {
    INFO("Rbar = " << rbar);
    // SW3, k = 1: (1 + (eta R/2) / (1 + R/2)^2) e^{-eta / (1 + R/2)}, spec: within 6.4e-16
    const double h = 1.0 + rbar / 2.0;
    const double sw3 = (1.0 + (e1 * rbar / 2.0) / (h * h)) * std::exp(-e1 / h);
    CHECK(std::fabs(sim::num::pd_nci(1, e1, Fluct::Scan, 2, rbar).pd - sw3) <= 1e-15);
    // SW1, k = 1: e^{-eta_1 / (1 + R)}
    CHECK(std::fabs(sim::num::pd_nci(1, e1, Fluct::Scan, 1, rbar).pd - std::exp(-e1 / (1.0 + rbar))) <= 1e-15);
    for (const std::int64_t k : {2, 5}) {
      const double ek = eta_k(k, 1e-6);
      const double kr = static_cast<double>(k) * rbar;
      const double bb = 1.0 + 1.0 / kr;
      const double sw1 = 1.0 - sim::num::p_lower(k - 1, ek).value +
                         std::pow(bb, static_cast<double>(k - 1)) * sim::num::p_lower(k - 1, ek / bb).value *
                             std::exp(-ek / (1.0 + kr));
      CHECK(std::fabs(sim::num::pd_nci(k, ek, Fluct::Scan, 1, kr).pd - sw1) <= 1e-15);
      // SW2: Pd = Q(k, eta_k / (1 + R))
      const double sw2 = std::exp(sim::num::ln_q_parts(k, ek / (1.0 + rbar)).ln_q);
      CHECK(std::fabs(sim::num::pd_nci(k, ek, Fluct::Pulse, 1, rbar).pd - sw2) <= 1e-15);
    }
    const double e2 = eta_k(2, 1e-6);
    CHECK(std::fabs(sim::num::pd_nci(2, e2, Fluct::Pulse, 1, rbar).pd -
                    sim::num::pd_nci(2, e2, Fluct::Scan, 2, 2.0 * rbar).pd) <= 1e-15);
  }
}

TEST_CASE("N5: SW0 X-bar > 700 rule and the binary64 Pd = 1 thresholds", "[num][N5]") {
  const double e1 = -std::log(1e-6);
  const auto cut = sim::num::pd_nci(1, e1, Fluct::None, 1, 700.5);
  CHECK(cut.pd == 1.0);
  CHECK(cut.terms == 0);
  CHECK(sim::num::pd_nci(1, e1, Fluct::None, 1, 700.0).status == Status::Ok);
  CHECK(sim::num::miss_one_dwell(e1, Fluct::None, 1, 700.5).miss == 0.0);  // BLAIR-OR mu_0 = 0
  struct Th {
    std::int64_t k;
    double eta;
    double below, at;  // threshold printed to 4 decimals: 91.0104, 144.1449, 151.7033
  };
  const Th th[] = {{1, e1, 91.0103, 91.0105},
                   {6, 41.60970307872526, 144.1448, 144.1450},
                   {1, 42.0, 151.7032, 151.7034}};
  for (const Th& t : th) {
    INFO("k = " << t.k << ", eta = " << t.eta);
    CHECK(sim::num::pd_nci(t.k, t.eta, Fluct::None, 1, t.below).pd < 1.0);
    CHECK(sim::num::pd_nci(t.k, t.eta, Fluct::None, 1, t.at).pd == 1.0);
    // every 0.1 step from the threshold to 700 gives 1.0
    int not_one = 0;
    for (int i = 0;; ++i) {
      const double x = t.at + 0.1 * i;
      if (x > 700.0) break;
      if (sim::num::pd_nci(t.k, t.eta, Fluct::None, 1, x).pd != 1.0) ++not_one;
    }
    CHECK(not_one == 0);
  }
}

TEST_CASE("N5 BLAIR-OR product forms and consistency with NCI at k = 1", "[num][N5]") {
  const double e1 = -std::log(1e-6);
  for (const double rbar : {3.0, 10.0, 31.6}) {
    const double one[1] = {rbar};
    // k = 1: BLAIR-OR SW0 is the NCI SW0 series
    CHECK(bits(sim::num::pd_blairor_product(e1, Fluct::None, 1, one).pd) ==
          bits(sim::num::pd_nci(1, e1, Fluct::None, 1, rbar).pd));
    // k = 1 scan via the D table equals the NCI scan series up to the truncation (< 1e-17)
    sim::num::DTable t1;
    REQUIRE(sim::num::build_d_table(1, e1, t1) == Status::Ok);
    CHECK(std::fabs(sim::num::pd_blairor_scan(t1, 1, rbar).pd - sim::num::pd_nci(1, e1, Fluct::Scan, 1, rbar).pd) <=
          1e-16);
  }
  // product over dwells: independent dwells with SW0
  const double r3[3] = {5.0, 10.0, 20.0};
  double miss = 1.0;
  for (const double r : r3) miss = miss * sim::num::miss_one_dwell(e1, Fluct::None, 1, r).miss;
  const auto p = sim::num::pd_blairor_product(e1, Fluct::None, 1, r3);
  REQUIRE(p.status == Status::Ok);
  CHECK(bits(p.pd) == bits(1.0 - miss));
  // scan is not a product form; pulse NCI needs equal R-bar
  CHECK(sim::num::pd_blairor_product(e1, Fluct::Scan, 1, r3).status == Status::OutOfDomain);
  CHECK(sim::num::pd_nci_dwells(e1, Fluct::Pulse, 1, r3).status == Status::OutOfDomain);
  CHECK(sim::num::pd_nci(1, 701.0, Fluct::None, 1, 1.0).status == Status::OutOfDomain);
  CHECK(sim::num::pd_nci(1, e1, Fluct::Scan, 0, 1.0).status == Status::OutOfDomain);
}

TEST_CASE("N5: the shape domain is m in {1, 2} (SW1 - SW4)", "[num][N5]") {
  const double e1 = -std::log(1e-6);
  const double dw[3] = {7.0, 7.0, 7.0};
  sim::num::DTable t3;
  REQUIRE(sim::num::build_d_table(3, e1, t3) == Status::Ok);
  for (const std::int64_t bad : {std::int64_t{0}, std::int64_t{3}, std::int64_t{-1}}) {
    INFO("m = " << bad);
    CHECK(sim::num::pd_nci(1, e1, Fluct::Scan, bad, 10.0).status == Status::OutOfDomain);
    CHECK(sim::num::pd_nci(2, e1, Fluct::Pulse, bad, 10.0).status == Status::OutOfDomain);
    CHECK(sim::num::pd_nci_dwells(e1, Fluct::Scan, bad, dw).status == Status::OutOfDomain);
    CHECK(sim::num::miss_one_dwell(e1, Fluct::Pulse, bad, 10.0).status == Status::OutOfDomain);
    CHECK(sim::num::pd_blairor_product(e1, Fluct::Pulse, bad, dw).status == Status::OutOfDomain);
    CHECK(sim::num::pd_blairor_scan(t3, bad, 10.0).status == Status::OutOfDomain);
  }
  // SW0 does not read m
  CHECK(bits(sim::num::pd_nci(1, e1, Fluct::None, 0, 10.0).pd) ==
        bits(sim::num::pd_nci(1, e1, Fluct::None, 1, 10.0).pd));
}
