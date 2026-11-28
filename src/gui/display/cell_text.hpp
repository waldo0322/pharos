// SPDX-License-Identifier: MIT
// Decoder of record-store cells (CH13 13.1.4, 13.4.4): the inverse of the 8-byte cell
// encoding, giving the exact copy text, which equals the CSV cell (REQ-GUI-045), and the screen text by the column's
// quantity kind. Empty markers give the empty string in both (never 0). A string index that has not arrived yet
// shows "?" and cannot be copied (13.3b.6).
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "gui/display/ring_columns.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/ring.hpp"

namespace sim::gui::display {

struct CellText {
  std::string text;
  bool copyable = true;  // false only for a string index the table does not hold yet
};

// Exact copy text of a cell of format letter f (kRingColumnTypes): int64 and uint64 decimal, bool 0 or 1, float64
// by CH12 EQ-12-001, enum and string columns the token from the string table.
CellText cell_exact_text(Cell c, char format, const StringTable& strings);
// Screen text of a cell of column col: the 13.4.4 rule of col.quantity (or of q when given).
std::string cell_screen_text(Cell c, const ColumnInfo& col, const StringTable& strings);
std::string cell_screen_text(Cell c, const ColumnInfo& col, Quantity q, const StringTable& strings);

// Every cell of one ring element (kRingColumns[r] cells) as exact copy text: the hover read-out of 13.4.4 shows the
// nearest record row's columns this way (with ring_columns(r)[i].name), and Ctrl+C copies them.
std::vector<CellText> row_exact_texts(Ring r, const Cell* row, const StringTable& strings);

// The exact copy of a whole row in CSV form (cells joined by ',', no line end); empty text and copyable = false when
// a string cell is not available yet.
CellText row_csv_text(Ring r, const Cell* row, const StringTable& strings);

}  // namespace sim::gui::display
