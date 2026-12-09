// SPDX-License-Identifier: MIT
// The 40 gui.* keys of CH13 13.6.1 (INF-GUI-v1) as resolved values, with the defaults of the table. The resolver
// (CH10) checks the ranges; this struct only carries the values. Hash-excluded, result impact NONE.
#pragma once

#include <cstdint>

#include "gui/model/ring.hpp"

namespace sim::gui {

enum class ConsoleLevel : std::uint8_t { L2, L1, L3 };      // enum order of 13.6.1 (first value = default)
enum class GanttRows : std::uint8_t { KIND, BEAM, TRACK };
enum class PpiRangeAxis : std::uint8_t { SLANT, GROUND };
enum class TrackPredict : std::uint8_t { CV, NONE };

struct GuiParams {
  std::int64_t pacing_speed_permille = 1000;  // gui.pacing.speed_permille: seeds the status-bar speed only
  std::int64_t pacing_max_lag_us = 250000;    // L_max
  bool pacing_start_paused = false;
  std::int64_t snapshot_period_us = 4000;     // P_snap; a 60 Hz frame rarely repeats a display time
  std::int64_t dwell_ring_size = 8192;
  std::int64_t dwell_truth_ring_size = 16384;
  std::int64_t look_ring_size = 8192;
  std::int64_t det_ring_size = 8192;
  std::int64_t event_ring_size = 16384;
  std::int64_t eval_ring_size = 4096;
  std::int64_t truth_ring_size = 8192;
  std::int64_t truth_trail_every = 20;
  std::int64_t history_max_dwells = 262144;
  std::int64_t history_max_dwell_truth = 131072;
  std::int64_t history_max_looks = 262144;
  std::int64_t history_max_events = 524288;
  std::int64_t history_max_truth = 131072;
  std::int64_t history_max_dets = 131072;
  std::int64_t history_max_eval = 131072;
  ConsoleLevel console_level = ConsoleLevel::L2;
  std::int64_t gantt_window_past_us = 5000000;    // W_p
  std::int64_t gantt_window_future_us = 5000000;  // W_f
  GanttRows gantt_rows = GanttRows::KIND;
  std::int64_t gantt_max_track_rows = 32;
  std::int64_t gantt_max_queue_rows = 16;
  double gantt_min_px_per_dwell = 2.0;            // m_px
  PpiRangeAxis ppi_range_axis = PpiRangeAxis::SLANT;
  double ppi_max_range_m = 150000.0;
  double ppi_ring_step_m = 25000.0;
  std::int64_t ppi_wedge_count = 16;              // N_w
  std::int64_t ppi_trail_us = 30000000;
  double ppi_vel_leader_s = 30.0;
  bool truth_show = false;
  bool truth_extrapolate = true;
  TrackPredict track_predict = TrackPredict::CV;
  double track_ellipse_prob = 0.95;               // P
  std::int64_t track_ended_fade_us = 5000000;
  double text_refresh_hz = 4.0;
  std::int64_t util_bin_us = 1000000;             // Delta_u
  std::int64_t series_max_points_per_px = 2;
  bool operator==(const GuiParams&) const = default;
};

inline constexpr std::int64_t kOccRingSize = 1024;  // OCC ring size is fixed (13.1.4)

// N_ring of ring r (13.1.4 "size key" column).
constexpr std::int64_t ring_size(const GuiParams& p, Ring r) noexcept {
  switch (r) {
    case Ring::DWELL: return p.dwell_ring_size;
    case Ring::DWELL_TRUTH: return p.dwell_truth_ring_size;
    case Ring::DET: return p.det_ring_size;
    case Ring::LOOK: return p.look_ring_size;
    case Ring::EVENT: return p.event_ring_size;
    case Ring::EVAL: return p.eval_ring_size;
    case Ring::TRUTH: return p.truth_ring_size;
    case Ring::OCC: return kOccRingSize;
  }
  return 0;
}

// Record-store cap of ring r (gui.history.*); 0 = no cap (OCC, 13.3b.6).
constexpr std::int64_t history_cap(const GuiParams& p, Ring r) noexcept {
  switch (r) {
    case Ring::DWELL: return p.history_max_dwells;
    case Ring::DWELL_TRUTH: return p.history_max_dwell_truth;
    case Ring::DET: return p.history_max_dets;
    case Ring::LOOK: return p.history_max_looks;
    case Ring::EVENT: return p.history_max_events;
    case Ring::EVAL: return p.history_max_eval;
    case Ring::TRUTH: return p.history_max_truth;
    case Ring::OCC: return 0;
  }
  return 0;
}

}  // namespace sim::gui
