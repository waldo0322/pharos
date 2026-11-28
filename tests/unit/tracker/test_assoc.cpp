// SPDX-License-Identifier: MIT
// CH07 7.14.1 TV-TRK-008 (GNN, MAHAL), TV-TRK-027 (MAHAL-LOGDET) and the REQ-TRK-012 random-matrix check
// against exhaustive search (TST-TRK-012, reduced count).
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/rng.hpp>

#include "control/tracker/association.hpp"
#include "control/tracker/gate.hpp"
#include "core/linalg/linalg.hpp"
#include "core/rng/key.hpp"
#include "tracker_test_util.hpp"

using namespace sim;
using namespace sim::control;

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

GateMatrix gm_of(const std::vector<std::vector<double>>& d2) {
  GateMatrix g{};
  g.n_t = static_cast<int>(d2.size());
  g.n_d = static_cast<int>(d2.front().size());
  for (const auto& row : d2)
    for (const double v : row) {
      g.d2.push_back(v);
      g.logdet.push_back(0.0);
    }
  return g;
}

// Exhaustive minimum of EQ-07-034's total (gated pairs + c0 per unassigned track and detection).
double brute(const GateMatrix& g, double gamma3, double c0) {
  const int nt = g.n_t;
  const int nd = g.n_d;
  double best = kInf;
  std::vector<int> assign(static_cast<std::size_t>(nt), -1);
  std::vector<bool> used(static_cast<std::size_t>(nd), false);
  auto rec = [&](auto&& self, int i, double cost, int pairs) -> void {
    if (i == nt) {
      const double tot = cost + c0 * static_cast<double>(nt - pairs) + c0 * static_cast<double>(nd - pairs);
      best = std::min(best, tot);
      return;
    }
    self(self, i + 1, cost, pairs);
    for (int j = 0; j < nd; ++j) {
      if (used[static_cast<std::size_t>(j)] || !(g.d2_at(i, j) <= gamma3)) continue;
      used[static_cast<std::size_t>(j)] = true;
      self(self, i + 1, cost + g.d2_at(i, j), pairs + 1);
      used[static_cast<std::size_t>(j)] = false;
    }
  };
  rec(rec, 0, 0.0, 0);
  return best;
}

// gnn_assign with fresh storage.
GnnResult assign(const GateMatrix& g, double gamma3, AssocCost cost, GnnWork& w) {
  GnnResult r{};
  gnn_assign(g, gamma3, cost, 0.5, w, r);
  return r;
}

}  // namespace

TEST_CASE("TV-TRK-008 GNN assignment (MAHAL)", "[tracker][TV-TRK-008]") {
  const double g3 = 11.3448667301;
  struct Case {
    std::vector<std::vector<double>> d2;
    std::vector<GnnPair> pairs;
    double cost;
  };
  const std::vector<std::vector<double>> f = {{5.046, 9.545, 15.202, 5.062, 15.086, 4.189},
                                              {2.726, 13.656, 15.036, 2.893, 12.066, 4.191},
                                              {14.846, 15.183, 8.425, 13.347, 14.793, 5.879},
                                              {3.168, 12.827, 3.433, 12.840, 14.751, 6.995},
                                              {15.557, 13.900, 7.380, 15.832, 0.675, 2.601}};
  const std::vector<Case> cases = {
      {{{2, 5}, {1, 9}}, {{0, 1}, {1, 0}}, 6.0},
      {{{3, kInf}, {kInf, 12}, {4, 1.5}}, {{0, 0}, {2, 1}}, 10.172433},
      {{{2, 2}, {2, 2}}, {{0, 0}, {1, 1}}, 4.0},
      {{{10}}, {{0, 0}}, 10.0},
      {{{11.3}}, {{0, 0}}, 11.3},
      {{{11.35}}, {}, 11.344867},
      {{{7, 0.5, 3}}, {{0, 1}}, 11.844867},
      {{{0.5, 0.6}, {0.6, 11}}, {{0, 1}, {1, 0}}, 1.2},
      {f, {{0, 3}, {1, 0}, {2, 5}, {3, 2}, {4, 4}}, 23.447433}};
  GnnWork w;
  for (const Case& c : cases) {
    const GateMatrix g = gm_of(c.d2);
    const GnnResult r = assign(g, g3, AssocCost::MAHAL, w);
    REQUIRE(r.status == num::Status::Ok);
    REQUIRE(r.pairs.size() == c.pairs.size());
    for (std::size_t q = 0; q < c.pairs.size(); ++q) {
      CHECK(r.pairs[q].track == c.pairs[q].track);
      CHECK(r.pairs[q].det == c.pairs[q].det);
    }
    // Total cost: the table counts c0 = gamma3/2 per unassigned track and per unassigned detection. Without any
    // gated entry no association is made (7.6.4), so case D3 is checked with the two unassigned costs directly.
    const double total = r.any_gated ? r.total_cost : 2.0 * (0.5 * g3);
    CHECK(std::fabs(total - c.cost) <= 5e-7);
  }
}

TEST_CASE("TV-TRK-027 GNN cost MAHAL-LOGDET", "[tracker][TV-TRK-027]") {
  const double g3 = 11.3448667301;
  const Vec<3> z{{100010.0, 0.3036, 0.0505}};
  const Mat<3, 3> r = meas_cov(26.0, 1.5e-3, 1.5e-3, 0.0);
  const Vec<3> za{{100000.0, 0.300, 0.050}};
  const Vec<3> zb{{100060.0, 0.305, 0.050}};
  Mat<3, 3> sa = r;
  sa.m[0][0] += 20.0 * 20.0;
  sa.m[1][1] += 1e-3 * 1e-3;
  sa.m[2][2] += 1e-3 * 1e-3;
  Mat<3, 3> sb = r;
  sb.m[0][0] += 300.0 * 300.0;
  sb.m[1][1] += 10e-3 * 10e-3;
  sb.m[2][2] += 10e-3 * 10e-3;
  const GateEval ga = gate_eval_s(z, za, sa);
  const GateEval gb = gate_eval_s(z, zb, sb);
  CHECK(tt::rel(ga.d2, 4.1575521876) <= 1e-9);
  CHECK(tt::rel(gb.d2, 0.0491843832) <= 1e-9);
  Mat<3, 3> lr{};
  REQUIRE(linalg::cholesky(r, lr) == num::Status::Ok);
  const double la = logdet_ratio(ga.l, lr);
  const double lb = logdet_ratio(gb.l, lr);
  CHECK(tt::rel(la, 1.2002622249) <= 1e-9);
  CHECK(tt::rel(lb, 12.5318360739) <= 1e-9);
  GateMatrix g{};
  g.n_t = 2;
  g.n_d = 1;
  g.d2 = {ga.d2, gb.d2};
  g.logdet = {la, lb};
  GnnWork w;
  const GnnResult m = assign(g, g3, AssocCost::MAHAL, w);
  REQUIRE(m.pairs.size() == 1);
  CHECK(m.pairs[0].track == 1);  // B
  CHECK(tt::rel(m.c0, 5.67243336505) <= 1e-9);
  CHECK(tt::rel(m.total_cost, 5.7216177482) <= 1e-9);
  const GnnResult l = assign(g, g3, AssocCost::MAHAL_LOGDET, w);
  REQUIRE(l.pairs.size() == 1);
  CHECK(l.pairs[0].track == 0);  // A
  CHECK(tt::rel(l.l_max, 12.5318360739) <= 1e-9);
  CHECK(tt::rel(l.c0, 11.9383514020) <= 1e-9);
  CHECK(tt::rel(l.total_cost, 17.2961658145) <= 1e-9);
}

TEST_CASE("CH07 7.6.2: the MAHAL-LOGDET term when a determinant product or the quotient is zero or not finite",
          "[tracker]") {
  // A diagonal matrix is its own lower Cholesky factor; diag(a, b, c) has the log determinant 2 (ln a + ln b + ln c).
  const auto diag = [](double a, double b, double c) {
    Mat<3, 3> m{};
    m.m[0][0] = a;
    m.m[1][1] = b;
    m.m[2][2] = c;
    return m;
  };
  const double ln10 = std::log(10.0);
  // S_g = R = diag(1e200, 1e200, 1e200): L = diag(1e100, 1e100, 1e100), both products 1e600 overflow to inf and
  // inf / inf is NaN; the log determinants are equal, the term is 0.
  const Mat<3, 3> big = diag(1e100, 1e100, 1e100);
  CHECK(logdet_ratio(big, big) == 0.0);
  const Mat<3, 3> one = diag(1.0, 1.0, 1.0);
  // |S| product zero: (1e-200)^2 underflows to 0. ln|S| - ln|R| = 2 ln 1e-200 = -400 ln 10.
  const double zero_product = logdet_ratio(diag(1e-200, 1.0, 1.0), one);
  CHECK(std::isfinite(zero_product));
  CHECK(tt::rel(zero_product, -400.0 * ln10) <= 1e-14);
  // |S| product not finite: (1e160)^2 = 1e320 overflows. 2 ln 1e160 = 320 ln 10.
  const double inf_product = logdet_ratio(diag(1e160, 1.0, 1.0), one);
  CHECK(std::isfinite(inf_product));
  CHECK(tt::rel(inf_product, 320.0 * ln10) <= 1e-14);
  // Both products representable (1e-200 and 1e200), the quotient 1e-400 underflows to 0: 2 ln 1e-100 - 2 ln 1e100.
  const double zero_quotient = logdet_ratio(diag(1e-100, 1.0, 1.0), diag(1e100, 1.0, 1.0));
  CHECK(std::isfinite(zero_quotient));
  CHECK(tt::rel(zero_quotient, -400.0 * ln10) <= 1e-14);
  // The quotient 1e400 overflows: 2 ln 1e100 - 2 ln 1e-100.
  const double inf_quotient = logdet_ratio(diag(1e100, 1.0, 1.0), diag(1e-100, 1.0, 1.0));
  CHECK(std::isfinite(inf_quotient));
  CHECK(tt::rel(inf_quotient, 400.0 * ln10) <= 1e-14);
  // Representable products and quotient keep ln(prod_S / prod_R): |S| = (2 * 3 * 5)^2 = 900, |R| = 1.
  CHECK(logdet_ratio(diag(2.0, 3.0, 5.0), one) == std::log(900.0));
}

TEST_CASE("REQ-TRK-012 GNN total cost equals exhaustive search", "[tracker][TST-TRK-012]") {
  // CH14 14.3.6 (c) gives 10 000 matrices of 1-8 x 1-8; 2000 matrices of 1-6 x 1-6 keep the run short here.
  rng::Stream s(rng::derive_key(12, 0, rng::Purpose::Test, 7012, 0));
  const double g3 = 11.3448667301;
  GnnWork w;
  int mismatches = 0;
  for (int rep = 0; rep < 2000; ++rep) {
    GateMatrix g{};
    g.n_t = static_cast<int>(s.uniform_int(1, 6));
    g.n_d = static_cast<int>(s.uniform_int(1, 6));
    for (int k = 0; k < g.n_t * g.n_d; ++k) {
      double v = s.uniform(0.0, 16.0);
      if (s.uniform01() < 0.3) v = std::floor(v);  // integer ties
      g.d2.push_back(v);
      g.logdet.push_back(0.0);
    }
    const GnnResult r = assign(g, g3, AssocCost::MAHAL, w);
    const double best = brute(g, g3, 0.5 * g3);
    const double got = r.any_gated ? r.total_cost : static_cast<double>(g.n_t + g.n_d) * 0.5 * g3;
    if (std::fabs(got - best) > 1e-9) ++mismatches;
  }
  CHECK(mismatches == 0);
}
