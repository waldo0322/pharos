// SPDX-License-Identifier: MIT
#include "gui/display/cell_text.hpp"

#include <string_view>

#include "gui/display/number_text.hpp"

namespace sim::gui::display {

CellText cell_exact_text(Cell c, char format, const StringTable& strings) {
  if (c == empty_cell_for(format)) return {};
  switch (format) {
    case 'I': return {std::to_string(cell_as_int(c)), true};
    case 'U': return {std::to_string(c), true};
    case 'B': return {c != 0 ? "1" : "0", true};
    case 'F': return {shortest_text(cell_as_float(c)), true};
    case 'S':
      if (!strings.has(c)) return {std::string(strings.text(c)), false};
      return {std::string(strings.text(c)), true};
    default: return {};
  }
}

std::string cell_screen_text(Cell c, const ColumnInfo& col, const StringTable& strings) {
  return cell_screen_text(c, col, col.quantity, strings);
}

std::string cell_screen_text(Cell c, const ColumnInfo& col, Quantity q, const StringTable& strings) {
  if (c == empty_cell_for(col.format)) return {};
  switch (col.format) {
    case 'I': return quantity_text(cell_as_int(c), q);
    case 'U':
      // JobId and DetectionId: the decimal integer (13.4.4 row "counts, IDs"); they never reach 2^63.
      return std::to_string(c);
    case 'B': return c != 0 ? "1" : "0";
    case 'F': return quantity_text(cell_as_float(c), q);
    case 'S': return std::string(strings.text(c));
    default: return {};
  }
}

std::vector<CellText> row_exact_texts(Ring r, const Cell* row, const StringTable& strings) {
  const std::string_view types = kRingColumnTypes[ring_index(r)];
  std::vector<CellText> out;
  out.reserve(types.size());
  for (std::size_t i = 0; i < types.size(); ++i) out.push_back(cell_exact_text(row[i], types[i], strings));
  return out;
}

CellText row_csv_text(Ring r, const Cell* row, const StringTable& strings) {
  const std::string_view types = kRingColumnTypes[ring_index(r)];
  CellText out;
  for (std::size_t i = 0; i < types.size(); ++i) {
    if (i > 0) out.text += ',';
    const CellText t = cell_exact_text(row[i], types[i], strings);
    if (!t.copyable) return CellText{{}, false};
    out.text += t.text;
  }
  return out;
}

}  // namespace sim::gui::display
