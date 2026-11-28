// SPDX-License-Identifier: MIT
// src/control/rrm/accounting.cpp (sim_control). CH08 8.15 accounting, EQ-08-021 / EQ-08-022 left sides.
#include "control/rrm/accounting.hpp"

#include <algorithm>

#include "core/errors.hpp"

namespace sim::control::rrm {

using core::time_add_or_abort;

void Occupancy::add(OccKind kind, Time a, Time b) {
  if (b <= a) return;  // empty interval (t_sw = 0)
  if (!iv_.empty() && a < iv_.back().b) {  // I1: intervals never overlap
    core::abort_run_from(core::Source::DISPATCHER, core::ErrorClass::RES, a, "INTERNAL",
                         "occupancy interval [{}, {}) overlaps [{}, {})", a, b, iv_.back().a, iv_.back().b);
  }
  iv_.push_back({a, b, kind});
}

plugin::OccupancyUs Occupancy::at(Time t) const {
  Totals sum{};
  std::size_t i = 0;
  if (t >= folded_t_) {
    for (; folded_ < iv_.size() && iv_[folded_].b <= t; ++folded_) {
      Time& s = closed_[static_cast<std::size_t>(iv_[folded_].kind)];
      s = time_add_or_abort(s, iv_[folded_].b - iv_[folded_].a, t);
    }
    folded_t_ = t;
    sum = closed_;
    i = folded_;
  }
  for (; i < iv_.size() && iv_[i].a < t; ++i) {   // start order: at most one open interval after the fold
    Time& s = sum[static_cast<std::size_t>(iv_[i].kind)];
    s = time_add_or_abort(s, std::min(iv_[i].b, t) - iv_[i].a, t);
  }
  Time busy = 0;
  for (Time v : sum) busy = time_add_or_abort(busy, v, t);
  plugin::OccupancyUs o{};
  o.track_us = sum[static_cast<std::size_t>(OccKind::TRACK)];
  o.init_us = sum[static_cast<std::size_t>(OccKind::INIT)];
  o.confirm_us = sum[static_cast<std::size_t>(OccKind::CONFIRM)];
  o.search_us = sum[static_cast<std::size_t>(OccKind::SEARCH)];
  o.sw_us = sum[static_cast<std::size_t>(OccKind::SW)];
  o.stop_decision_us = sum[static_cast<std::size_t>(OccKind::STOP_DECISION)];
  o.reserved_us = sum[static_cast<std::size_t>(OccKind::RESERVED)];
  o.idle_us = std::max<Time>(0, t) - busy;
  return o;
}

double utilization_share(Time exec_us, Time deadline_us, Time release_req_us) noexcept {
  const Time den = std::max(deadline_us - release_req_us, exec_us);
  return static_cast<double>(exec_us) / static_cast<double>(den);
}

namespace {
struct Lhs { double u; std::int64_t c_max; std::int64_t t_min; };
Lhs base_terms(std::span<const TaskCT> tasks) noexcept {
  Lhs l{0.0, 0, 0};
  bool first = true;
  for (const TaskCT& x : tasks) {
    l.u += static_cast<double>(x.c_us) / static_cast<double>(x.t_us);
    l.c_max = std::max<std::int64_t>(l.c_max, x.c_us);
    l.t_min = first ? x.t_us : std::min<std::int64_t>(l.t_min, x.t_us);
    first = false;
  }
  return l;
}
}  // namespace

double edf_sufficient_lhs(std::span<const TaskCT> tasks) noexcept {
  const Lhs l = base_terms(tasks);
  if (tasks.empty()) return 0.0;
  return l.u + static_cast<double>(l.c_max) / static_cast<double>(l.t_min);
}

double edf_sufficient_lhs_blocks(std::span<const TaskCT> tasks, Time block_us, Time block_period_us) noexcept {
  const Lhs l = base_terms(tasks);
  if (tasks.empty()) return 0.0;
  // The numerators of EQ-08-022 are counts of microseconds of the analysis, not times of the run.
  const std::int64_t b = block_us;
  const std::int64_t blk_num = b + l.c_max - 1;
  const std::int64_t carry_num = std::max(l.c_max, b) + b + l.c_max - 2;
  const double blk = static_cast<double>(blk_num) / static_cast<double>(block_period_us);
  const double carry = static_cast<double>(carry_num) / static_cast<double>(l.t_min);
  return l.u + blk + carry;
}

}  // namespace sim::control::rrm
