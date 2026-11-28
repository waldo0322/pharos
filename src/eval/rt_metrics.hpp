// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/rt_metrics.hpp  (sim_eval) -- CH11 11.8 (real-time metric function); pure; called by IEvaluator::finish()
// and the GUI (CH13 13.2.9). Declarations of the CH02 2.4.4 block; the argument order and the operation order are
// normative in CH11 11.8. The function needs no truth: its inputs are control-side records.

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <pharos/types.hpp>

#include "core/records/codes.hpp"   // records::Form
#include "core/services.hpp"        // core::JobRecordView, core::StopKind

namespace sim::eval {
struct StopSpan  { core::StopKind kind; Time start_us, end_us; };
struct BlockSpan { std::uint64_t block; Time start_us, end_us; };
struct ClampRec  { JobId job; Time release_req_us, release_us; };
struct TrackSpan { TrackId track; Time confirm_us; bool l3_rejected; std::optional<Time> end_us;
                   std::span<const Time> post_us; };   // post-update times after confirmation, ascending, unique
struct RtParams  { Time t_d_us, t_sw_us; double rho_s; std::span<const double> quantiles; };

// Run values of CH11 metrics 27-31, 36-44, 69, 70, 76-79, 83-87, the count rows and side values (CH11 11.8; the
// members of the CH02 2.4.4 block).
struct RtMetric {
  std::uint32_t e;                     // metric number of CH11 11.10.10
  core::records::Form form;            // RATIO, RMS, MEAN or QUANT
  double a, b;                         // RATIO, RMS: numerator and denominator sums; else 0.0
  double y;                            // MEAN: the run value; else 0.0
  bool defined;                        // false: denominator 0, no sample, or MEAN without a value
  std::vector<double> samples;         // QUANT: the sample multiset, ascending; empty otherwise
};
struct RtCount {
  std::string_view name;               // count row token (N_LOOKS, ...) or side value name; a string literal
  std::string_view group;              // the row's group of CH12 12.6.4 (KIND_TRACK, ..., ALL, DECISION; ALL where the
                                       // row has none, and for a side value); a string literal
  std::int64_t value;
};
struct RtValues {
  std::vector<RtMetric> metrics;       // ascending e
  std::vector<RtCount> counts;         // exactly 18 entries in the CH12 12.6.4 row order: N_LOOKS, N_JOBS_DISCARDED,
                                       // N_JOBS_CANCELLED, N_JOBS_UNSERVED in the 4 KIND_* groups, N_CLAMP (ALL),
                                       // N_STOPS (DECISION)
  std::vector<RtCount> side;           // side values (CH11 11.8), in this order: DEADLINE_MISS_EXECUTED,
                                       // DEADLINE_MISS_UNEXECUTED, N_TRACK_JOBS_EXPLICIT (display only, never written
                                       // to a file, EQ-11-032), STOP_TIME_DECISION_US
  std::vector<std::pair<Time, double>> u_nom_steps;   // change points (t_us, U_nom) on [0, t_cut), built from the
                                       // array that metric 42 integrates; display only, never written to a file
};

RtValues rt_metrics(std::span<const core::JobRecordView> jobs,                         // JobId ascending
                    std::span<const StopSpan> stops, std::span<const BlockSpan> blocks,   // start ascending
                    std::span<const ClampRec> clamps,                                     // record order
                    std::span<const TrackSpan> tracks,                                    // TrackId ascending
                    const RtParams& params, Time t_cut);

// The nearest-rank quantile of CH11 EQ-11-041 (CH02 2.4.4), used by the GUI for the latency and revisit quantiles.
// ascending: the sample multiset in ascending order; p in [0, 1]. Returns the element of 1-based rank
// std::ceil(p * n) (rank 1 for p = 0); NaN if n = 0.
double quantile_nearest_rank(std::span<const double> ascending, double p);
}  // namespace sim::eval
