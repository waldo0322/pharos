// SPDX-License-Identifier: MIT
// Hover read-out and exact copy of the beam timeline (CH13 13.2.7, 13.4.4): a look shows its 14 looks.csv columns
// (job_id ... end_cause) with exact values; a queued or running job shows the same columns from its JobRow (the columns
// a looks.csv row would fill only later stay empty); a stop, block or decision report shows its events.csv row. The
// copy text is the exact strings, never the screen text (REQ-GUI-045). An aggregated column also shows its interval
// and the per-kind occupancy numerators of EQ-13-003 (integer us) with the display-only fractions.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "gui/model/record_store.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/panels/gantt/gantt_index.hpp"
#include "gui/panels/gantt/gantt_math.hpp"

namespace sim::gui::gantt {

struct ReadoutRow {
  std::string_view name;   // CH12 column name (never translated)
  std::string text;        // exact text; "" for an empty cell
  std::string_view unit;   // CH12 unit, "" for none
  bool copyable = true;    // false: a string cell whose index has not arrived (13.3b.6)
};

struct Readout {
  std::vector<ReadoutRow> rows;
  void clear() noexcept { rows.clear(); }
  bool empty() const noexcept { return rows.empty(); }
};

std::string_view deadline_outcome(const LookRec& look) noexcept;

// The 14 columns of a looks.csv row.
void look_readout(const LookRec& r, const StringTable& strings, Readout& out);
// The same 14 columns of an unstarted or running job, from its JobRow.
// SPEC-GAP: 13.2.7 defines the read-out for looks.csv rows only; queued and running jobs have none yet.
void job_readout(const JobRow& j, Readout& out);
// All 17 columns of an events.csv row (stops, blocks, decision reports). blank: the columns the operator view shows
// empty (operator_view_event(), 13.2.10), bit c for column c; 0 in the analyst view.
// SPEC-GAP: 13.2.7 lists no read-out for these; 13.4.4 "the nearest record row, every column" is applied.
void event_readout(const std::array<Cell, 17>& row, const StringTable& strings, std::uint32_t blank, Readout& out);
// The operator-view blank mask of an events.csv row (truth_filter.hpp); 0 when truth is shown.
std::uint32_t event_blank_mask(const std::array<Cell, 17>& row, const StringTable& strings, bool truth_shown);

// Exact copy: one line of column names and one line of values, separated by tabs. Empty when a cell cannot be copied
// yet (a string index that has not arrived).
// SPEC-GAP: 13.4.4 says what is copied (the exact strings) but not the layout of a copied row.
std::string readout_copy_text(const Readout& r);

// Aggregated column l of the grid: its interval [a_l, a_{l+1}) and the EQ-13-003 numerators by kind.
struct ColumnReadout {
  Time a = 0;
  Time b = 0;
  Time q = 1;
  KindOcc occ{};
};
ColumnReadout column_readout(const ColumnGrid& g, int l, const KindOcc& occ) noexcept;
// The display-only fraction occ / q with 4 decimals (13.4.4, EQ-13-003); shown with the display mark.
std::string fraction_text(std::int64_t occ, Time q);

}  // namespace sim::gui::gantt
