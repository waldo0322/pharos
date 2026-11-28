// SPDX-License-Identifier: MIT
// Vertical layout and hit testing of the beam timeline (CH13 13.2.7) in pixels, without a window: the lanes of the
// row mode, each with a marker band on top (point markers, one per pixel column), the bar area, and in TRACK rows a
// release-deadline band at the bottom; then the queue lane with its head line (the queue note) and one sub-row per
// shown job. In BEAM mode the bar area is split into the eight fixed kind bands of 13.4.2 (aggregated display).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/gui_params.hpp"
#include "gui/panels/gantt/gantt_math.hpp"

namespace sim::gui::gantt {

inline float lane_height(float line_height, float scale) {
  return std::max(line_height + 2.f * scale, 18.f * scale);
}

struct LaneGeom {
  float y0 = 0.0f, y1 = 0.0f;          // the whole lane
  float band_y0 = 0.0f, band_y1 = 0.0f;  // marker band
  float bar_y0 = 0.0f, bar_y1 = 0.0f;    // bars and aggregated columns
  float thin_y0 = 0.0f, thin_y1 = 0.0f;  // TRACK rows: release-deadline bars (empty otherwise)
  // BEAM mode: band k of the eight bar kinds (13.4.2 order, top to bottom).
  float kind_band_y0(std::size_t k) const noexcept;
  float kind_band_h() const noexcept { return (bar_y1 - bar_y0) / static_cast<float>(kBarKindCount); }
};

struct Layout {
  std::vector<LaneGeom> lanes;
  float queue_y0 = 0.0f;       // queue lane head line
  float queue_head_y1 = 0.0f;  // first sub-row starts here
  float sub_h = 0.0f;          // height of one queue sub-row
  std::size_t sub_rows = 0;
  float more_y1 = 0.0f;        // the "+N" line (zero height without hidden jobs)
  float height = 0.0f;         // content height
};

// line_h: text line height in pixels; scale: screen scale (13.1.5).
Layout lay_out(GanttRows rows, std::size_t n_lanes, std::size_t queue_rows, bool queue_more, float line_h,
               float scale, float kind_row_height = 0.f);
// Lane under y (content coordinates), or -1.
int lane_at(const Layout& l, float y) noexcept;
// Queue sub-row under y, or -1.
int queue_row_at(const Layout& l, float y) noexcept;

// The bar under the mouse time t: the segment whose [s - tol, e + tol) holds t, the nearest one when several do
// (distance 0 inside a bar); -1 if none. Aggregated columns use tol = half a column so a 1 px look can be hit.
int pick_segment(std::span<const Segment> segs, Time t, Time tol) noexcept;

}  // namespace sim::gui::gantt
