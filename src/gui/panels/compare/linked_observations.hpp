// SPDX-License-Identifier: MIT
#pragma once

#include "gui/panels/compare/compare_session.hpp"
#include "gui/panels/gantt/gantt_frame.hpp"
#include "gui/panels/gantt/gantt_panel.hpp"
#include "gui/panels/gantt/gantt_readout.hpp"
#include "gui/panels/geo/draw.hpp"
#include "gui/panels/geo/view.hpp"
#include "gui/panels/tables/track_table.hpp"

namespace sim::gui::compare {

// Geometry, axes and column choices belong to the pair. Records and their indexes belong to their side.
struct LinkedSettings {
  int view = 0;
  gantt::ViewState timeline;
  geoview::LayerSet layers = geoview::LayerSet::defaults(geoview::GeoScreen::PPI);
  PpiRangeAxis axis = PpiRangeAxis::SLANT;
  geoview::PpiCamera camera;
  bool fit = true, follow = false;
  tables::TrackFilter filter;
  tables::TrackCol sort = tables::TrackCol::ID;
  bool descending = false;
  std::uint32_t columns = 0;
  LinkedSettings();
};
struct LinkedRow {
  std::unique_ptr<panels::TimelinePanel> timeline;
  geoview::ScreenState map{geoview::GeoScreen::PPI};
  tables::TrackTableModel tracks;
  RunInspection inspection;
  bool queue = false;
};
class LinkedObservations {
 public:
  LinkedSettings settings;
  std::array<LinkedRow, 2> rows;
  Side active = Side::A;
  bool details = true;
  std::array<float, 3> list_width_fraction{.68f, .68f, .68f};
  void controls(PanelContext& ctx, CompareSession& pair);
  void draw(PanelContext& ctx, CompareSession& pair, Side side, RunObservation& owner);
  void draw_detail(PanelContext& ctx);
  bool shortcut(PanelShortcut key, PanelContext& ctx, CompareSession& pair);

 private:
  bool focus_track_filters_ = false;
  void timeline(PanelContext& ctx, CompareSession& pair, Side side);
  void map(PanelContext& ctx, CompareSession& pair, Side side, RunObservation& owner);
  void tracks(PanelContext& ctx, CompareSession& pair, Side side);
};
}  // namespace sim::gui::compare
