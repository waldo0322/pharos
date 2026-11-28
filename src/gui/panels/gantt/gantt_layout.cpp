// SPDX-License-Identifier: MIT
#include "gui/panels/gantt/gantt_layout.hpp"

#include <algorithm>
#include <cmath>

namespace sim::gui::gantt {

// SPEC-GAP: 13.2.7 gives no lane heights; these are pixel sizes at screen scale 1 (multiplied by the scale).
namespace {

constexpr float kMarkerBandPx = 10.0f;  // point markers (radius 4 px) on top of each lane
constexpr float kLanePadPx = 2.0f;      // below the bars, holds the 1 px lane separator and the selection line
constexpr float kThinBandPx = 9.0f;     // TRACK rows: release-deadline bars
constexpr float kQueueRowPx = 8.0f;     // one queue sub-row

}  // namespace

float LaneGeom::kind_band_y0(std::size_t k) const noexcept {
  return bar_y0 + kind_band_h() * static_cast<float>(k);
}

Layout lay_out(GanttRows rows, std::size_t n_lanes, std::size_t queue_rows, bool queue_more, float line_h,
               float scale, float kind_row_height) {
  Layout l;
  const float s = scale > 0.0f ? scale : 1.0f;
  const float band = std::round((rows == GanttRows::KIND ? 4.0f : kMarkerBandPx) * s);
  const float pad = std::round(kLanePadPx * s);
  const float height = rows == GanttRows::KIND && kind_row_height > 0 ? kind_row_height : lane_height(line_h, s);
  const float bar = height - band - pad;
  // BEAM: eight kind bands, each one text line high, so the label column can name them (position, not colour: G6).
  const float bar_h = rows == GanttRows::BEAM ? static_cast<float>(kBarKindCount) * std::max(line_h, 10.0f * s) : bar;
  const float thin = rows == GanttRows::TRACK ? std::round(kThinBandPx * s) : 0.0f;
  float y = 0.0f;
  l.lanes.resize(n_lanes);
  for (LaneGeom& g : l.lanes) {
    g.y0 = y;
    g.band_y0 = y;
    g.band_y1 = y + band;
    g.bar_y0 = g.band_y1;
    g.bar_y1 = g.bar_y0 + bar_h;
    g.thin_y0 = g.bar_y1;
    g.thin_y1 = g.thin_y0 + thin;
    g.y1 = g.thin_y1 + pad;
    y = g.y1;
  }
  l.queue_y0 = y;
  l.queue_head_y1 = y + line_h + std::round(4.0f * s);
  l.sub_h = std::round(kQueueRowPx * s);
  l.sub_rows = queue_rows;
  l.more_y1 = l.queue_head_y1 + l.sub_h * static_cast<float>(queue_rows) + (queue_more ? line_h : 0.0f);
  l.height = l.more_y1 + pad;
  return l;
}

int lane_at(const Layout& l, float y) noexcept {
  for (std::size_t i = 0; i < l.lanes.size(); ++i) {
    if (y >= l.lanes[i].y0 && y < l.lanes[i].y1) return static_cast<int>(i);
  }
  return -1;
}

int queue_row_at(const Layout& l, float y) noexcept {
  if (l.sub_h <= 0.0f || y < l.queue_head_y1) return -1;
  const auto k = static_cast<std::size_t>((y - l.queue_head_y1) / l.sub_h);
  return k < l.sub_rows ? static_cast<int>(k) : -1;
}

int pick_segment(std::span<const Segment> segs, Time t, Time tol) noexcept {
  int best = -1;
  Time best_d = 0;
  for (std::size_t i = 0; i < segs.size(); ++i) {
    const Segment& g = segs[i];
    if (!(t >= g.s - tol && t < g.e + tol)) continue;
    const Time d = t < g.s ? g.s - t : (t >= g.e ? t - g.e + 1 : 0);
    if (best < 0 || d < best_d) {
      best = static_cast<int>(i);
      best_d = d;
    }
  }
  return best;
}

}  // namespace sim::gui::gantt
