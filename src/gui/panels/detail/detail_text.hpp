// SPDX-License-Identifier: MIT
// Text of the TARGET-DETAIL screen (CH13 13.2.11, 13.4.4): the exact read-out of the record row under the mouse, the
// Ctrl+C copy of the value under the mouse, "copy data" (the visible series as CSV), the window headers, and the
// refresh limit of numeric strings (13.3b.7, REQ-GUI-017). Headless; record values are copied as their CSV text
// (REQ-GUI-045), never as screen text.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/record_store.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/detail/detail_plots.hpp"
#include "gui/panels/detail/detail_windows.hpp"
#include "gui/panels/detail/track_series.hpp"

namespace sim::gui::detail {

// "Exact values": every column of the row as its exact CSV text, in column order. The operator view leaves out the
// truth columns (column_visible); a DWELL_TRUTH row has no operator read-out at all.
struct ReadoutCell {
  std::string_view name;  // CH12 column name
  std::string text;       // exact text ("" for an empty cell, "?" for a string that has not arrived)
  std::string_view unit;
};
std::vector<ReadoutCell> readout_cells(Ring r, const Cell* row, const StringTable& strings, bool truth_shown);

// The row of a store by sequence number, or nullptr when the store no longer keeps it.
const Cell* row_by_seq(const RecordStore& store, std::uint64_t seq) noexcept;

// Ctrl+C on a point (13.4.4): the exact CSV text of the cell behind it; the derived look length (end_us - start_us,
// display-only, CH08 EQ-08-001) gives the shortest round-trip text with its EQ ID. nullopt when the row is gone or a
// string cell has not arrived.
std::optional<std::string> point_copy_text(SeriesId s, const Point& p, const RecordStores& stores);

// "Copy data" of one plot: the rows behind the points of the shown series inside [t_lo, t_hi] and not after t_cut, as
// INF-SERIAL-v1 CSV (comma, LF, header line). Columns: the ring's time column (t_term_us or start_us), track_id,
// job_id (dwells.csv also idx), then the record columns of the shown series in the order of the 13.2.11 source columns.
// Cells are the exact CSV texts; rows are in store order (time order); a row whose string cells have not all arrived
// is left out.
struct ShownSeries {
  const TrackSeries* track;
  SeriesId series;
};
std::string copy_data_csv(PlotId plot, std::span<const ShownSeries> shown, Time t_lo, Time t_hi, Time t_cut,
                          const RecordStores& stores);

// Window header: "Track 12 · CONFIRMED · aircraft · 245 look records" (rows up to the display time) or
// "Target 3 (T3, aircraft) · tracks 12, 15".
std::string window_header(const WindowKey& key, const ViewModel& vm, const Strings& str, const HistoryIndex& index);

// Notice under the header when the stores lost or dropped rows of this screen (13.3b.6, REQ-GUI-027); "" otherwise.
std::string history_notice(const RecordStores& stores, bool truth_shown, const Strings& str);

// 13.3b.7: numeric strings change at most GuiParams::text_refresh_hz times per second; in between the old text stays.
class RefreshGate {
 public:
  // True when a new string may be shown at wall-clock time wall_us (always on the first call); then restarts the wait.
  bool due(std::int64_t wall_us, double refresh_hz) noexcept;
  void reset() noexcept { started_ = false; }

 private:
  bool started_ = false;
  std::int64_t last_us_ = 0;
};
// Minimum interval between two string changes in us: llround(1e6 / hz), at least 1.
std::int64_t refresh_period_us(double refresh_hz) noexcept;

}  // namespace sim::gui::detail
