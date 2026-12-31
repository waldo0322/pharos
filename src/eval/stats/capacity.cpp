// SPDX-License-Identifier: MIT
// src/eval/stats/capacity.cpp (sim_eval). CH11 EQ-11-027.
#include "eval/stats/capacity.hpp"

#include <algorithm>
#include <utility>

namespace sim::eval::stats {

std::string_view token(Criterion c) noexcept { return c == Criterion::kPooled ? "POOLED" : "PER-CLASS-MAX"; }

namespace {

std::vector<CapacityPoint> sorted_axis(std::span<const CapacityPoint> axis) {
  std::vector<CapacityPoint> pts(axis.begin(), axis.end());
  std::stable_sort(pts.begin(), pts.end(), [](const CapacityPoint& l, const CapacityPoint& r) { return l.n < r.n; });
  return pts;
}

// Monotone envelope: the largest n_j such that every n_l <= n_j satisfies ok. below: no axis value is accepted, which
// n_star = 0 alone does not tell, because 0 can be an axis value.
template <class Ok>
void envelope(const std::vector<CapacityPoint>& pts, Ok ok, std::int64_t& n_star, bool& below, bool& above) {
  n_star = 0;
  below = true;
  bool alive = true;
  for (const CapacityPoint& c : pts) {
    if (alive && c.present && ok(c)) {
      n_star = c.n;
      below = false;
    } else {
      alive = false;
    }
  }
  above = alive && !pts.empty();
}

}  // namespace

CapacityValue capacity(std::span<const CapacityPoint> axis, double f_max) {
  const std::vector<CapacityPoint> pts = sorted_axis(axis);
  CapacityValue v;
  envelope(pts, [&](const CapacityPoint& c) { return c.estimate.has_value() && *c.estimate <= f_max; }, v.n_star_pt,
           v.below_grid_pt, v.above_grid_pt);
  envelope(pts, [](const CapacityPoint& c) { return c.decision == Decision::kPass; }, v.n_star_cons,
           v.below_grid_cons, v.above_grid_cons);
  return v;
}

CapacityRow capacity_row(std::int64_t cap, std::string arm, std::int64_t e, Criterion criterion,
                         std::span<const CapacityPoint> axis, double f_max) {
  CapacityRow row;
  row.cap = cap;
  row.arm = std::move(arm);
  row.e = e;
  row.criterion = criterion;
  row.points = sorted_axis(axis);
  row.value = capacity(axis, f_max);
  return row;
}

}  // namespace sim::eval::stats
