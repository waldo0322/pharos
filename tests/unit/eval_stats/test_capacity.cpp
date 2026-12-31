// SPDX-License-Identifier: MIT
// Capacity of CH11 EQ-11-027 and the multi-target decision upper limit of EQ-11-044: TV-EVL-009 (REQ-EVL-015),
// partial grids, the missing axis value, PER-CLASS-MAX and the axis-order invariance of TST-EVL-015.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "eval/stats/capacity.hpp"
#include "eval/stats/decision.hpp"

namespace st = sim::eval::stats;

namespace {

struct Tv009Row {
  std::int64_t n, targets, failures;
  double boot_upper, deff;  // inputs
  double cp, dec_upper;     // table, 6 decimals
  bool point_ok, pass;
};
const Tv009Row kRows[] = {
    {25, 2500, 20, 0.0141, 1.0, 0.012328, 0.014100, true, true},
    {50, 5000, 95, 0.0232, 1.0, 0.023177, 0.023200, true, true},
    {75, 7500, 270, 0.0398, 1.0, 0.040467, 0.040467, true, false},
    {100, 10000, 380, 0.0421, 1.0, 0.041934, 0.042100, true, false},
    {125, 12500, 455, 0.0389, 1.0, 0.039833, 0.039833, true, true},
    {150, 15000, 1200, 0.0905, 1.0, 0.084457, 0.090500, false, false},
};

std::vector<st::CapacityPoint> grid_of(std::size_t count) {
  std::vector<st::CapacityPoint> pts;
  for (std::size_t i = 0; i < count; ++i) {
    const Tv009Row& r = kRows[i];
    st::CapacityPoint c;
    c.n = r.n;
    c.present = true;
    c.cell = static_cast<std::int64_t>(i);
    c.estimate = static_cast<double>(r.failures) / static_cast<double>(r.targets);
    const double u = std::max({r.boot_upper, st::cp_upper(r.failures, r.targets, 0.025),
                               st::cp_upper_deff(r.failures, r.targets, r.deff, 0.025)});
    c.decision = u <= 0.04 ? st::Decision::kPass : st::Decision::kUndecided;
    pts.push_back(c);
  }
  return pts;
}

}  // namespace

TEST_CASE("TV-EVL-009 decision upper limits of the capacity grid", "[eval_stats][TV-EVL-009][TST-EVL-015]") {
  for (const Tv009Row& r : kRows) {
    INFO("n = " << r.n);
    const double cp = st::cp_upper(r.failures, r.targets, 0.025);
    const double third = st::cp_upper_deff(r.failures, r.targets, r.deff, 0.025);
    CHECK(third == cp);  // DEFF = 1: the third term equals the second
    CHECK(std::fabs(cp - r.cp) <= 5e-7);
    const double u = std::max({r.boot_upper, cp, third});
    CHECK(std::fabs(u - r.dec_upper) <= 5e-7);
    CHECK((u <= 0.04) == r.pass);
    CHECK((static_cast<double>(r.failures) / static_cast<double>(r.targets) <= 0.04) == r.point_ok);
  }
}

TEST_CASE("TV-EVL-009 capacity 125 / 50 and the grid flags (REQ-EVL-015)", "[eval_stats][TV-EVL-009][TST-EVL-015]") {
  const std::vector<st::CapacityPoint> full = grid_of(6);
  const st::CapacityValue v = st::capacity(full, 0.04);
  CHECK(v.n_star_pt == 125);
  CHECK(v.n_star_cons == 50);
  CHECK_FALSE(v.above_grid_pt);
  CHECK_FALSE(v.above_grid_cons);
  CHECK_FALSE(v.below_grid_pt);
  CHECK_FALSE(v.below_grid_cons);
  // Axis values in another order give the same capacity.
  std::vector<st::CapacityPoint> shuffled = full;
  std::reverse(shuffled.begin(), shuffled.end());
  std::swap(shuffled[1], shuffled[4]);
  const st::CapacityValue w = st::capacity(shuffled, 0.04);
  CHECK(w.n_star_pt == 125);
  CHECK(w.n_star_cons == 50);
  // Partial grids: (25, 50): both envelopes reach the end (">= 50"); (25, 50, 75): 75 above grid, 50 not.
  const st::CapacityValue g2 = st::capacity(grid_of(2), 0.04);
  CHECK(g2.n_star_pt == 50);
  CHECK(g2.n_star_cons == 50);
  CHECK(g2.above_grid_pt);
  CHECK(g2.above_grid_cons);
  const st::CapacityValue g3 = st::capacity(grid_of(3), 0.04);
  CHECK(g3.n_star_pt == 75);
  CHECK(g3.above_grid_pt);
  CHECK(g3.n_star_cons == 50);
  CHECK_FALSE(g3.above_grid_cons);
  // Extra case: DEFF = 2.0 at n = 125 makes that cell not PASS; the capacities stay (75 already fails).
  std::vector<st::CapacityPoint> d2 = full;
  const double u125 = std::max({0.0389, st::cp_upper(455, 12500, 0.025), st::cp_upper_deff(455, 12500, 2.0, 0.025)});
  CHECK(u125 > 0.04);
  d2[4].decision = st::Decision::kUndecided;
  const st::CapacityValue v2 = st::capacity(d2, 0.04);
  CHECK(v2.n_star_pt == 125);
  CHECK(v2.n_star_cons == 50);
}

TEST_CASE("TV-EVL-009 missing axis value and below-grid flags", "[eval_stats][TV-EVL-009][TST-EVL-015]") {
  std::vector<st::CapacityPoint> pts(4);
  const std::int64_t ns[] = {25, 50, 75, 100};
  for (std::size_t i = 0; i < 4; ++i) {
    pts[i].n = ns[i];
    pts[i].present = true;
    pts[i].estimate = 0.01;
    pts[i].decision = st::Decision::kPass;
  }
  pts[2].present = false;  // 75 excluded by [[exclude]]: stops both envelopes
  pts[2].estimate.reset();
  const st::CapacityValue v = st::capacity(pts, 0.04);
  CHECK(v.n_star_pt == 50);
  CHECK(v.n_star_cons == 50);
  // First axis value fails: capacity 0 below the grid.
  pts[2].present = true;
  pts[2].estimate = 0.01;
  pts[0].estimate = 0.05;
  pts[0].decision = st::Decision::kInvalid;
  const st::CapacityValue b = st::capacity(pts, 0.04);
  CHECK(b.n_star_pt == 0);
  CHECK(b.below_grid_pt);
  CHECK(b.n_star_cons == 0);
  CHECK(b.below_grid_cons);
  // An undefined estimate (empty cell) does not satisfy the point criterion.
  pts[0].estimate.reset();
  CHECK(st::capacity(pts, 0.04).n_star_pt == 0);
  const st::CapacityRow row = st::capacity_row(0, "EDF", 1, st::Criterion::kPerClassMax, pts, 0.04);
  CHECK(row.points.front().n == 25);
  CHECK(st::token(row.criterion) == "PER-CLASS-MAX");
  // An axis without values accepts none.
  const st::CapacityValue none = st::capacity({}, 0.04);
  CHECK(none.below_grid_pt);
  CHECK(none.below_grid_cons);
  CHECK_FALSE(none.above_grid_pt);
  CHECK_FALSE(none.above_grid_cons);
}

TEST_CASE("TV-EVL-009 an accepted load of 0 is not below the grid", "[eval_stats][TV-EVL-009][TST-EVL-015]") {
  std::vector<st::CapacityPoint> pts(2);
  pts[0] = {.n = 0, .present = true, .estimate = 0.01, .decision = st::Decision::kPass};
  pts[1] = {.n = 10, .present = true, .estimate = 0.05, .decision = st::Decision::kFail};
  // Axis (0, 10): 0 is accepted and 10 is not, so the capacity is 0 and lies on the grid.
  const st::CapacityValue two = st::capacity(pts, 0.04);
  CHECK(two.n_star_pt == 0);
  CHECK(two.n_star_cons == 0);
  CHECK_FALSE(two.below_grid_pt);
  CHECK_FALSE(two.below_grid_cons);
  CHECK_FALSE(two.above_grid_pt);
  CHECK_FALSE(two.above_grid_cons);
  // Axis (0): the scans accept every load, so the capacity is a lower bound.
  pts.pop_back();
  const st::CapacityValue one = st::capacity(pts, 0.04);
  CHECK(one.n_star_pt == 0);
  CHECK(one.n_star_cons == 0);
  CHECK_FALSE(one.below_grid_pt);
  CHECK_FALSE(one.below_grid_cons);
  CHECK(one.above_grid_pt);
  CHECK(one.above_grid_cons);
  // The two scans are separate: an undecided load of 0 is accepted by its estimate alone.
  pts[0].decision = st::Decision::kUndecided;
  const st::CapacityValue half = st::capacity(pts, 0.04);
  CHECK_FALSE(half.below_grid_pt);
  CHECK(half.below_grid_cons);
  // A rejected load of 0 is below the grid.
  pts[0].estimate = 0.05;
  CHECK(st::capacity(pts, 0.04).below_grid_pt);
}

TEST_CASE("TV-EVL-009 PER-CLASS-MAX combination", "[eval_stats][TV-EVL-009][TST-EVL-015]") {
  auto dec = [](st::Decision d, double f) {
    st::CellDecision c;
    c.decision = d;
    c.estimate = f;
    return c;
  };
  const std::vector<st::CellDecision> pp{dec(st::Decision::kPass, 0.01), dec(st::Decision::kPass, 0.02)};
  const std::vector<st::CellDecision> pu{dec(st::Decision::kPass, 0.01), dec(st::Decision::kUndecided, 0.02)};
  const std::vector<st::CellDecision> uf{dec(st::Decision::kUndecided, 0.01), dec(st::Decision::kFail, 0.02)};
  const std::vector<st::CellDecision> pi{dec(st::Decision::kPass, 0.01), dec(st::Decision::kInvalid, 0.02)};
  CHECK(st::per_class_max(pp, false).decision == st::Decision::kPass);
  CHECK(st::per_class_max(pu, false).decision == st::Decision::kUndecided);
  CHECK(st::per_class_max(uf, false).decision == st::Decision::kFail);
  CHECK(st::per_class_max(pi, false).decision == st::Decision::kUndecided);
  CHECK(st::per_class_max(pp, true).decision == st::Decision::kInvalid);
  // Class estimates (0.030, 0.045): the maximum 0.045 > 0.04 breaks the point criterion.
  const std::vector<st::CellDecision> est{dec(st::Decision::kPass, 0.030), dec(st::Decision::kPass, 0.045)};
  const st::PerClassMax m = st::per_class_max(est, false);
  REQUIRE(m.estimate.has_value());
  CHECK(*m.estimate == 0.045);
  CHECK_FALSE(*m.estimate <= 0.04);
  CHECK(st::per_class_max({}, false).decision == st::Decision::kUndecided);
}
