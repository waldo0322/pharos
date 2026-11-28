// SPDX-License-Identifier: MIT
// tests/unit/eval/test_assignment.cpp: TV-EVL-017 (swap counter, Algorithm 11.2; S1 - S4) and TV-EVL-013 (GOSPA
// cases 1 - 4), CH11 11.13.1. Case 5 (the T_end grid instant) runs through the evaluator in test_evaluator.cpp.

#include <algorithm>
#include <cmath>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "eval/assignment.hpp"

using Catch::Matchers::WithinRel;
using Catch::Matchers::WithinAbs;
using namespace sim;
using namespace sim::eval;

namespace {

struct Step {
  world::TargetId a;   // kNoTarget: none
  std::int32_t swaps, divs;
  bool div;
};

// One track against truths 1, 2 (both in Y(t)) over the given d_N rows.
void run_track(const std::vector<std::vector<double>>& dn, const std::vector<Step>& expect, double a_th, double d_th) {
  SwapState s{};
  for (std::size_t k = 0; k < dn.size(); ++k) {
    CAPTURE(k + 1);
    std::vector<SwapCandidate> y;
    for (std::size_t j = 0; j < dn[k].size(); ++j) y.push_back(SwapCandidate{static_cast<world::TargetId>(j + 1), dn[k][j]});
    (void)tam_swap_step(s, y, a_th, d_th);
    CHECK(s.a == expect[k].a);
    CHECK(s.swaps == expect[k].swaps);
    CHECK(s.divcount == expect[k].divs);
    CHECK(s.div == expect[k].div);
  }
}

constexpr world::TargetId kNone = world::kNoTarget;

}  // namespace

TEST_CASE("TV-EVL-017 swap counter (Algorithm 11.2)", "[TV][EVL][assign]") {
  SECTION("S1: the table, A_th = D_th = 1") {
    run_track({{0.30, 2.50}, {0.60, 1.80}, {1.10, 0.70}, {1.40, 0.40}, {0.95, 0.90}, {2.00, 0.50}, {1.20, 1.30}},
              {{1, 0, 0, false}, {1, 0, 0, false}, {2, 1, 1, false}, {2, 1, 1, false}, {2, 1, 1, false},
               {2, 1, 1, false}, {2, 1, 2, true}},
              1.0, 1.0);
  }
  SECTION("S2: A_th = 1, D_th = 2") {
    run_track({{0.5, 3.0}, {1.5, 0.8}, {2.5, 0.8}, {2.5, 0.5}, {0.5, 2.5}, {0.5, 2.5}},
              {{1, 0, 0, false}, {1, 0, 0, false}, {2, 1, 1, false}, {2, 1, 1, false}, {1, 2, 2, false},
               {1, 2, 2, false}},
              1.0, 2.0);
  }
  SECTION("S3: a false track first; returning to the same target after a divergence is no swap") {
    run_track({{3.0, 5.0}, {0.5, 5.0}, {2.5, 5.0}, {0.5, 5.0}, {5.0, 0.5}},
              {{kNone, 0, 0, false}, {1, 0, 0, false}, {1, 0, 1, true}, {1, 0, 1, false}, {2, 1, 2, false}}, 1.0,
              1.0);
  }
  SECTION("S4: two tracks, independent counters") {
    run_track({{0.5, 3.0}, {0.5, 0.4}, {2.0, 0.4}, {2.0, 0.4}},
              {{1, 0, 0, false}, {1, 0, 0, false}, {2, 1, 1, false}, {2, 1, 1, false}}, 1.0, 1.0);
    run_track({{0.6, 3.0}, {0.6, 3.0}, {0.6, 0.5}, {1.5, 0.5}},
              {{1, 0, 0, false}, {1, 0, 0, false}, {1, 0, 0, false}, {2, 1, 1, false}}, 1.0, 1.0);
  }
  SECTION("the swap record carries the assignment before and after") {
    SwapState s{};
    (void)tam_swap_step(s, std::vector<SwapCandidate>{{1, 0.3}, {2, 2.5}}, 1.0, 1.0);
    const SwapStep st = tam_swap_step(s, std::vector<SwapCandidate>{{1, 1.1}, {2, 0.7}}, 1.0, 1.0);
    CHECK(st.swapped);
    CHECK(st.from == 1);
    CHECK(st.to == 2);
  }
  SECTION("branch 2: the assigned target left the evaluation interval") {
    SwapState s{};
    (void)tam_swap_step(s, std::vector<SwapCandidate>{{1, 0.3}, {2, 2.5}}, 1.0, 1.0);
    const SwapStep st = tam_swap_step(s, std::vector<SwapCandidate>{{2, 0.6}}, 1.0, 1.0);
    CHECK(st.swapped);
    CHECK(s.a == 2);
    CHECK(s.swaps == 1);
    CHECK(s.divcount == 0);
  }
}

TEST_CASE("TV-EVL-013 GOSPA cases 1 - 4", "[TV][EVL][gospa]") {
  const std::vector<Vec<3>> x = {{{10000, 50000, 3000}}, {{12050, 49800, 3100}}, {{30000, 30000, 2000}},
                                 {{-5000, 70000, 4000}}};
  const std::vector<Vec<3>> y = {{{10120, 50160, 3000}}, {{12000, 50000, 3000}}, {{31500, 30200, 2000}}};
  num::MunkresWorkspace ws;
  struct Case {
    std::vector<Vec<3>> x, y;
    double gospa, loc, miss, fals;
    std::int64_t assigned;
  };
  const std::vector<Case> cases = {
      {x, y, 1261.9429464124, 304.1381265149, 707.1067811865, 1000.0, 2},
      {{}, y, 1224.7448713916, 0.0, 1224.7448713916, 0.0, 0},
      {{x[0], x[1]}, {}, 1000.0, 0.0, 0.0, 1000.0, 0},
      {{}, {}, 0.0, 0.0, 0.0, 0.0, 0},
  };
  for (std::size_t k = 0; k < cases.size(); ++k) {
    CAPTURE(k + 1);
    const Case& c = cases[k];
    GospaValue g{};
    REQUIRE(gospa(c.x, c.y, 1000.0, g, ws) == num::Status::Ok);
    const auto close = [](double v, double e) {
      if (e == 0.0) CHECK_THAT(v, WithinAbs(0.0, 1e-12));
      else CHECK_THAT(v, WithinRel(e, 1e-12));
    };
    close(g.gospa, c.gospa);
    close(g.loc, c.loc);
    close(g.miss, c.miss);
    close(g.false_, c.fals);
    CHECK(g.n_assigned == c.assigned);
    CHECK(g.n_tracks == static_cast<std::int64_t>(c.x.size()));
    CHECK(g.n_truth == static_cast<std::int64_t>(c.y.size()));
    // GOSPA^p = loc^p + miss^p + false^p (EQ-11-039).
    CHECK_THAT(g.gospa * g.gospa, WithinAbs(g.loc * g.loc + g.miss * g.miss + g.false_ * g.false_, 1e-6));
  }
}

TEST_CASE("TST-EVL-022 component decomposition equals the full assignment", "[EVL][gospa]") {
  // Random sets of size 0 - 30 (fixed linear-congruential points): the decomposed GOSPA equals one N10 assignment of
  // the whole (|X| + |Y|)-padded matrix.
  std::uint64_t st = 20261111;
  const auto next = [&]() {
    st = st * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(st >> 11) / 9007199254740992.0;
  };
  num::MunkresWorkspace ws;
  for (int trial = 0; trial < 1000; ++trial) {
    const int nx = static_cast<int>(next() * 31), ny = static_cast<int>(next() * 31);
    std::vector<Vec<3>> x, y;
    for (int i = 0; i < nx; ++i) x.push_back(Vec<3>{{next() * 5000, next() * 5000, next() * 500}});
    for (int j = 0; j < ny; ++j) y.push_back(Vec<3>{{next() * 5000, next() * 5000, next() * 500}});
    const double c = 1000.0, c2 = c * c;
    GospaValue g{};
    REQUIRE(gospa(x, y, c, g, ws) == num::Status::Ok);
    const int n = std::max(nx, ny);
    double full = 0.0;
    if (n > 0) {
      linalg::DynMat m(n, n, c2 / 2.0);
      for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) {
          const double dx = x[i].v[0] - y[j].v[0], dy = x[i].v[1] - y[j].v[1], dz = x[i].v[2] - y[j].v[2];
          m(i, j) = std::min((dx * dx + dy * dy) + dz * dz, c2);
        }
      std::vector<std::int32_t> r2c;
      REQUIRE(num::munkres(m, r2c, ws) == num::Status::Ok);
      for (int i = 0; i < n; ++i) full += m(i, r2c[static_cast<std::size_t>(i)]);
    }
    CHECK_THAT(g.gospa * g.gospa, WithinAbs(full, 1e-9 * (1.0 + full)));
  }
}
