// SPDX-License-Identifier: MIT
// Mouse read-out and exact copy of the geographic screens (CH13 13.4.4): the record row nearest to the mouse with all
// its columns as exact values (the CSV text, REQ-GUI-045), display-only values with the "display" mark and their EQ
// ID, and the Ctrl+C text (13.3.6). Truth columns (truth_*) appear only in the analyst view (13.2.6, REQ-GUI-022).
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gui/display/ring_columns.hpp"
#include "gui/model/ring.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/truth_filter.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/geo/interact.hpp"
#include "gui/panels/geo/scene.hpp"

namespace sim::gui::geoview {

struct ReadoutLine {
  std::string name;   // CH12 column name (the unit is part of the name)
  std::string value;  // exact text; "?" for a string that has not arrived
  bool copyable = true;
  std::string_view unit;
  bool analyst = false;
};

struct Readout {
  std::string title;
  std::string note;                // display-only values with the display mark and the EQ ID, or empty
  std::vector<ReadoutLine> lines;  // record columns in schema order
  std::optional<std::pair<Ring, std::uint64_t>> record_row;
  std::string copy;                // Ctrl+C text: "name<TAB>value" lines of the copyable columns
  bool truth = false;              // the read-out shows a truth value (TRUTH badge)
  bool empty() const noexcept { return title.empty() && lines.empty(); }
};

// Truth-derived columns (13.2.6, 13.3.2) are those of truth_column() in gui/model/truth_filter.hpp: only the analyst
// view shows them.

// Appends the columns of one record row of ring r as exact values; in the operator view without the truth columns.
void append_record(Ring r, const Cell* row, const StringTable& strings, bool truth_shown, Readout& out);

// Builds the copy text from the lines (and keeps an existing display-only copy prefix).
void finish_copy(Readout& out);

// The read-out of a picked element: a track (its newest LOOK record and its display position, EQ-13-024), a truth
// mark (its truth record and display position, EQ-13-028), a detection (its DET record) or a wedge (its DWELL record,
// or the aim of a running dwell whose record has not arrived).
Readout make_readout(const PickTarget& hit, const ViewModel& vm, const GeoScene& scene, const Strings& str);

}  // namespace sim::gui::geoview
