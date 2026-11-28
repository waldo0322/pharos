// SPDX-License-Identifier: MIT
// src/control/rrm/accounting.hpp (sim_control, internal). CH08 8.15: beam-time accounting EQ-08-038, the per-track
// share of the nominal utilisation EQ-08-039 and the NP-EDF sufficient-condition left sides EQ-08-021, EQ-08-022 of
// 8.5.3 (analysis helpers for TV-RRM-004, -012, -017).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "control/rrm/rrm_types.hpp"

namespace sim::control::rrm {

// The terms of EQ-08-038 other than O_idle.
enum class OccKind : std::uint8_t { TRACK = 0, INIT = 1, CONFIRM = 2, SEARCH = 3, SW = 4, STOP_DECISION = 5,
                                    RESERVED = 6 };
inline constexpr std::size_t kOccKinds = 7;

[[nodiscard]] constexpr OccKind occ_of(JobKind k) noexcept {
  switch (k) {
    case JobKind::TRACK: return OccKind::TRACK;
    case JobKind::INIT: return OccKind::INIT;
    case JobKind::CONFIRM: return OccKind::CONFIRM;
    case JobKind::SEARCH: return OccKind::SEARCH;
  }
  return OccKind::TRACK;
}

// EQ-08-038: every term is the overlap of the recorded intervals with [0, t). Intervals are recorded when they start
// (Algorithms 8.5, 8.8, 8.10) and never overlap (I1), so they arrive in start order and in end order.
// A read keeps the totals of the intervals that ended by its time, so reads at non-decreasing times (every read
// during a run) cost O(1) amortised; a read behind an earlier one (after the run) sums from the start.
class Occupancy {
 public:
  void add(OccKind kind, Time a, Time b);
  [[nodiscard]] plugin::OccupancyUs at(Time t) const;

 private:
  struct Interval { Time a, b; OccKind kind; };
  using Totals = std::array<Time, kOccKinds>;
  std::vector<Interval> iv_;
  mutable Totals closed_{};          // totals of iv_[0 .. folded_), all of which end at or before folded_t_
  mutable std::size_t folded_ = 0;
  mutable Time folded_t_ = 0;
};

// EQ-08-039 share of one track: C_J / max(d_J - r_req_J, C_J).
[[nodiscard]] double utilization_share(Time exec_us, Time deadline_us, Time release_req_us) noexcept;

struct TaskCT { Time c_us; Time t_us; };  // (C_i, T_i) of 8.5.3

// EQ-08-021 left side U + C_max / T*_min over the given tasks (U = sum C_i / T_i, summed left to right).
[[nodiscard]] double edf_sufficient_lhs(std::span<const TaskCT> tasks) noexcept;
// EQ-08-022 left side with reserved blocks (B_s, P_s); T*_min and C_max over the track and search tasks only.
[[nodiscard]] double edf_sufficient_lhs_blocks(std::span<const TaskCT> tasks, Time block_us, Time block_period_us) noexcept;

}  // namespace sim::control::rrm
