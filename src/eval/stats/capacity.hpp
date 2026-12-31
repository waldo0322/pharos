// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/stats/capacity.hpp (sim_eval). Tracking capacity of CH11 EQ-11-027 (monotone envelope, below-grid and
// above-grid flags, missing axis values) and the CapacityRow of 11.12 (stored as CH12 batch_capacity.csv).

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "eval/stats/stat_types.hpp"

namespace sim::eval::stats {

enum class Criterion : std::uint8_t { kPooled, kPerClassMax };  // evaluation.cap.criterion
[[nodiscard]] std::string_view token(Criterion c) noexcept;

// One value n_j of the capacity axis. present = false: the cell is excluded ([[exclude]]) or has no row of the
// metric; such a value stops both envelopes (EQ-11-027 below).
struct CapacityPoint {
  std::int64_t n = 0;
  bool present = false;
  std::int64_t cell = -1;
  std::optional<double> estimate;           // F-hat(n_j): ALL DESC row (POOLED) or PER_CLASS_MAX row
  Decision decision = Decision::kUndecided; // ALL DECISION row (POOLED) or PER_CLASS_MAX row
  std::int64_t stage = 1;
  bool search_share_low = false;  // cell flag, independent of the capacity calculation
};

struct CapacityValue {
  std::int64_t n_star_pt = 0;
  std::int64_t n_star_cons = 0;
  bool below_grid_pt = false;   // no axis value accepted, so n*_pt = 0
  bool below_grid_cons = false;
  bool above_grid_pt = false;   // envelope reached the last axis value: n*_pt is a lower bound
  bool above_grid_cons = false;
};

// EQ-11-027 over the axis values in any order (sorted ascending here). Point criterion: estimate defined and
// <= f_max; conservative criterion: decision PASS (UNDECIDED and INVALID are not PASS).
[[nodiscard]] CapacityValue capacity(std::span<const CapacityPoint> axis, double f_max);

// CapacityRow (CH11 11.12): one capacity per (arm, other axis values) x metric e in {1, 3} x criterion.
struct CapacityRow {
  std::int64_t cap = 0;          // capacity number (CH12 batch_capacity.csv column cap)
  std::string arm;
  std::int64_t e = 1;
  Criterion criterion = Criterion::kPooled;
  std::vector<CapacityPoint> points;  // ascending n; absent points have no CSV row but stay on the grid
  CapacityValue value;
};
[[nodiscard]] CapacityRow capacity_row(std::int64_t cap, std::string arm, std::int64_t e, Criterion criterion,
                                       std::span<const CapacityPoint> axis, double f_max);

}  // namespace sim::eval::stats
