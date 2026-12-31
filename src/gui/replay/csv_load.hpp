// SPDX-License-Identifier: MIT
// CSV log files of a run folder back to record-store cells (CH13 13.2.15): the text of
// CH12 12.2.1 (header row of the schema, comma separator, LF after every row, empty cell = no value) is read by the
// column formats of the schema table (core/records/log_schema.hpp) into the 8-byte cell encoding of CH13 13.1.4, the
// one the live GUI tap uses: int64 two's complement, uint64 bits, binary64 bits (the CSV text is the shortest
// round-trip form of EQ-12-001, so the bits come back exactly), bool 0 / 1, enum and string columns as indices into a
// string table, and the two empty markers. The string table is built while loading (StringInterner) and handed to
// the record stores at the end.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/records/log_schema.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/ring.hpp"

namespace sim::gui::replay {

// The string index table of one replay index: 1, 2, ... in first-seen order (the replay counterpart of TapStrings).
class StringInterner {
 public:
  std::uint64_t intern(std::string_view s);
  std::optional<std::uint64_t> find(std::string_view s) const;
  std::uint64_t size() const noexcept { return static_cast<std::uint64_t>(items_.size()); }
  std::string_view at(std::uint64_t index) const { return items_[static_cast<std::size_t>(index - 1)]; }
  // Every entry into t (which must be empty or hold a prefix of this table).
  void export_to(StringTable& t) const;

 private:
  struct Hash {
    using is_transparent = void;
    std::size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
  };
  std::vector<std::string> items_;
  std::unordered_map<std::string, std::uint64_t, Hash, std::equal_to<>> index_;
};

// Format letter of a schema column type, the letters of kRingColumnTypes: I int64, U uint64, F float64, B bool,
// S enum or string.
char format_letter(core::records::ColType t) noexcept;

// One CSV cell to a record-store cell. Empty text gives the empty marker of the column (13.1.4). False for text that
// is not a value of the column's type.
bool encode_cell(std::string_view text, core::records::ColType t, StringInterner& strings, Cell& out);

struct CsvError {
  std::size_t line = 0;       // 1-based line of the file (1 = header); 0 for file-level faults
  std::string detail;         // English, fixed template
};

// The last column of a schema that files of an earlier minor version lack, and the value of its cells for such a file.
// In a file that has the column every cell must hold a value.
struct AddedColumn {
  std::string_view name;
  Cell value;
  bool may_be_absent = true;  // false: the file is recorded as a version that has the column
};

// The data rows of one CSV log file, one cell per schema column. row receives each row in file order. The header must
// be the schema's header row, or that row without `added` (may be null) where the column may be absent. Every row must
// have as many cells as the header and end with LF. cancel (may be null) is polled every few thousand rows; a
// cancelled parse returns a CsvError with detail "cancelled". bytes_done (may be null) is advanced by the bytes
// consumed.
using RowFn = std::function<void(std::span<const Cell>)>;
std::optional<CsvError> parse_csv(std::string_view content, const core::records::FileSchema& schema,
                                  StringInterner& strings, const RowFn& row, const std::atomic<bool>* cancel = nullptr,
                                  std::atomic<std::uint64_t>* bytes_done = nullptr, const AddedColumn* added = nullptr);

// Rows of a CSV log file that no ring holds (tracks.csv, targets.csv, truth.csv grid samples, summary.csv, ...).
struct CsvTable {
  const core::records::FileSchema* schema = nullptr;
  std::size_t columns = 0;
  std::vector<Cell> cells;   // rows x columns
  std::size_t rows() const noexcept { return columns == 0 ? 0 : cells.size() / columns; }
  const Cell* row(std::size_t i) const noexcept { return cells.data() + i * columns; }
};

}  // namespace sim::gui::replay
