// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/realtime.hpp (sim_eval). Helpers of MDL-EVL-RT-v1 (CH11 11.8) shared by rt_metrics (rt_metrics.hpp) and
// the evaluator's primary-track metrics 32 - 35, 71, 72 and n_dl_miss: deadline miss of one job (EQ-11-029), realized
// revisit intervals and jitter of one track (EQ-11-030) and the maximum update gap g_c (EQ-11-030).

#include <cstdint>
#include <span>
#include <vector>

#include <pharos/types.hpp>

#include "core/services.hpp"

namespace sim::eval {

// EQ-11-029 for one job with T_end replaced by t_cut. in_dl: the job belongs to J^DL (DONE, or not executed with
// min(varsigma_j, t_cut) > d_j); the result is mu_j (false outside J^DL). deadline: d_j, or d^req_j for EQ-11-057.
struct DeadlineTest {
  bool in_dl;
  bool miss;
};
[[nodiscard]] DeadlineTest deadline_test(const core::JobRecordView& j, Time deadline, Time t_cut) noexcept;

// One executed TRACK look of a track: s_{c,k} and r_{c,k} (release after the clamp).
struct LookTime {
  Time start_us;
  Time release_us;
};

// Realized revisit intervals Delta^s, jitter xi = Delta^s - Delta^r, over tracks in TrackId order and looks in start
// order (CH11 11.8 operation order: integer sums exact, jitter squares per term in binary64). The interval sum is an
// int64 duration (CH03 3.7.1 item 13 concerns Time values).
class IntervalAccum {
 public:
  // Adds the pairs (k, k+1) of one track whose first start lies in [lo, hi); looks: ascending start.
  void add_track(std::span<const LookTime> looks, Time lo, Time hi);

  [[nodiscard]] std::int64_t count() const noexcept { return count_; }
  [[nodiscard]] std::int64_t sum_us() const noexcept { return sum_us_; }
  [[nodiscard]] double sum_jitter_sq() const noexcept { return sum_xi2_; }
  [[nodiscard]] Time max_us() const noexcept { return max_us_; }           // -1 if no interval
  [[nodiscard]] const std::vector<double>& samples() const noexcept { return ds_; }   // in add order

 private:
  std::int64_t count_ = 0;
  std::int64_t sum_us_ = 0;
  double sum_xi2_ = 0.0;
  Time max_us_ = -1;
  std::vector<double> ds_;
};

// g_c of EQ-11-030 in us: the largest gap of first, the posterior times strictly between first and last (ascending),
// last. A duration, so that sums of it are not Time arithmetic (CH03 3.7.1 item 13).
[[nodiscard]] std::int64_t max_update_gap(Time first, std::span<const Time> posts, Time last) noexcept;

}  // namespace sim::eval
