// SPDX-License-Identifier: MIT
#include "gui/panels/gantt/gantt_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sim::gui::gantt {

namespace {

// |t - t_L| below this: (t - t_L) N_px is exact in int64 and in binary64.
constexpr Time kExactProductLimit = Time{1} << 40;

}  // namespace

double x_of(const LaneAxis& a, Time t) noexcept {
  const Time span = a.t_r - a.t_l;
  const Time d = t - a.t_l;
  // (t - t_L) N_px is formed exactly and divided once, so the result is the correctly rounded quotient (as in
  // tv_gui_gantt.py); far times (never drawn) take the plain binary64 path.
  const double num = (d > -kExactProductLimit && d < kExactProductLimit)
                         ? static_cast<double>(d * static_cast<Time>(a.n_px))
                         : static_cast<double>(d) * static_cast<double>(a.n_px);
  return a.x0 + num / static_cast<double>(span);
}

Time t_at(const LaneAxis& a, double x) noexcept {
  const double dt = std::floor((x - a.x0) * static_cast<double>(a.t_r - a.t_l) / static_cast<double>(a.n_px));
  constexpr double kLimit = 4.0e18;
  if (!(dt > -kLimit)) return std::numeric_limits<Time>::min() / 2;
  if (!(dt < kLimit)) return std::numeric_limits<Time>::max() / 2;
  return a.t_l + static_cast<Time>(dt);
}

bool aggregated(Time span_us, int n_px, double m_px, Time t_d) noexcept {
  return static_cast<double>(span_us) * m_px > static_cast<double>(static_cast<Time>(n_px) * t_d);
}

ColumnGrid column_grid(Time t_l, Time t_r, int n_px) noexcept {
  ColumnGrid g;
  g.n_px = std::max(1, n_px);
  g.q = ceil_div(std::max<Time>(1, t_r - t_l), g.n_px);
  g.base = floor_div(t_l, g.q);
  return g;
}

void column_occupancy(const ColumnGrid& g, std::span<const Segment> segs, std::vector<KindOcc>& out) {
  out.assign(static_cast<std::size_t>(g.columns()), KindOcc{});
  const Time lo = g.edge(0);
  const Time hi = g.edge(g.columns());
  for (const Segment& sg : segs) {
    if (!is_bar_kind(sg.kind)) continue;
    const Time s = std::max(sg.s, lo);
    const Time e = std::min(sg.e, hi);
    if (e <= s) continue;
    const std::size_t k = kind_slot(sg.kind);
    const Time l0 = g.column_of(s);
    const Time l1 = g.column_of(e - 1);
    for (Time l = l0; l <= l1; ++l) {
      const Time a = g.edge(static_cast<int>(l));
      const Time b = a + g.q;
      out[static_cast<std::size_t>(l)][k] += std::min(e, b) - std::max(s, a);  // integer us (EQ-13-003)
    }
  }
}

double bar_right(double x_a, double x_b, double gap_px) noexcept {
  const double w = x_b - x_a;
  return x_b - std::min(gap_px, 0.5 * w);
}

void plan_lane(const LaneAxis& a, std::span<const Segment> segs, const LanePlanParams& p, bool merge_runs,
               LanePlan& out) {
  out.columns.clear();
  out.bars.clear();
  out.grid = column_grid(a.t_l, a.t_r, a.n_px);
  out.aggregated = aggregated(a.t_r - a.t_l, a.n_px, p.m_px, p.t_d);
  const double x_lo = a.x0;
  const double x_hi = a.x0 + static_cast<double>(a.n_px);
  if (out.aggregated) {
    column_occupancy(out.grid, segs, out.occ);
    for (int l = 0; l < out.grid.columns(); ++l) {
      const KindOcc& o = out.occ[static_cast<std::size_t>(l)];
      if (std::all_of(o.begin(), o.end(), [](std::int64_t v) { return v == 0; })) continue;
      const double xa = std::max(x_lo, x_of(a, out.grid.edge(l)));      // the column spans [x(a), x(b)),
      const double xb = std::min(x_hi, x_of(a, out.grid.edge(l + 1)));  // clipped to the lane (EQ-13-001)
      if (!(xb > xa)) continue;
      if (merge_runs && !out.columns.empty()) {
        ColumnDraw& prev = out.columns.back();
        if (prev.l_last == l - 1 && prev.occ == o) {
          prev.l_last = l;
          prev.x_b = xb;
          continue;
        }
      }
      out.columns.push_back(ColumnDraw{l, l, xa, xb, o});
    }
    return;
  }
  for (std::size_t i = 0; i < segs.size(); ++i) {
    const Segment& sg = segs[i];
    if (!(sg.e > a.t_l && sg.s < a.t_r)) continue;
    const double xa = x_of(a, std::max(sg.s, a.t_l));
    const double xb_full = x_of(a, std::min(sg.e, a.t_r));
    const double xb = sg.e <= a.t_r ? bar_right(xa, xb_full, p.gap_px) : xb_full;  // no gap where the window cuts
    if (!(xb > xa)) continue;
    out.bars.push_back(BarDraw{i, xa, xb});
  }
}

void bin_markers(const LaneAxis& a, std::span<const MarkerItem> items, std::vector<MarkerDraw>& out) {
  out.clear();
  struct Placed {
    TimelineMark mark;
    int px;
    Time t;
    std::uint32_t ref;
  };
  std::vector<Placed> placed;
  placed.reserve(items.size());
  for (const MarkerItem& m : items) {
    const double rel = x_of(a, m.t) - a.x0;
    if (!(rel >= 0.0) || !(rel < static_cast<double>(a.n_px))) continue;
    placed.push_back(Placed{m.mark, static_cast<int>(std::floor(rel)), m.t, m.ref});
  }
  std::sort(placed.begin(), placed.end(), [](const Placed& x, const Placed& y) {
    if (x.mark != y.mark) return x.mark < y.mark;
    if (x.px != y.px) return x.px < y.px;
    if (x.t != y.t) return x.t < y.t;
    return x.ref < y.ref;
  });
  for (const Placed& p : placed) {
    if (!out.empty() && out.back().mark == p.mark && out.back().px == p.px) {
      ++out.back().count;
      continue;
    }
    out.push_back(MarkerDraw{p.mark, p.px, a.x0 + static_cast<double>(p.px) + 0.5, 1, p.ref});
  }
}



}  // namespace sim::gui::gantt
