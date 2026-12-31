// SPDX-License-Identifier: MIT
// EVENTS screen model (CH13 13.2.10), headless: the 17 events.csv columns (CH12 12.3.3) from the EVENT record store,
// the view rules (live: rows whose minimum level is at most GuiParams::console_level, 13.1.4; replay: every row; operator
// view: the 13.2.10 row and column rules of gui/model/truth_filter.hpp), the user's filters (event, source, track,
// job, class W-* / E-*), text search, the go-to-time look-up, and the screen and exact-copy text of every cell. The
// rows a screen shows are the "events" member of DUMP_VIEW (13.3b.9).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/display/cell_text.hpp"
#include "gui/display/quantity.hpp"
#include "gui/model/gui_params.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/truth_filter.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui::tables {

inline constexpr int kEventColumns = 17;

// Minimum log level (1, 2, 3) of an events.csv row by the CH12 12.3.2 table: the event name, and for WARNING the
// class (W-MONODOMAIN, W-SAMEBIN, W-BACKPRED, W-NUMBOUND are written at L3 only). The levels are the record bus's
// tables (core/records/log_codes.hpp). An event name the table does not list counts as L1 (shown).
int event_min_level(std::string_view event, std::string_view code) noexcept;
// GuiParams::console_level as a level number (the enum order of 13.6.1 is L2, L1, L3).
int console_level_number(ConsoleLevel l) noexcept;

// The screen kind and record unit of an event-dependent argument column (i1, i2, f1, f2, f3) for one event, from the
// CH12 12.3.2 filled-columns column: times and deadlines in µs are TIME, lateness and WCET are DURATION, distances are
// RANGE, angles ANGLE, existence probabilities PROBABILITY, PDEST values DECIBEL; counts, ordinals and identifiers are
// COUNT; other reals PLAIN with their unit (RCS m²).
struct ArgKind {
  display::Quantity quantity;
  std::string_view record_unit;
};
ArgKind event_arg_kind(std::string_view event, std::string_view code, int column) noexcept;

// The view rules of one screen before the user's filters (13.2.10).
struct EventView {
  bool truth_shown = false;  // analyst view: every row and column
  bool replay = false;       // REPLAY, COMPARE: every row of the file
  int console_level = 2;     // live: rows with minimum level <= this
  std::uint32_t columns = 0;  // one bit per column on screen, bit kEventColumns for the event number: the text search
  bool operator==(const EventView&) const = default;
};
EventView event_view_of(const ViewModel& vm) noexcept;

// The 13.2.10 view rules for one EVENT ring element: hidden (level, operator view) or visible with the
// operator-view column blanking.
EventRowView event_row_view(const Cell* row, const StringTable& strings, const EventView& view) noexcept;

// The user's filters (13.2.10: filter event, source, track, job and W-* / E-* class; text search).
struct EventFilter {
  enum class Class : std::uint8_t { ALL, ANY_WARNING, ANY_ERROR, ONE };
  std::string event;                  // "" = every event
  std::string source;                 // "" = every source
  std::optional<std::int64_t> track;  // TrackId
  std::optional<std::uint64_t> job;   // JobId
  Class cls = Class::ALL;
  std::string code;                   // An exact issue code, independently of severity.
  // 13.2.10: an ASCII case-insensitive substring of a value as the list shows it or as events.csv records it. The
  // event, source, reason, code and tag count even while the list does not show them, the target while it is on
  // screen. A text of digits and points also finds the times, IDs and event numbers on screen.
  std::string text;
  bool operator==(const EventFilter&) const = default;
  bool empty() const noexcept { return *this == EventFilter{}; }
};
// A visible row (rv.visible) passes the filters other than the text, which EventIndex searches; blanked columns never
// match.
bool event_passes(const Cell* row, const EventRowView& rv, const StringTable& strings, const EventFilter& f) noexcept;

// What the window adds to the recorded cells of a row.
struct EventLabels {
  const RunStatic* run = nullptr;                                   // the names of the targets
  std::function<std::optional<std::int64_t>(std::size_t)> partner;  // the other target of the W-MINSEP row at a store
                                                                    // position, if known
};

// Screen text of column c (13.4.4): t_us in s (EQ-13-020), IDs and counts as integers, tokens as they are, the
// event-dependent arguments by event_arg_kind with the unit after the number. Blanked or empty cells give "".
std::string event_cell_text(const Cell* row, int c, const EventRowView& rv, const StringTable& strings);
// The text of column c in the event list: the title of the event (for a warning, what it warns about), the name of a
// source, reason, code or target, and event_cell_text for the rest. position is the place of the row in the store.
std::string event_shown_text(const Cell* row, int c, const EventRowView& rv, const StringTable& strings,
                             const EventLabels& labels = {}, std::size_t position = 0);
// The explanation of the event, the reason or the code that column c shows; "" for another column or an unknown code.
// The code of a warning explains its event.
std::string_view event_explanation(const Cell* row, int c, const EventRowView& rv, const StringTable& strings);
// Exact copy of column c: the events.csv text of the cell (REQ-GUI-045); blanked cells copy as "".
display::CellText event_cell_copy(const Cell* row, int c, const EventRowView& rv, const StringTable& strings);
// Column head: the events.csv column name, and the screen unit of fixed-unit columns (t_us is shown in s).
std::string_view event_argument_unit(int column, std::string_view event);
std::string event_display_name(std::string_view token);
std::string event_column_head(int c, std::string_view event = {}, std::string_view code = {});
// DUMP_VIEW "events" row: column names and exact values of the visible columns, in column order.
std::vector<std::pair<std::string_view, std::string>> event_dump_row(const Cell* row, const EventRowView& rv,
                                                                    const StringTable& strings);

// The rows the screen shows, kept up to date from the EVENT store as rows arrive (13.5.2: never re-scan the store per
// frame). Entries keep sequence numbers, so rows the store drops at its cap leave the list from the front.
class EventIndex {
 public:
  struct Entry {
    std::uint64_t seq;
    std::uint32_t blank;  // EventRowView::blank of the row
  };

  void clear();
  // Adds the rows that arrived since the last call; rebuilds from the first kept row when the view rules, the filter,
  // or the store changed (a new run, a replay load).
  void update(const RecordStore& events, const StringTable& strings, const EventView& view, const EventFilter& f,
              const EventLabels& labels = {});

  // True when the list was built for this run, these view rules and this filter (an update then only adds rows).
  bool built_for(const RecordStore& events, const EventView& view, const EventFilter& f) const noexcept {
    return generation_ == events.generation() && view == view_ && f == filter_;
  }
  std::size_t size() const noexcept { return entries_.size() - front_; }
  const Entry& entry(std::size_t k) const noexcept { return entries_[front_ + k]; }
  EventRowView view_of(std::size_t k) const noexcept { return EventRowView{true, entry(k).blank}; }
  // Event names and classes (code) of rows the view rules show, sorted: the choices of the event and class filters.
  const std::vector<std::string>& event_names() const noexcept { return names_; }
  const std::vector<std::string>& codes() const noexcept { return codes_; }
  // Go to time: the first entry whose t_us >= t (size() when none).
  std::size_t first_at_or_after(const RecordStore& events, Time t) const noexcept;
  // Position of the entry with sequence number seq, or nullopt.
  std::optional<std::size_t> position_of(std::uint64_t seq) const noexcept;

 private:
  void add_choice(std::vector<std::string>& set, std::string_view v);

  std::vector<Entry> entries_;
  std::size_t front_ = 0;  // entries before front_ were dropped from the store
  std::vector<std::string> names_, codes_;
  std::uint64_t generation_ = 0;  // of the store; 0: no list yet
  std::uint64_t last_seq_ = 0;
  EventView view_;
  EventFilter filter_;
};

}  // namespace sim::gui::tables
