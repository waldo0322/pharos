// SPDX-License-Identifier: MIT
// The EVENTS screen (CH13 13.2.10) as a shell Panel. In the display states it shows the
// events.csv rows of the EVENT record store under the view rules and filters of event_table.hpp, with text search,
// go to time, row selection (the row's track joins the cross-screen selection) and the shortcuts of 13.3.6. In
// EDIT and READY the same screen shows the validation messages of the last validation (13.3.4) through
// ValidationMessagesView. Keeps only its own table state; reads only PanelContext::vm.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/tables/event_table.hpp"
#include "gui/panels/tables/table_common.hpp"
#include "gui/panels/tables/validation_table.hpp"

namespace sim::gui::tables {

// The validation-message list of EVENTS in EDIT and READY: class and text filters, the six 10.5.3 columns, row
// choice and Ctrl+C (the cell under the mouse, or the chosen message as its 10.5.3 line).
class ValidationMessagesView {
 public:
  void draw(PanelContext& ctx, std::span<const ValidationMessage> messages);
  std::optional<std::string> copy_text(std::span<const ValidationMessage> messages) const;
  void focus_filter() noexcept { focus_filter_ = true; }

 private:
  ValidationFilter filter_;
  std::optional<std::size_t> chosen_;     // message index
  int chosen_col_ = -1;
  std::optional<std::size_t> hovered_;    // this frame
  int hovered_col_ = -1;
  bool focus_filter_ = false;
};

class EventsPanel final : public RunObservation {
 public:
  void draw(PanelContext& ctx) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

  Restore bookmark() override {
    return [this, restore = remember(filter_, chosen_seq_, chosen_col_, track_text_, job_text_, goto_text_, goto_error_, columns_)] {
      restore();
      scroll_to_.reset();
      replay_positioned_ = false;
    };
  }
  bool find_event(PanelContext& ctx, Time time);
  bool includes_event(const ViewModel& vm, std::size_t row) const override;
  bool reveal_event(PanelContext& ctx, std::uint64_t sequence) override;
  const std::string& find_feedback() const noexcept { return goto_error_; }
  const EventIndex& index() const noexcept { return index_; }
  const EventFilter& filter() const noexcept { return filter_; }

 private:
  EventView view_of(const ViewModel& vm) const noexcept;  // with the columns on screen
  EventLabels labels_of(const ViewModel& vm) const;       // uses vm: valid as long as it is
  bool draw_filters(PanelContext& ctx);  // true: go to the entered time
  void draw_table(PanelContext& ctx, float height);
  void draw_footer(PanelContext& ctx);
  void go_to_time(PanelContext& ctx);
  void select_event(PanelContext& ctx, std::size_t k, int col, bool seek = true);

  mutable EventIndex index_;  // includes_event brings it up to date for a filter that no frame has drawn yet
  std::array<float, kEventColumns> visible_widths_{};
  std::array<float, kEventColumns> grown_widths_{};  // the widths that the values on screen gave their columns
  bool compact_ = true;  // the last layout had only the standard columns, and the events filled the list
  EventFilter filter_;
  RefreshClock clock_;
  std::string track_text_, job_text_, goto_text_;
  std::string goto_error_;
  int last_draw_frame_ = -1;
  std::uint64_t chosen_seq_ = 0;
  int chosen_col_ = -1;
  bool replay_positioned_ = false;
  std::optional<std::size_t> scroll_to_;  // index entry to bring into view
  std::uint32_t columns_ = (1u << kEvTime) | (1u << kEvEvent) | (1u << kEvTarget) | (1u << kEvTrack);
  bool focus_filter_ = false;
  ValidationMessagesView validation_;
};

}  // namespace sim::gui::tables

namespace sim::gui::panels {
std::unique_ptr<Panel> make_events_panel();
}  // namespace sim::gui::panels
