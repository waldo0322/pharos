// SPDX-License-Identifier: MIT
#include "gui/replay/csv_load.hpp"

#include <charconv>
#include <cmath>
#include <system_error>

namespace sim::gui::replay {

using core::records::ColType;
using core::records::FileSchema;

std::uint64_t StringInterner::intern(std::string_view s) {
  if (const auto it = index_.find(s); it != index_.end()) return it->second;
  items_.emplace_back(s);
  const std::uint64_t id = items_.size();
  index_.emplace(items_.back(), id);
  return id;
}

std::optional<std::uint64_t> StringInterner::find(std::string_view s) const {
  if (const auto it = index_.find(s); it != index_.end()) return it->second;
  return std::nullopt;
}

void StringInterner::export_to(StringTable& t) const {
  StringIncrement inc;
  std::size_t bytes = 0;
  for (const std::string& s : items_) bytes += s.size();
  inc.bytes.reserve(bytes);
  inc.entries.reserve(items_.size());
  for (std::size_t i = 0; i < items_.size(); ++i) {
    inc.entries.push_back(StringEntry{i + 1, static_cast<std::uint32_t>(inc.bytes.size()),
                                      static_cast<std::uint32_t>(items_[i].size())});
    inc.bytes += items_[i];
  }
  inc.str_head = items_.size();
  t.merge(inc);
  t.close();
}

char format_letter(ColType t) noexcept {
  switch (t) {
    case ColType::INT64: return 'I';
    case ColType::UINT64: return 'U';
    case ColType::FLOAT64: return 'F';
    case ColType::BOOL: return 'B';
    case ColType::STRING:
    case ColType::ENUM: return 'S';
  }
  return 'S';
}

bool encode_cell(std::string_view text, ColType t, StringInterner& strings, Cell& out) {
  if (text.empty()) {
    out = empty_cell_for(format_letter(t));
    return true;
  }
  const char* b = text.data();
  const char* e = b + text.size();
  switch (t) {
    case ColType::INT64: {
      std::int64_t v = 0;
      const auto r = std::from_chars(b, e, v);
      if (r.ec != std::errc{} || r.ptr != e) return false;
      out = cell_int(v);
      return true;
    }
    case ColType::UINT64: {
      std::uint64_t v = 0;
      const auto r = std::from_chars(b, e, v);
      if (r.ec != std::errc{} || r.ptr != e) return false;
      out = cell_uint(v);
      return true;
    }
    case ColType::FLOAT64: {
      double v = 0.0;
      const auto r = std::from_chars(b, e, v, std::chars_format::general);
      if (r.ec != std::errc{} || r.ptr != e || std::isnan(v) || std::isinf(v)) return false;
      out = cell_float(v);
      return true;
    }
    case ColType::BOOL:
      if (text == "0" || text == "1") {
        out = cell_bool(text == "1");
        return true;
      }
      return false;
    case ColType::STRING:
    case ColType::ENUM:
      out = cell_string(strings.intern(text));
      return true;
  }
  return false;
}

std::optional<CsvError> parse_csv(std::string_view content, const FileSchema& schema, StringInterner& strings,
                                  const RowFn& row, const std::atomic<bool>* cancel,
                                  std::atomic<std::uint64_t>* bytes_done, const AddedColumn* added) {
  constexpr std::size_t kPollRows = 4096;
  std::size_t n_cols = schema.columns.size();   // cells per row of this file
  const std::size_t header_end = content.find('\n');
  if (header_end == std::string_view::npos) return CsvError{0, "the column headings are missing"};
  const std::string_view header = content.substr(0, header_end);
  std::vector<Cell> cells(n_cols);
  if (header != schema.header) {
    // The same header row without ",<name of the added column>".
    if (added == nullptr || header.size() + 1 + added->name.size() != schema.header.size() ||
        !schema.header.starts_with(header) || !schema.header.ends_with(added->name)) {
      return CsvError{1, "the column headings do not match this recording format"};
    }
    if (!added->may_be_absent) return CsvError{1, "the column " + std::string(added->name) + " is missing"};
    cells[--n_cols] = added->value;
    added = nullptr;
  }
  if (content.back() != '\n') return CsvError{0, "the last row is incomplete"};
  std::size_t pos = header_end + 1;
  std::size_t line = 1;
  std::size_t reported = 0;
  if (bytes_done != nullptr) {
    bytes_done->fetch_add(pos, std::memory_order_relaxed);
    reported = pos;
  }
  while (pos < content.size()) {
    ++line;
    const std::size_t end = content.find('\n', pos);  // never npos: the content ends with LF
    const std::string_view text = content.substr(pos, end - pos);
    std::size_t c = 0;
    std::size_t start = 0;
    for (;;) {
      const std::size_t comma = text.find(',', start);
      const std::string_view cell = text.substr(start, comma == std::string_view::npos ? text.npos : comma - start);
      if (c >= n_cols) return CsvError{line, "more cells than columns"};
      if (cell.empty() && added != nullptr && schema.columns[c].name == added->name) {
        return CsvError{line, "column " + std::string(added->name) + " has no value"};
      }
      if (!encode_cell(cell, schema.columns[c].type, strings, cells[c])) {
        return CsvError{line, "column " + std::to_string(c + 1) + " contains an invalid value"};
      }
      ++c;
      if (comma == std::string_view::npos) break;
      start = comma + 1;
    }
    if (c != n_cols) return CsvError{line, "fewer cells than columns"};
    row(cells);
    pos = end + 1;
    if (line % kPollRows == 0) {
      if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) return CsvError{line, "cancelled"};
      if (bytes_done != nullptr) {
        bytes_done->fetch_add(pos - reported, std::memory_order_relaxed);
        reported = pos;
      }
    }
  }
  if (bytes_done != nullptr) bytes_done->fetch_add(pos - reported, std::memory_order_relaxed);
  return std::nullopt;
}

}  // namespace sim::gui::replay
