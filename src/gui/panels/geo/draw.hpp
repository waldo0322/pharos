// SPDX-License-Identifier: MIT
// Dear ImGui side shared by PPI, B-SCOPE and C-SCOPE: the data-to-pixel maps (EQ-13-015 on the PPI, ImPlot's axis
// transform on the scopes), the track, truth and detection layers drawn from a GeoScene with label declutter and
// trail thinning, the wedge, footprint and gate drawing of each screen, the layer menu, the read-out tooltip and the
// per-screen state the three screens keep (no static state: one instance per screen window).
#pragma once

#include "gui/panels/gantt/run_inspection.hpp"
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <imgui.h>

#include "gui/app/panel.hpp"
#include "gui/display/colors.hpp"
#include "gui/display/coords.hpp"
#include "gui/panels/geo/interact.hpp"
#include "gui/panels/geo/layers.hpp"
#include "gui/panels/geo/readout.hpp"
#include "gui/panels/geo/scene.hpp"
#include "gui/panels/geo/view.hpp"

namespace sim::gui::geoview {

class PixelMap {
 public:
  virtual ~PixelMap() = default;
  virtual Vec2d px(Vec2d data) const = 0;
  ImVec2 im(Vec2d data) const;
};

// EQ-13-015.
class PpiMap final : public PixelMap {
 public:
  explicit PpiMap(const display::PpiView& v) : v_(v) {}
  Vec2d px(Vec2d data) const override;
  const display::PpiView& view() const noexcept { return v_; }

 private:
  display::PpiView v_;
};

// ImPlot's axis transform of the current plot (valid between BeginPlot and EndPlot).
class PlotMap final : public PixelMap {
 public:
  Vec2d px(Vec2d data) const override;
};

struct DrawStyle {
  Theme theme = Theme::DARK;
  float scale = 1.0f;  // PanelContext::scale
  float symbol_px() const noexcept { return 5.0f * scale; }
  float line_px() const noexcept { return 1.5f * scale; }
  float pick_px() const noexcept { return 10.0f * scale; }
};

struct LabelItem {
  Vec2d at;              // top left (px)
  std::string text;
  display::Color color;  // a text colour (13.4.3 rule 1)
};
// Draws labels in order; each is moved inside bounds and left out when it overlaps a label already drawn (13.2.5,
// 13.5.2 declutter). occupied holds the boxes drawn so far and receives the new ones.
void place_labels(ImDrawList* dl, std::span<const LabelItem> items, const Box& bounds, std::vector<Box>& occupied, bool adjust = false);

// The layers drawn from the marks of a scene, in this order: trails, ellipses, track-truth links, truth trails,
// detections, velocity leaders, truth symbols, track symbols; then the labels with declutter: TrackIds in ascending
// order, TargetIds, and the S letters of search detections. Appends one pick target per drawn track, truth mark and
// detection; bounds is the plot area, occupied receives the boxes of the drawn labels.
void draw_marks(ImDrawList* dl, const GeoScene& scene, const PixelMap& map, const LayerSet& layers, GeoScreen s,
                bool truth_shown, const DrawStyle& st, const Box& bounds, std::vector<Box>& occupied,
                std::vector<PickTarget>& picks);
void draw_marks(ImDrawList* dl, const GeoScene& scene, const PixelMap& map, const LayerSet& layers, GeoScreen s,
                bool truth_shown, const DrawStyle& st, const Box& bounds, std::vector<Box>& occupied,
                std::vector<PickTarget>& picks, std::span<const LabelItem> boundaries);

// PPI wedges (sector from the origin to MapRanges::beam_m, 13.4.1) and the running look's gate ring piece.
void draw_ppi_wedges(ImDrawList* dl, const GeoScene& scene, const display::PpiView& v, double max_range_m,
                     const DrawStyle& st);
void draw_ppi_gate(ImDrawList* dl, const WedgeItem& g, const display::PpiView& v, const DrawStyle& st);
// B-scope wedges (bands [b_lo, b_hi] from 0 to max range) and gate (the band piece [r_lo, r_hi]).
void draw_bscope_wedges(ImDrawList* dl, const GeoScene& scene, const PixelMap& map, double max_range_m,
                        const DrawStyle& st);
void draw_bscope_gate(ImDrawList* dl, const WedgeItem& g, const PixelMap& map, const DrawStyle& st);
// C-scope beam footprints (EQ-13-017 ellipses about the aim, 64 vertices through the axis transform).
void draw_cscope_footprints(ImDrawList* dl, const GeoScene& scene, const PixelMap& map, const DrawStyle& st);

// A text label in a text colour (13.4.3 rule 1: never a symbol-only colour); returns its box.
Box draw_label(ImDrawList* dl, Vec2d at_px, std::string_view text, display::Color color);

// The layer toggles of screen s as a popup behind one button, and the read-out tooltip.
void layer_menu(LayerSet& layers, GeoScreen s, const Strings& str, bool analyst);
void readout_tooltip(const Readout& r, const Strings& str, Theme theme, const RunStatic* run = nullptr);

// Legend and auxiliary notes below the plot, outside the data area.
std::vector<std::string> note_lines(const GeoScene& scene, const LayerSet& layers, GeoScreen s, bool has_bw,
                                    const Strings& str);
// Reserve the maximum number of legend rows for this width before drawing a map.
float legend_height(float width, float scale, GeoScreen screen, const Strings& strings);
void draw_legend(const GeoScene& scene, const LayerSet& layers, GeoScreen screen, bool analyst,
                 const DrawStyle& style, const Strings& strings, const Box& visible, const MapRanges& ranges,
                 const RadarStatic& radar);

// What each geographic screen keeps between frames. Everything is derived from the view model of the frame, except
// the user's own choices (layers, follow) which are re-seeded at each GuiParams apply moment (gui_epoch, 13.3.1).
struct ScreenState {
  explicit ScreenState(GeoScreen s) : screen(s), layers(LayerSet::defaults(s)) {}
  GeoScreen screen;
  LayerSet layers;
  bool follow = false;
  bool fit_pending = true;

  std::uint64_t epoch = UINT64_MAX;
  display::BeamwidthTables bw;
  GeoScene scene;
  std::vector<PickTarget> picks;
  bool copy_analyst = false;
  std::string copy;  // Recorded payload of the last explicitly selected mark.
  std::uint64_t copied_revision = 0;
  std::int64_t status_wall_us = 0;  // ViewModel::wall_us of the previous map_status call

  // Start of a frame: re-seed on a new apply moment (returns true then) and take the run's beamwidth tables.
  bool sync(const ViewModel& vm);
  void mark_record(const ViewModel& vm, const RunInspection* inspection);
  // Shortcuts of 13.3.6 that every geographic screen handles.
  bool shortcut(PanelShortcut k, PanelContext& ctx);
  // Hover read-out, Ctrl+C text and click selection after the plot was drawn. hit: the element under the mouse.
  void interact(PanelContext& ctx, const std::optional<PickTarget>& hit, bool clicked, bool toggle, RunObservation& pane);
};

// Toolbar shared by the three screens: layers, fit (Home) and follow (F).
void map_status(ScreenState& st, const ViewModel& vm, const RunInspection* inspection, const Strings& str);
void toolbar(ScreenState& st, const PanelContext& ctx);

}  // namespace sim::gui::geoview
