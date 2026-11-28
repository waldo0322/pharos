// SPDX-License-Identifier: MIT
// INF-NUM-v1 N4 ETA (CH03 3.10.4): TV-EXE-008, the P(m, x) pseudocode and Q^-1(k, u p0). The BLAIR-OR rows of
// REQ-EXE-032 (-ln P_fa for every k) are the threshold table of the rrm unit (tests/unit/rrm, EQ-08-028).
#include <cmath>
#include <cstdint>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "core/num/gammainv.hpp"
#include "core/num/params.hpp"
#include "num_test_util.hpp"

using numtest::bits;
using sim::num::Status;

namespace {

struct EtaRow {
  double pfa;
  double eta[6];
};
const EtaRow kTv008[] = {
    {1e-4, {9.210340371976182, 11.756371222495419, 13.928170618006957, 15.913814000631158, 17.782006970976052,
            19.567201940974755}},
    {1e-5, {11.512925464970229, 14.236627712003017, 16.5535284084145, 18.665796822211107, 20.64807898438011,
            22.53807326208007}},
    {1e-6, {13.815510557964274, 16.68842079085992, 19.129168188604844, 21.350456963272137, 23.431523423392193,
            25.412626069437223}},
    {1e-8, {18.420680743952367, 21.53578524506429, 24.181313767666378, 26.584739102269623, 28.831980813099847,
            30.96711597330626}},
    {1e-12, {27.631021115928547, 31.09987319576915, 34.05237419007569, 36.73300953308175, 39.235823281419236,
             41.60970307872526}},
};

}  // namespace

TEST_CASE("TV-EXE-008 eta_k table, relative 4e-16, at most 5 iterations", "[num][N4][TV-EXE-008]") {
  int bit_equal = 0;
  for (const EtaRow& row : kTv008) {
    for (int k = 1; k <= 6; ++k) {
      INFO("Pfa = " << row.pfa << ", k = " << k);
      const auto r = sim::num::q_inverse(k, row.pfa);
      REQUIRE(r.status == Status::Ok);
      const double expect = row.eta[k - 1];
      CHECK(numtest::rel_diff(r.eta, expect) <= 4e-16);
      CHECK(r.iterations <= 5);
      if (bits(r.eta) == bits(expect)) ++bit_equal;
      if (k == 1) {
        CHECK(r.iterations == 0);                       // g(-ln Pfa) = 0 exactly for k = 1
        CHECK(bits(r.eta) == bits(-std::log(row.pfa)));  // eta_1 = -ln Pfa
      }
    }
  }
  INFO("cells bit-equal to the table: " << bit_equal << " of 30");
  CHECK_NOFAIL(bit_equal == 30);
}

TEST_CASE("N4: Q^-1(k, u p0) of MDL-RAD-FA-v1 is inverted to ln Q accuracy", "[num][N4]") {
  for (int k = 1; k <= 6; ++k) {
    for (const double pfa : {1e-2, 1e-6, 1e-12}) {
      const auto e = sim::num::q_inverse(k, pfa);
      REQUIRE(e.status == Status::Ok);
      const double p0 = std::exp(sim::num::ln_q_parts(k, e.eta).ln_q);
      for (const double u : {1.0, 0.5, 1e-3, 0x1p-52}) {
        const double y = u * p0;
        if (!(y < 1.0) || (k >= 2 && !(y <= sim::num::kEtaYMaxMulti))) continue;  // domain of 3.10.4
        INFO("k = " << k << ", Pfa = " << pfa << ", u = " << u);
        const auto r = sim::num::q_inverse(k, y);
        REQUIRE(r.status == Status::Ok);
        CHECK(r.iterations <= 8);  // [D] 3.10.4: at most 8 iterations in the random set
        const double g = sim::num::ln_q_parts(k, r.eta).ln_q - std::log(y);
        CHECK(std::fabs(g) <= 1e-13);
      }
    }
  }
}

TEST_CASE("N4: the convergence test comes before the bracket test", "[num][N4]") {
  // Inputs inside the domain of 3.10.4 (k = 5, y <= 1e-2) on which the order of the two tests of EQ-03-034
  // shows (values of the pseudocode in an independent Python implementation, random y = u p0 as in 3.10.4).
  // With the bracket test first the first input needs 9 iterations and ends 1 ulp higher, the second needs 14.
  struct Row {
    std::int64_t k;
    double y;
    double eta;
    std::int64_t iterations;
  };
  const Row rows[] = {{5, 0x1.7ebc9ea442361p-12, 0x1.01edf82b1a5ddp+4, 5},
                      {5, 0x1.83d2c5a9a627cp-12, 0x1.01a7a35517918p+4, 5}};
  for (const Row& r : rows) {
    INFO("k = " << r.k << ", y = " << r.y);
    const auto e = sim::num::q_inverse(r.k, r.y);
    REQUIRE(e.status == Status::Ok);
    CHECK(e.iterations == r.iterations);
    CHECK(numtest::rel_diff(e.eta, r.eta) <= 4e-16);
    CHECK_NOFAIL(bits(e.eta) == bits(r.eta));
  }
}

TEST_CASE("N4: the domain of y is (0, 1e-2] for k >= 2 and (0, 1) for k = 1 (3.10.4)", "[num][N4]") {
  // Close to 1 the procedure cannot converge for k >= 2 (-x + log(S) cancels), so the domain stops at 1e-2.
  CHECK(sim::num::q_inverse(2, 1.0 - 0x1p-18).status == Status::OutOfDomain);
  CHECK(sim::num::q_inverse(6, std::nextafter(1e-2, 1.0)).status == Status::OutOfDomain);
  for (std::int64_t k = 2; k <= 6; ++k) {
    INFO("k = " << k);
    const auto e = sim::num::q_inverse(k, 1e-2);
    REQUIRE(e.status == Status::Ok);
    CHECK(e.iterations <= 10);
  }
  CHECK(std::string_view(sim::num::rule_token(Status::NoConvergence)) == "NUM_ETA_ITER");
  // k = 1 is exact up to y < 1
  const auto e1 = sim::num::q_inverse(1, 1.0 - 0x1p-18);
  REQUIRE(e1.status == Status::Ok);
  CHECK(bits(e1.eta) == bits(-std::log(1.0 - 0x1p-18)));
}

TEST_CASE("N4: domain of q_inverse and p_lower", "[num][N4]") {
  CHECK(sim::num::q_inverse(0, 1e-6).status == Status::OutOfDomain);
  CHECK(sim::num::q_inverse(2, 0.0).status == Status::OutOfDomain);
  CHECK(sim::num::q_inverse(2, 1.0).status == Status::OutOfDomain);
  CHECK(sim::num::q_inverse(2, std::nan("")).status == Status::OutOfDomain);
  CHECK(sim::num::p_lower(0, 1.0).status == Status::OutOfDomain);
  CHECK(sim::num::p_lower(1, -1.0).status == Status::OutOfDomain);
  CHECK(sim::num::p_lower(1, 700.5).status == Status::OutOfDomain);
  CHECK(sim::num::p_lower(1, 700.0).status == Status::Ok);
  CHECK(sim::num::p_lower(3, 0.0).value == 0.0);
}

TEST_CASE("N4: P(m, x) pseudocode against the CH03 reference procedure and P + Q = 1", "[num][N4]") {
  struct Row {
    std::int64_t m;
    double x;
    double p;
  };
  // Values of the 3.10.4 pseudocode run in the generation environment (tv_num.py / vf_num.py code).
  const Row rows[] = {
      {1, 13.815510557964274, 0x1.ffffde7210be4p-1},
      {3, 2.5, 0x1.d322a79094ba1p-2},
      {6, 41.60970307872526, 0x1.fffffffffdcd4p-1},
      {50, 13.8, 0x1.959f0b25d44eap-45},
      {10, 700.0, 0x1.0000000000004p+0},  // [record] rounds above 1 at the domain edge
  };
  for (const Row& r : rows) {
    INFO("m = " << r.m << ", x = " << r.x);
    const auto p = sim::num::p_lower(r.m, r.x);
    REQUIRE(p.status == Status::Ok);
    CHECK(numtest::rel_diff(p.value, r.p) <= 1e-15);
    CHECK_NOFAIL(bits(p.value) == bits(r.p));  // exp() is an approximate function
  }
  for (int m = 1; m <= 8; ++m) {
    for (const double x : {0.5, 3.0, 9.0, 20.0}) {
      const double q = std::exp(sim::num::ln_q_parts(m, x).ln_q);
      // Q = exp(ln Q) carries the rounding of exp and log, so the sum is 1 within a few ulp.
      CHECK(std::fabs(sim::num::p_lower(m, x).value + q - 1.0) <= 2e-15);
    }
  }
}
