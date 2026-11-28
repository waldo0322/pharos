// SPDX-License-Identifier: MIT
// A CSV log of a run folder kept as text (CH12 12.2.1, INF-SERIAL-v1), for the RESULTS screen (CH13 13.2.12): the
// header names and the bytes of every cell. The exact copy of a cell is those bytes (REQ-GUI-045); the screen text is
// made from them by the 13.4.4 rules. The format has no quotes, so a cell is the bytes between two commas; columns
// are found by their header names, so a later MINOR schema version with added columns still reads.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sim::gui::results {

class CsvText {
 public:
  // Header row, then one row per line. Lines end with LF; a CR before the LF is dropped and the LF after the last row
  // may be missing. nullopt (and *error, "line <n>: <what>") for an empty file or a row whose cell count differs from
  // the header's.
  static std::optional<CsvText> parse(std::string bytes, std::string* error = nullptr);

  std::size_t columns() const noexcept { return header_.size(); }
  std::size_t rows() const noexcept { return header_.empty() ? 0 : cells_.size() / header_.size(); }
  std::string_view header(std::size_t col) const noexcept { return view(header_[col]); }
  std::optional<std::size_t> column(std::string_view name) const noexcept;
  std::string_view cell(std::size_t row, std::size_t col) const noexcept { return view(cells_[row * columns() + col]); }
  // The cell of the named column; "" when the file has no such column.
  std::string_view at(std::size_t row, std::string_view name) const noexcept;
  // A whole row as the file has it (cells joined by commas, no line end): the exact copy of a record row.
  std::string row_text(std::size_t row) const;

 private:
  struct Span {
    std::uint32_t off = 0;
    std::uint32_t len = 0;
  };
  std::string_view view(Span s) const noexcept { return std::string_view(bytes_).substr(s.off, s.len); }

  std::string bytes_;
  std::vector<Span> header_;
  std::vector<Span> cells_;   // rows x columns
};

// A cell as a value: a decimal integer (no sign but '-', no fraction or exponent), or any finite binary64 text
// (std::from_chars, the whole cell). nullopt for an empty cell or other text.
std::optional<std::int64_t> cell_int(std::string_view cell) noexcept;
std::optional<double> cell_real(std::string_view cell) noexcept;

}  // namespace sim::gui::results
