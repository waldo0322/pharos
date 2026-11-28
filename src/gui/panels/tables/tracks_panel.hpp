// SPDX-License-Identifier: MIT
// The TRACKS screen (CH13 13.2.8) as a shell Panel: filters above a sortable table of the
// model in track_table.hpp, grey rows for ended tracks, row selection into the cross-screen selection (13.2.0), and
// the shortcuts of 13.3.6 (Ctrl+C exact copy of the cell under the mouse or the chosen cell, Ctrl+F to the filters,
// F to the selected track's row). Keeps only its own table state; reads only PanelContext::vm.
#pragma once

#include <memory>
#include <optional>

#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/tables/track_table.hpp"

namespace sim::gui::tables {

class TracksPanel final : public RunObservation {
 public:
  void draw(PanelContext& ctx) override;
  void refresh_track(PanelContext& ctx, RunInspection& state) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

  Restore bookmark() override {
    return [this, restore = remember(filter_, chosen_, columns_), col = model_.sort_column(), desc = model_.sort_descending()] {
      restore();
      model_.set_sort(col, desc);
    };
  }

  const TrackTableModel& model() const noexcept { return model_; }

 private:
  struct CellKey {
    TrackId id = 0;
    bool ended = false;
    TrackCol col = TrackCol::ID;
    bool valid = false;
  };
  void draw_filters(PanelContext& ctx);
  void draw_table(PanelContext& ctx, float footer);
  void draw_footer(PanelContext& ctx);
  const TrackTableRow* find(const CellKey& k) const noexcept;

  TrackTableModel model_;
  std::optional<bool> last_stretch_;
  TrackFilter filter_;
  CellKey chosen_;   // last click
  std::uint32_t columns_ = (1u << static_cast<unsigned>(TrackCol::ID)) | (1u << static_cast<unsigned>(TrackCol::STATUS)) |
      (1u << static_cast<unsigned>(TrackCol::RANGE)) | (1u << static_cast<unsigned>(TrackCol::NEXT_DEADLINE)) |
      (1u << static_cast<unsigned>(TrackCol::SLACK));
  bool focus_filter_ = false;
  bool scroll_to_selection_ = false;
  TrackId last_revealed_ = 0;
};

}  // namespace sim::gui::tables

namespace sim::gui::panels {
std::unique_ptr<Panel> make_tracks_panel();
}  // namespace sim::gui::panels
