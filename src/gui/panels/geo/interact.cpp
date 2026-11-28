// SPDX-License-Identifier: MIT
#include "gui/panels/geo/interact.hpp"

#include <algorithm>
#include <cmath>

#include <pharos/geo.hpp>


namespace sim::gui::geoview {

namespace {

template <class T>
void toggle_in(std::vector<T>& v, T x) {
  const auto it = std::find(v.begin(), v.end(), x);
  if (it == v.end()) {
    v.push_back(x);
  } else {
    v.erase(it);
  }
}

SelectionChange select_track(const Selection& current, TrackId id, std::span<const EvalTrackRow> eval,
                             bool truth_shown, bool toggle) {
  SelectionChange out;
  if (toggle) {
    out.tracks = current.tracks;
    out.targets = current.targets;
    toggle_in(out.tracks, id);
    return out;
  }
  out.tracks.push_back(id);
  if (truth_shown) {
    for (const EvalTrackRow& e : eval) {
      if (e.id == id && e.has_target()) out.targets.push_back(e.target_id);
    }
  }
  return out;
}

}  // namespace

bool overlaps(const Box& a, const Box& b) noexcept {
  return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
}

bool box_free(const Box& b, std::span<const Box> occupied) noexcept {
  return std::none_of(occupied.begin(), occupied.end(), [&b](const Box& o) { return overlaps(b, o); });
}

Box clamp_box(const Box& b, const Box& bounds) noexcept {
  const double w = b.x1 - b.x0;
  const double h = b.y1 - b.y0;
  const double x = std::max(bounds.x0, std::min(b.x0, bounds.x1 - w));
  const double y = std::max(bounds.y0, std::min(b.y0, bounds.y1 - h));
  return Box{x, y, x + w, y + h};
}

std::vector<char> declutter(std::span<const Box> boxes) {
  std::vector<char> keep(boxes.size(), 0);
  std::vector<Box> kept;
  for (std::size_t i = 0; i < boxes.size(); ++i) {
    if (!box_free(boxes[i], kept)) continue;
    keep[i] = 1;
    kept.push_back(boxes[i]);
  }
  return keep;
}

std::vector<Vec2d> thin_trail(std::span<const Vec2d> px, double min_px) {
  std::vector<Vec2d> out;
  if (px.empty()) return out;
  out.push_back(px.front());
  for (std::size_t i = 1; i < px.size(); ++i) {
    const Vec2d& last = out.back();
    if (std::hypot(px[i].x - last.x, px[i].y - last.y) >= min_px) out.push_back(px[i]);
  }
  return out;
}

std::optional<PickTarget> nearest_pick(std::span<const PickTarget> targets, Vec2d mouse_px, double radius_px) noexcept {
  std::optional<PickTarget> best;
  double best_d = radius_px;
  for (const PickTarget& t : targets) {
    const double d = std::hypot(t.px.x - mouse_px.x, t.px.y - mouse_px.y);
    if (d > radius_px) continue;
    const bool better = !best || d < best_d ||
                        (d == best_d && (t.kind < best->kind || (t.kind == best->kind && t.index < best->index)));
    if (better) {
      best = t;
      best_d = d;
    }
  }
  return best;
}

bool wedge_contains(GeoScreen s, const WedgeItem& w, Vec2d q, double max_range_m) noexcept {
  if (!w.has_width) return false;
  switch (s) {
    case GeoScreen::PPI: {
      // Inside the sector (opening below 180 deg): within the plot radius and clockwise from the alpha_- edge and
      // anticlockwise from the alpha_+ edge. Edge directions through ppi_polar; no angle is computed from q.
      if (q.x * q.x + q.y * q.y > max_range_m * max_range_m) return false;
      const Vec2d lo = display::ppi_polar(1.0, w.geo.alpha_lo_rad);
      const Vec2d hi = display::ppi_polar(1.0, w.geo.alpha_hi_rad);
      const auto cross = [](Vec2d a, Vec2d b) { return a.x * b.y - a.y * b.x; };
      return cross(lo, q) <= 0.0 && cross(q, hi) <= 0.0;
    }
    case GeoScreen::B_SCOPE:
      return q.x >= sim::geo::rad_to_deg(w.geo.b_lo_rad) && q.x <= sim::geo::rad_to_deg(w.geo.b_hi_rad) &&
             q.y >= 0.0 && q.y <= max_range_m / 1000.0;
    case GeoScreen::C_SCOPE: {
      const display::Footprint& f = w.footprint;
      if (!(f.semi_b_deg > 0.0) || !(f.semi_e_deg > 0.0)) return false;
      const double u = (q.x - f.centre_deg.x) / f.semi_b_deg;
      const double v = (q.y - f.centre_deg.y) / f.semi_e_deg;
      return u * u + v * v <= 1.0;
    }
  }
  return false;
}

std::optional<PickTarget> wedge_pick(GeoScreen s, const GeoScene& scene, Vec2d q, Vec2d mouse_px,
                                     double max_range_m) noexcept {
  for (std::size_t i = scene.wedges.size(); i > 0; --i) {
    if (wedge_contains(s, scene.wedges[i - 1], q, max_range_m)) return PickTarget{PickKind::WEDGE, i - 1, mouse_px};
  }
  return std::nullopt;
}

SelectionChange click_selection(const Selection& current, const std::optional<PickTarget>& hit, const GeoScene& scene,
                                std::span<const EvalTrackRow> eval, bool truth_shown, bool toggle) {
  SelectionChange out;
  const auto keep_current = [&]() {
    out.tracks = current.tracks;
    out.targets = current.targets;
    return out;
  };
  if (!hit) return toggle ? keep_current() : out;
  switch (hit->kind) {
    case PickKind::TRACK: return select_track(current, scene.tracks[hit->index].id, eval, truth_shown, toggle);
    case PickKind::DETECTION: {
      const TrackId id = scene.detections[hit->index].assoc_track;
      if (id == 0) return toggle ? keep_current() : out;
      return select_track(current, id, eval, truth_shown, toggle);
    }
    case PickKind::WEDGE: {
      const TrackId id = scene.wedges[hit->index].track;
      if (id == 0) return toggle ? keep_current() : out;
      return select_track(current, id, eval, truth_shown, toggle);
    }
    case PickKind::TRUTH: {
      if (!truth_shown) return toggle ? keep_current() : out;
      const std::int64_t target = scene.truth[hit->index].target_id;
      if (toggle) {
        keep_current();
        toggle_in(out.targets, target);
        return out;
      }
      out.targets.push_back(target);
      for (const EvalTrackRow& e : eval) {
        if (e.target_id == target) out.tracks.push_back(e.id);
      }
      return out;
    }
  }
  return out;
}

std::optional<Vec2d> follow_point(const GeoScene& scene, const Selection& sel) noexcept {
  for (const TrackId id : sel.tracks) {
    for (const TrackMark& m : scene.tracks) {
      if (m.id == id) return m.pos;
    }
  }
  for (const std::int64_t id : sel.targets) {
    for (const TruthMark& m : scene.truth) {
      if (m.target_id == id) return m.pos;
    }
  }
  return std::nullopt;
}

}  // namespace sim::gui::geoview
