// SPDX-License-Identifier: MIT
// INF-NUM-v1 N10 MUNKRES (CH03 3.10.11): TV-EXE-014 and optimality against exhaustive search.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/linalg/dynmat.hpp"
#include "core/num/munkres.hpp"
#include "num_test_util.hpp"

using sim::linalg::DynMat;
using sim::num::Status;

namespace {

DynMat make(std::initializer_list<std::initializer_list<double>> rows) {
  const int n = static_cast<int>(rows.size());
  DynMat c(n, static_cast<int>(rows.begin()->size()));
  int i = 0;
  for (const auto& r : rows) {
    int j = 0;
    for (const double v : r) c(i, j++) = v;
    ++i;
  }
  return c;
}

double brute_min_cost(const DynMat& c) {
  const int n = c.rows();
  std::vector<int> perm(static_cast<std::size_t>(n));
  std::iota(perm.begin(), perm.end(), 0);
  double best = std::numeric_limits<double>::infinity();
  do {
    double s = 0.0;
    for (int i = 0; i < n; ++i) s = s + c(i, perm[static_cast<std::size_t>(i)]);
    best = std::min(best, s);
  } while (std::next_permutation(perm.begin(), perm.end()));
  return best;
}

}  // namespace

TEST_CASE("TV-EXE-014 assignments, exact", "[num][N10][TV-EXE-014]") {
  struct Row {
    DynMat c;
    std::vector<std::int32_t> expect;
  };
  const Row rows[] = {
      {make({{1, 1}, {1, 1}}), {0, 1}},
      {make({{4, 1, 3}, {2, 0, 5}, {3, 2, 2}}), {1, 0, 2}},
      {make({{1, 2, 2}, {2, 1, 1}, {2, 1, 1}}), {0, 1, 2}},
      {make({{0.5, 9.21, 9.21}, {9.21, 9.21, 0.25}, {9.21, 0.75, 9.21}}), {0, 2, 1}},
      {make({{3, 3, 1}, {1, 3, 3}, {3, 1, 3}}), {2, 0, 1}},
  };
  sim::num::MunkresWorkspace ws;  // reused across calls
  for (const Row& r : rows) {
    std::vector<std::int32_t> a;
    REQUIRE(sim::num::munkres(r.c, a, ws) == Status::Ok);
    CHECK(a == r.expect);
    std::vector<std::int32_t> b;
    REQUIRE(sim::num::munkres(r.c, b) == Status::Ok);  // fresh workspace: same result
    CHECK(b == a);
  }
}

TEST_CASE("N10: minimum cost equals exhaustive search on 2000 random matrices with ties", "[num][N10]") {
  numtest::SplitMix rng{7};
  sim::num::MunkresWorkspace ws;
  int bad = 0;
  for (int t = 0; t < 2000; ++t) {
    const int n = 1 + rng.below(6);
    DynMat c(n, n);
    for (int i = 0; i < n; ++i) {
      for (int j = 0; j < n; ++j) {
        // integer ties mixed with two-decimal values, as in tv_misc.py / vf_lin.py
        const double v = static_cast<double>(rng.below(4));
        c(i, j) = (rng.below(2) == 0) ? v : v + std::round(rng.uniform01() * 100.0) / 100.0;
      }
    }
    std::vector<std::int32_t> a;
    REQUIRE(sim::num::munkres(c, a, ws) == Status::Ok);
    std::vector<int> seen(static_cast<std::size_t>(n), 0);
    double cost = 0.0;
    for (int i = 0; i < n; ++i) {
      REQUIRE(a[static_cast<std::size_t>(i)] >= 0);
      REQUIRE(a[static_cast<std::size_t>(i)] < n);
      seen[static_cast<std::size_t>(a[static_cast<std::size_t>(i)])] += 1;
      cost = cost + c(i, a[static_cast<std::size_t>(i)]);
    }
    for (const int s : seen) REQUIRE(s == 1);
    const double ref = brute_min_cost(c);
    if (std::fabs(cost - ref) > 1e-9 * std::max(1.0, ref)) ++bad;
  }
  CHECK(bad == 0);
}

TEST_CASE("N10: domain, sizes 0 and 1, large finite padding cost", "[num][N10]") {
  std::vector<std::int32_t> a;
  CHECK(sim::num::munkres(DynMat(2, 3), a) == Status::OutOfDomain);
  DynMat inf = make({{1, std::numeric_limits<double>::infinity()}, {1, 1}});
  CHECK(sim::num::munkres(inf, a) == Status::OutOfDomain);
  CHECK(sim::num::munkres(DynMat(0, 0), a) == Status::Ok);
  CHECK(a.empty());
  CHECK(sim::num::munkres(make({{42.0}}), a) == Status::Ok);
  CHECK(a == std::vector<std::int32_t>{0});
  // C_big = 1e300 (CH07 7.6) is finite and never chosen when a finite completion exists
  const double big = 1e300;
  DynMat p = make({{1.0, big, 5.0, 0.0}, {big, 2.0, big, 0.0}, {3.0, big, big, 0.0}, {0.0, 0.0, 0.0, 0.0}});
  REQUIRE(sim::num::munkres(p, a) == Status::Ok);
  double cost = 0.0;
  for (int i = 0; i < 4; ++i) cost = cost + p(i, a[static_cast<std::size_t>(i)]);
  CHECK(cost < big);
  CHECK(cost == brute_min_cost(p));
}
