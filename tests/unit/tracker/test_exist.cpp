// SPDX-License-Identifier: MIT
// CH07 7.14.1 TV-TRK-009 (misses to deletion, false-deletion probability), TV-TRK-010 (trajectory), TV-TRK-011
// (lambda derivation and bound), and the EQ-07-047 approximation against the exact K.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "control/trackmgmt/existence.hpp"
#include "exist_calc.hpp"
#include "tracker_test_util.hpp"

using namespace sim;
using namespace sim::control;

namespace {

// Probability that a run of >= K consecutive misses occurs within floor(D/dt) independent looks with detection
// probability q (dynamic programming over the current run length), as TV-TRK-009 defines it.
double pfd_dp(double q, double dt, double d, std::int64_t k) {
  const std::int64_t n = static_cast<std::int64_t>(std::floor(d / dt + 1e-9));
  std::vector<double> st(static_cast<std::size_t>(k + 1), 0.0);
  st[0] = 1.0;
  for (std::int64_t i = 0; i < n; ++i) {
    std::vector<double> ns(static_cast<std::size_t>(k + 1), 0.0);
    ns[static_cast<std::size_t>(k)] = st[static_cast<std::size_t>(k)];
    for (std::int64_t c = 0; c < k; ++c) {
      ns[0] += st[static_cast<std::size_t>(c)] * q;
      ns[static_cast<std::size_t>(c + 1)] += st[static_cast<std::size_t>(c)] * (1.0 - q);
    }
    st = ns;
  }
  return st[static_cast<std::size_t>(k)];
}

const double kPd[7] = {0.5, 0.6, 0.7, 0.8, 0.9, 0.95, 0.99};
const double kDt[5] = {0.1, 0.25, 0.5, 1.0, 2.0};
const int kK[7][5] = {{17, 16, 15, 14, 13}, {13, 12, 12, 11, 10}, {10, 10, 9, 8, 8}, {8, 7, 7, 7, 6},
                      {6, 5, 5, 5, 5},      {5, 4, 4, 4, 4},      {4, 3, 3, 3, 3}};
const double kPfd[7][5] = {{0.795, 0.623, 0.607, 0.582, 0.542}, {0.862, 0.842, 0.416, 0.500, 0.589},
                           {0.919, 0.366, 0.590, 0.944, 0.455}, {0.496, 0.948, 0.472, 0.232, 0.546},
                           {0.268, 0.977, 0.487, 0.241, 0.118}, {0.126, 0.842, 0.420, 0.209, 0.103},
                           {0.028, 0.553, 0.276, 0.137, 0.068}};

}  // namespace

TEST_CASE("TV-TRK-009 misses to deletion and false-deletion probability", "[tracker][TV-TRK-009]") {
  const ExistParams ep{5e-4, 0.1};
  for (int i = 0; i < 7; ++i) {
    for (int j = 0; j < 5; ++j) {
      const double q = kPd[i] * 0.99;
      const std::int64_t k = tt::misses_to_delete(q, kDt[j], ep);
      INFO("P_D " << kPd[i] << " dt " << kDt[j]);
      CHECK(k == kK[i][j]);
      CHECK(std::fabs(pfd_dp(q, kDt[j], 180.0, k) - kPfd[i][j] / 100.0) <= 1e-5);
      CHECK(tt::misses_to_delete_approx(q, kDt[j], ep) == kK[i][j]);  // EQ-07-047 matches all 35 cells (7.8.3)
    }
  }
  // Comparison column: fixed K = 6, P_G = 1.
  const double c07[5] = {60.1, 30.7, 16.6, 8.59, 4.28};
  const double c06[5] = {98.9, 83.3, 58.9, 35.5, 19.3};
  for (int j = 0; j < 5; ++j) {
    CHECK(std::fabs(100.0 * pfd_dp(0.7, kDt[j], 180.0, 6) - c07[j]) <= (j == 3 || j == 4 ? 5e-3 : 5e-2));
    CHECK(std::fabs(100.0 * pfd_dp(0.6, kDt[j], 180.0, 6) - c06[j]) <= 5e-2);
  }
}

TEST_CASE("TV-TRK-010 existence trajectory", "[tracker][TV-TRK-010]") {
  const ExistParams ep{5e-4, 0.1};
  const double ex[8][2] = {{0.999749968741, 0.998799069976},   {0.998549338988, 0.993063980502},
                           {0.992815683466, 0.966379721792},   {0.966138096654, 0.855795497515},
                           {0.855581521890, 0.552023291247},   {0.551885268169, 0.203927403243},
                           {0.203876415017, 0.0505721923215},  {0.0505595476927, 0.0109550612083}};
  double p = exist_hit_fa_off();
  Time tp = 0;
  int deleted_at = 0;
  for (int i = 0; i < 8; ++i) {
    p = exist_propagate(p, tp, tp + 500000, ep);
    CHECK(tt::rel(p, ex[i][0]) <= 1e-10);
    p = exist_miss(p, 0.8 * 0.99);
    CHECK(tt::rel(p, ex[i][1]) <= 1e-10);
    if (deleted_at == 0 && p < 0.1) deleted_at = i + 1;
  }
  CHECK(deleted_at == 7);
}

TEST_CASE("TV-TRK-011 lambda derivation and bound", "[tracker][TV-TRK-011]") {
  const double lam = tt::lambda_from_life(0.01, 180.0, 0.1);
  CHECK(tt::rel(lam, 5.000e-4) <= 1e-12);
  const double bound = tt::false_deletion_bound(lam, 180.0, 0.1);
  CHECK(tt::rel(bound, 0.01) <= 1e-12);
  const ExistParams ep{lam, 0.1};
  double mx = 0.0;
  for (int i = 0; i < 7; ++i)
    for (int j = 0; j < 5; ++j) {
      const double q = kPd[i] * 0.99;
      const double v = pfd_dp(q, kDt[j], 180.0, tt::misses_to_delete(q, kDt[j], ep));
      CHECK(v < bound);
      mx = std::max(mx, v);
    }
  CHECK(std::fabs(100.0 * mx - 0.977) <= 5e-4);
}

TEST_CASE("EQ-07-041 no backward propagation, EQ-07-045 range", "[tracker][MDL-TRK-EXIST-v1]") {
  const ExistParams ep{5e-4, 0.1};
  Time tp = 1000000;
  CHECK(exist_propagate(0.5, tp, 900000, ep) == 0.5);
  CHECK(tp == 1000000);
  // epsilon_p is the internal constant track_mgmt.exist.p_clamp = 1e-12 (7.8.4).
  CHECK(kExistPClamp == 1e-12);
  CHECK(exist_clamp(1.0) == 1.0 - 1e-12);
  CHECK(exist_clamp(0.0) == 1e-12);
  // EQ-07-044 with no detection in the gate (Dbar = 1 - P_D P_G) equals the miss update EQ-07-042.
  const double pm = 0.95;
  CHECK(tt::rel(exist_hit_fa_on(pm, 1.0 - 0.8 * 0.99), exist_miss(pm, 0.8 * 0.99)) <= 1e-15);
}
