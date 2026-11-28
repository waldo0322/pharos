// SPDX-License-Identifier: MIT
#include "gui/panels/results/csv_text.hpp"

#include <charconv>
#include <cmath>
#include <limits>
#include <system_error>
#include <utility>

namespace sim::gui::results {

std::optional<CsvText> CsvText::parse(std::string bytes, std::string* error) {
  auto fail = [&](std::size_t line, const std::string& what) -> std::optional<CsvText> {
    if (error != nullptr) *error = "line " + std::to_string(line) + ": " + what;
    return std::nullopt;
  };
  if (bytes.size() >= std::numeric_limits<std::uint32_t>::max()) return fail(0, "file too large");
  CsvText t;
  t.bytes_ = std::move(bytes);
  const std::string_view s(t.bytes_);
  std::size_t pos = 0;
  std::size_t line = 0;
  std::vector<Span> row;
  while (pos < s.size()) {
    ++line;
    std::size_t end = s.find('\n', pos);
    if (end == std::string_view::npos) end = s.size();
    std::size_t stop = end;
    if (stop > pos && s[stop - 1] == '\r') --stop;
    row.clear();
    std::size_t a = pos;
    for (;;) {
      const std::size_t comma = s.find(',', a);
      const std::size_t b = (comma == std::string_view::npos || comma > stop) ? stop : comma;
      row.push_back(Span{static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b - a)});
      if (b == stop) break;
      a = b + 1;
    }
    if (line == 1) {
      if (stop == pos) return fail(line, "empty header row");
      t.header_ = row;
    } else if (row.size() != t.header_.size()) {
      if (stop == pos && end == s.size()) break;  // nothing after the last LF
      return fail(line, std::to_string(row.size()) + " cells, header has " + std::to_string(t.header_.size()));
    } else {
      t.cells_.insert(t.cells_.end(), row.begin(), row.end());
    }
    pos = end + 1;
  }
  if (t.header_.empty()) return fail(1, "no header row");
  return t;
}

std::optional<std::size_t> CsvText::column(std::string_view name) const noexcept {
  for (std::size_t c = 0; c < header_.size(); ++c) {
    if (view(header_[c]) == name) return c;
  }
  return std::nullopt;
}

std::string_view CsvText::at(std::size_t row, std::string_view name) const noexcept {
  const std::optional<std::size_t> c = column(name);
  return c ? cell(row, *c) : std::string_view();
}

std::string CsvText::row_text(std::size_t row) const {
  std::string s;
  for (std::size_t c = 0; c < columns(); ++c) {
    if (c > 0) s += ',';
    s += cell(row, c);
  }
  return s;
}

std::optional<std::int64_t> cell_int(std::string_view cell) noexcept {
  if (cell.empty()) return std::nullopt;
  std::int64_t v = 0;
  const std::from_chars_result r = std::from_chars(cell.data(), cell.data() + cell.size(), v);
  if (r.ec != std::errc{} || r.ptr != cell.data() + cell.size()) return std::nullopt;
  return v;
}

std::optional<double> cell_real(std::string_view cell) noexcept {
  if (cell.empty()) return std::nullopt;
  double v = 0.0;
  const std::from_chars_result r = std::from_chars(cell.data(), cell.data() + cell.size(), v);
  if (r.ec != std::errc{} || r.ptr != cell.data() + cell.size() || !std::isfinite(v)) return std::nullopt;
  return v;
}

}  // namespace sim::gui::results
