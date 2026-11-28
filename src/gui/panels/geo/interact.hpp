// SPDX-License-Identifier: MIT
// Pixel-level rules of the geographic screens: label declutter (13.2.5, 13.5.2), trail thinning (13.5.2), picking the
// element under the mouse for the read-out and the click selection (13.2.0, 13.4.4), and whether a point lies in a
// beam wedge or footprint. Pure functions; the screens give them pixel positions after the EQ-13-015 or ImPlot map.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/view_model.hpp"
#include "gui/panels/geo/scene.hpp"

namespace sim::gui::geoview {

struct Box {
  double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
};
bool overlaps(const Box& a, const Box& b) noexcept;
// True when b overlaps none of the boxes already drawn.
bool box_free(const Box& b, std::span<const Box> occupied) noexcept;
// b moved inside bounds, size kept (a box larger than bounds is aligned to the top left of bounds).
Box clamp_box(const Box& b, const Box& bounds) noexcept;

// 13.2.5 / 13.5.2: labels in drawing order (TrackId ascending); a label that overlaps a label already kept is left
// out (its symbol is still drawn). Returns one flag per box.
std::vector<char> declutter(std::span<const Box> boxes);

// 13.5.2: a trail vertex is kept only when its screen distance from the previously kept vertex is at least min_px.
// The first vertex is always kept.
inline constexpr double kTrailMinPx = 2.0;
std::vector<Vec2d> thin_trail(std::span<const Vec2d> px, double min_px = kTrailMinPx);

enum class PickKind : std::uint8_t { TRACK, TRUTH, DETECTION, WEDGE };

struct PickTarget {
  PickKind kind = PickKind::TRACK;
  std::size_t index = 0;  // into GeoScene::tracks, truth, detections or wedges
  Vec2d px;
};

// The target nearest to the mouse within radius_px; ties go to the earlier kind (tracks before truth before
// detections) and then to the lower index.
std::optional<PickTarget> nearest_pick(std::span<const PickTarget> targets, Vec2d mouse_px, double radius_px) noexcept;

// Whether the data point q (coordinates of screen s) lies in wedge w: PPI, the sector of plot radius max_range_m;
// B-scope, the band [b_lo, b_hi] from 0 to max_range_m; C-scope, the footprint ellipse. False without a beamwidth.
bool wedge_contains(GeoScreen s, const WedgeItem& w, Vec2d q, double max_range_m) noexcept;
// The newest wedge that contains q, as a pick target (px is the mouse), or nullopt.
std::optional<PickTarget> wedge_pick(GeoScreen s, const GeoScene& scene, Vec2d q, Vec2d mouse_px,
                                     double max_range_m) noexcept;

// 13.2.0 selection after a click: on a track its TrackId (analyst view: and its bound target), on a truth mark its
// TargetId and the tracks bound to it (analyst view only), on a detection or a wedge the track it belongs to, and on
// nothing an empty selection. toggle (Ctrl+click) adds a track or target to the selection or removes it.
struct SelectionChange {
  std::vector<TrackId> tracks;
  std::vector<std::int64_t> targets;
};
SelectionChange click_selection(const Selection& current, const std::optional<PickTarget>& hit, const GeoScene& scene,
                                std::span<const EvalTrackRow> eval, bool truth_shown, bool toggle);

// The data point the view follows (F): the first selected track that has a mark, else (analyst view) the first
// selected target.
std::optional<Vec2d> follow_point(const GeoScene& scene, const Selection& sel) noexcept;

}  // namespace sim::gui::geoview
