// SPDX-License-Identifier: MIT
// src/control/rrm/plan.cpp (sim_control). EQ-08-007 with the check order of CH08 8.3.5.
#include "control/rrm/plan.hpp"

#include <algorithm>
#include <cstddef>
#include <set>
#include <vector>

#include "core/time.hpp"

namespace sim::control::rrm {

namespace {

// P5: [s, s + C) does not meet any block [b_m, b_m + B_s).
bool meets_block(const PlanBlocks& b, Time s, Time c) {
  if (b.period_us <= 0 || b.block_us <= 0) return false;
  // first block that ends after s: phi + m P_s + B_s > s
  // Block index arithmetic in int64: s < 2^62 - c (P3 runs first), so b_m and s + c stay below 2^63.
  std::int64_t m = 0;
  const std::int64_t num = s - b.phase_us - b.block_us;
  if (num >= 0) m = num / b.period_us + 1;
  const std::int64_t bm = static_cast<std::int64_t>(b.phase_us) + m * static_cast<std::int64_t>(b.period_us);
  return bm < static_cast<std::int64_t>(s) + static_cast<std::int64_t>(c);
}

}  // namespace

PlanVerdict check_plan(std::span<const plugin::PlanEntry> entries,
                       std::span<const std::optional<PlanJobFacts>> facts, Time t, Time busy_until,
                       const std::optional<PlanBlocks>& blocks, Time t_min_us) {
  // P0 - P3 and P5 in entry order.
  std::set<JobId> seen;
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const plugin::PlanEntry& e = entries[i];
    const std::optional<PlanJobFacts>& f = facts[i];
    if (!f || !f->unstarted || !seen.insert(e.job).second) return {false, e.job, "P0"};
    const Time u = std::max(busy_until, t);
    if (e.start_us < u) return {false, e.job, "P1"};
    if (e.start_us < f->release_us) return {false, e.job, "P2"};
    if (f->expiry_us != kNoTime && !(e.start_us < f->expiry_us)) return {false, e.job, "P3"};
    // SPEC-GAP: EQ-08-007 has no condition for a start at or after the end of the time domain 2^62 (INF-TIME-v1);
    // such a start is reported as P3, reading 2^62 as the expiry of every job. It also keeps s + C_J in range below.
    if (e.start_us >= kTimeEnd - f->exec_us) return {false, e.job, "P3"};
    if (blocks && meets_block(*blocks, e.start_us, f->exec_us)) return {false, e.job, "P5"};
  }
  // P6 over the fixed intervals in ascending start (JobId on ties).
  std::vector<std::size_t> order(entries.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    if (entries[a].start_us != entries[b].start_us) return entries[a].start_us < entries[b].start_us;
    return entries[a].job < entries[b].job;
  });
  for (std::size_t n = 1; n < order.size(); ++n) {
    const std::size_t prev = order[n - 1];
    const std::size_t cur = order[n];
    // s + C_J < 2^62 for every entry (P3 above), so time_add cannot overflow here.
    if (entries[cur].start_us < core::time_add(entries[prev].start_us, facts[prev]->exec_us))
      return {false, entries[cur].job, "P6"};
  }
  // P7 in entry order.
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const std::optional<Time>& sp = facts[i]->s_prev;
    if (sp && entries[i].start_us < core::time_add(*sp, t_min_us)) return {false, entries[i].job, "P7"};
  }
  return {};
}

}  // namespace sim::control::rrm
