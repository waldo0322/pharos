// SPDX-License-Identifier: MIT
// Layers of the geographic screens (CH13 13.2.5 table, 13.2.6): the eleven PPI layers, which the B-scope repeats and
// the C-scope repeats where they have a meaning there, plus the C-scope detections. Every layer can be switched on and
// off on its screen; the truth layer is drawn only in the analyst view (13.3.2, REQ-GUI-022).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "gui/model/strings.hpp"  // K()

namespace sim::gui::geoview {

enum class GeoScreen : std::uint8_t { PPI, B_SCOPE, C_SCOPE };

enum class Layer : std::uint8_t {
  FOV,             // field-of-view edges alpha_f +- B_max (C-scope: the B, E frame and the tilt line e_b)
  RANGE_RINGS,     // rings every gui.ppi.ring_step_m with km text
  RECEIVE_WINDOW,  // R_min, R_max dotted rings of the waveform (CH04 EQ-04-037)
  WEDGES,          // the last gui.ppi.wedge_count dwell wedges (C-scope: beam footprints, EQ-13-017)
  GATE,            // range-gate ring piece of the running look (EQ-13-017)
  TRACKS,          // state symbols (13.4.2) and TrackId text
  VELOCITY,        // velocity leader of gui.ppi.vel_leader_s
  TRAIL,           // posterior positions of the last gui.ppi.trail_us (LOOK records)
  ELLIPSE,         // error ellipse (EQ-13-024 - 027, 030) with the 13.4.6 legend
  TRUTH,           // target symbol, TargetId, trail, track-truth link, F1 mark (analyst view only)
  DETECTIONS,      // C-scope: detections of the last 5 s with the +-1 sigma cross (13.5.2)
  LATEST_LOOK,
  TRACK_END,
  TRACK_LINK,
};
inline constexpr std::size_t kLayerCount = 14;

struct LayerInfo {
  Layer layer;
  std::string_view key;         // string-table key of the toggle
  bool ppi, b_scope, c_scope;   // the screens that have the layer
  bool truth;                   // hidden in the operator view (13.2.5 column "Operator view")
};

// Table order = drawing order of the toggles. SPEC-GAP: 13.2.6 says the B-scope has the PPI layers; for the C-scope
// it names only the tilt line, the footprint, the detections and the ellipse. Range rings, the receive window and the
// gate are ranges and have no place on the B, E axes, so the C-scope does not have them; its wedge layer draws the
// footprints and its FOV layer the B, E limits with the tilt line.
inline constexpr std::array<LayerInfo, kLayerCount> kLayers{{
    {Layer::FOV, K("geo.layer.fov"), true, true, true, false},
    {Layer::RANGE_RINGS, K("geo.layer.range_rings"), true, true, false, false},
    {Layer::RECEIVE_WINDOW, K("geo.layer.receive_window"), true, true, false, false},
    {Layer::WEDGES, K("geo.layer.wedges"), true, true, true, false},
    {Layer::GATE, K("geo.layer.gate"), true, true, false, false},
    {Layer::TRACKS, K("geo.layer.tracks"), true, true, true, false},
    {Layer::VELOCITY, K("geo.layer.velocity"), true, true, true, false},
    {Layer::TRAIL, K("geo.layer.trail"), true, true, true, false},
    {Layer::ELLIPSE, K("geo.layer.ellipse"), true, true, true, false},
    {Layer::TRUTH, K("geo.layer.truth"), true, true, true, true},
    {Layer::DETECTIONS, K("geo.layer.detections"), false, false, true, false},
    {Layer::LATEST_LOOK, K("geo.layer.latest"), true, true, true, false},
    {Layer::TRACK_END, K("geo.layer.track_end"), true, true, true, false},
    {Layer::TRACK_LINK, K("geo.layer.track_link"), true, true, true, true},
}};

constexpr const LayerInfo& layer_info(Layer l) noexcept { return kLayers[static_cast<std::size_t>(l)]; }

constexpr bool layers_in_enum_order() noexcept {
  for (std::size_t i = 0; i < kLayers.size(); ++i) {
    if (static_cast<std::size_t>(kLayers[i].layer) != i) return false;
  }
  return true;
}
static_assert(layers_in_enum_order());

constexpr bool layer_applies(Layer l, GeoScreen s) noexcept {
  const LayerInfo& i = layer_info(l);
  switch (s) {
    case GeoScreen::PPI: return i.ppi;
    case GeoScreen::B_SCOPE: return i.b_scope;
    case GeoScreen::C_SCOPE: return i.c_scope;
  }
  return false;
}

// String key of the toggle label on screen s (the C-scope wedge layer is the footprint layer).
constexpr std::string_view layer_label_key(Layer l, GeoScreen s) noexcept {
  if (l == Layer::WEDGES && s == GeoScreen::C_SCOPE) return K("geo.layer.footprints");
  return layer_info(l).key;
}

// The toggles of one screen. Every layer the screen has starts switched on; the truth layer still needs the analyst
// view to be drawn.
class LayerSet {
 public:
  static constexpr LayerSet defaults(GeoScreen s) noexcept {
    LayerSet set;
    for (const LayerInfo& i : kLayers) {
      if (layer_applies(i.layer, s)) set.bits_ |= bit(i.layer);
    }
    return set;
  }
  constexpr bool on(Layer l) const noexcept { return (bits_ & bit(l)) != 0; }
  constexpr void set(Layer l, bool v) noexcept { bits_ = v ? (bits_ | bit(l)) : (bits_ & ~bit(l)); }
  constexpr bool operator==(const LayerSet&) const noexcept = default;

 private:
  static constexpr std::uint32_t bit(Layer l) noexcept { return 1u << static_cast<unsigned>(l); }
  std::uint32_t bits_ = 0;
};

// Whether layer l is drawn: switched on, present on the screen, and for the truth layer the analyst view.
constexpr bool layer_drawn(const LayerSet& set, Layer l, GeoScreen s, bool truth_shown) noexcept {
  return set.on(l) && layer_applies(l, s) && (!layer_info(l).truth || truth_shown);
}

}  // namespace sim::gui::geoview
