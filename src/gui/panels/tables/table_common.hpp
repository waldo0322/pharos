// SPDX-License-Identifier: MIT
// Pieces shared by the table screens TRACKS (CH13 13.2.8) and EVENTS (13.2.10): the string-refresh clock of 13.3b.7,
// the look-up of a record-store row by its sequence number (13.3b.6), ASCII case-insensitive search, and the column
// head with its unit and display mark (13.4.4). Headless; no Dear ImGui.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "gui/model/record_store.hpp"

namespace sim::gui::tables {

// 13.3b.7 / REQ-GUI-017: the strings of a table change at most GuiParams::text_refresh_hz times per second; between two
// refreshes the screen keeps the strings of the last one.
class RefreshClock {
 public:
  // True when a refresh is due at wall time wall_us: never refreshed, the clock reset, or at least the refresh
  // period of hz since the last refresh.
  bool due(std::int64_t wall_us, double hz) const noexcept;
  void mark(std::int64_t wall_us) noexcept {
    last_ = wall_us;
    armed_ = true;
  }
  void reset() noexcept { armed_ = false; }

 private:
  std::int64_t last_ = 0;
  bool armed_ = false;
};

// ceil(10^6 / hz) µs for GuiParams::text_refresh_hz (range [1, 60], 13.6.1); a value outside the range gives the default 4 Hz.
std::int64_t refresh_period_us(double hz) noexcept;

// Index of the row with sequence number seq in s (rows are kept oldest first with ascending sequence numbers), or
// nullopt when the store does not hold it (dropped by the cap, missed, or not arrived).
std::optional<std::size_t> find_row(const RecordStore& s, std::uint64_t seq) noexcept;
// Index of the first row of s whose sequence number is greater than seq (s.size() when there is none).
std::size_t first_row_after(const RecordStore& s, std::uint64_t seq) noexcept;

// needle occurs in hay, comparing ASCII letters without case (other bytes, UTF-8 included, compare exactly).
// An empty needle occurs everywhere.
bool contains_ascii_nocase(std::string_view hay, std::string_view needle) noexcept;

// Column head of 13.4.4 (units always in the column head): "<label>", "<label> [<unit>]", and for a display-only
// column (13.2.8 "(display)") the mark after it: "<label> [<unit>] (<mark>)".
std::string column_head(std::string_view label, std::string_view unit, std::string_view display_mark);

}  // namespace sim::gui::tables
