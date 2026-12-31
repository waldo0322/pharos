// SPDX-License-Identifier: MIT
// Beam-timeline column math of CH13 13.2.7 as pure functions: time to pixel (EQ-13-001), the absolute column grid
// (EQ-13-002), the integer occupancy numerators of a column (EQ-13-003), the aggregated-display test (EQ-13-004),
// Algorithm 13.2 GANTT_LANE for one lane (aggregated columns or single bars), the one-marker-per-pixel-column rule
// (13.5.2) and the time-axis ticks. Times are int64 us; only pixel positions are binary64 (display only).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <pharos/types.hpp>

#include "gui/display/symbol_style.hpp"
#include "gui/display/time_axis.hpp"

namespace sim::gui::gantt {

using display::TimelineMark;

// The kinds a bar can have, in the 13.4.2 table order, which is also the stacking order: the four look kinds, the
// two stops, the reserved block and the beam switch t_sw (the TimelineMark values 0 to 7).
inline constexpr std::size_t kBarKindCount = static_cast<std::size_t>(TimelineMark::SWITCH) + 1;
constexpr bool is_bar_kind(TimelineMark m) noexcept { return static_cast<std::size_t>(m) < kBarKindCount; }
constexpr std::size_t kind_slot(TimelineMark m) noexcept { return static_cast<std::size_t>(m); }
using KindOcc = std::array<std::int64_t, kBarKindCount>;  // integer us per bar kind

// Integer division toward minus infinity (EQ-13-002; C++ '/' truncates toward zero). q > 0.
constexpr Time floor_div(Time a, Time q) noexcept { return a < 0 ? (a - q + 1) / q : a / q; }
// ceil(a / q) for a >= 0, q > 0.
constexpr Time ceil_div(Time a, Time q) noexcept { return (a + q - 1) / q; }

// One lane's pixel axis: the window [t_l, t_r) over n_px pixels starting at pixel x0.
struct LaneAxis {
  double x0 = 0.0;  // X_0: left pixel of the lane
  int n_px = 1;     // N_px: lane width in pixels (>= 1)
  Time t_l = 0;     // t_L, may be < 0 at the start of a run
  Time t_r = 1;     // t_R > t_L
};

// EQ-13-001: x(t) = X_0 + (t - t_L) N_px / (t_R - t_L), binary64, display only.
double x_of(const LaneAxis& a, Time t) noexcept;
// The time under pixel x (the inverse of EQ-13-001, rounded toward minus infinity to whole us): hover and drag.
Time t_at(const LaneAxis& a, double x) noexcept;
// EQ-13-004: aggregated display iff (t_R - t_L) m_px > N_px t_d (m_px binary64, the rest integers).
bool aggregated(Time span_us, int n_px, double m_px, Time t_d) noexcept;

// EQ-13-002: q_px = ceil((t_R - t_L) / N_px) and the edges a_l = q (floor(t_L / q) + l), l = 0 .. N_px + 1. The edges
// lie on an absolute grid of simulation time, so a sliding window keeps the columns of the same data (13.4.3 rule 4).
struct ColumnGrid {
  Time q = 1;     // q_px, us per column
  Time base = 0;  // floor(t_L / q)
  int n_px = 1;
  constexpr Time edge(int l) const noexcept { return q * (base + l); }  // a_l
  constexpr int columns() const noexcept { return n_px + 1; }           // l = 0 .. N_px
  // The column l with a_l <= t < a_{l+1} (may lie outside 0 .. N_px).
  constexpr Time column_of(Time t) const noexcept { return floor_div(t, q) - base; }
};
ColumnGrid column_grid(Time t_l, Time t_r, int n_px) noexcept;

// A bar of a lane: [s, e) us of one kind (look, beam switch, stop, block).
struct Segment {
  Time s = 0;
  Time e = 0;
  TimelineMark kind = TimelineMark::TRACK;
};

// EQ-13-003 numerators for every column l = 0 .. N_px: out[l][k] = sum over the segments of kind k of
// |[s, e) n [a_l, a_{l+1})| in integer us; the fraction is out[l][k] / q. out is resized to grid.columns().
void column_occupancy(const ColumnGrid& g, std::span<const Segment> segs, std::vector<KindOcc>& out);

// Algorithm 13.2 GANTT_LANE for one lane.
struct LanePlanParams {
  double m_px = 2.0;     // GuiParams::gantt_min_px_per_dwell
  Time t_d = 1000;       // shortest dwell (RunStatic)
  double gap_px = 1.0;   // the 1 px gap between bars (13.2.7), times the screen scale
};
struct ColumnDraw {      // aggregated: one column, or a run of equal neighbouring columns
  int l_first = 0;       // first column l of the run
  int l_last = 0;        // last column of the run
  double x_a = 0.0;      // pixel span x(a_l_first) .. x(a_{l_last+1}), clipped to the lane
  double x_b = 0.0;
  KindOcc occ{};         // EQ-13-003 numerators (equal for every column of the run)
};
struct BarDraw {         // single bars: segment index and its clipped pixel span, the gap already taken off
  std::size_t seg = 0;
  double x_a = 0.0;
  double x_b = 0.0;
};
struct LanePlan {
  bool aggregated = false;
  ColumnGrid grid;
  std::vector<ColumnDraw> columns;  // non-empty visible columns, left to right; equal neighbours merged
  std::vector<BarDraw> bars;        // bars with e > t_L and s < t_R, in segment order
  std::vector<KindOcc> occ;         // scratch: per-column numerators (kept for capacity)
};
// segs: the bars of this lane, ascending start. With merge_runs, neighbouring columns with equal numerators are
// returned as one run (drawing only; the numerators are per column either way).
void plan_lane(const LaneAxis& a, std::span<const Segment> segs, const LanePlanParams& p, bool merge_runs,
               LanePlan& out);

// The right end of a bar [x_a, x_b) less the gap; a bar never loses more than half its width to the gap.
double bar_right(double x_a, double x_b, double gap_px) noexcept;

// Point markers (late look, clamp, decision report, discard): one per marker kind and pixel column, with the number
// of markers it stands for (Algorithm 13.2 last line, 13.5.2).
struct MarkerItem {
  Time t = 0;              // anchor time
  TimelineMark mark = TimelineMark::LATE;
  std::uint32_t ref = 0;   // what the marker stands for (index into the frame's references)
};
struct MarkerDraw {
  TimelineMark mark = TimelineMark::LATE;
  int px = 0;              // pixel column inside the lane, 0 .. N_px - 1
  double x = 0.0;          // centre of that pixel column
  int count = 0;           // markers in this column
  std::uint32_t ref = 0;   // the earliest marker of the column
};
// Markers whose pixel column lies in the lane; output sorted by marker kind (13.4.2 order), then pixel column.
void bin_markers(const LaneAxis& a, std::span<const MarkerItem> items, std::vector<MarkerDraw>& out);

// Time-axis ticks: the smallest step of the 1-2-5 series (us) whose spacing is at least min_px pixels; ticks are the
// multiples of the step inside [t_l, t_r], so they sit on an absolute grid too.
using display::Ticks;
using display::axis_ticks;
using display::tick_label;

}  // namespace sim::gui::gantt
