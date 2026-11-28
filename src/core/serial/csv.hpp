// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/serial/csv.hpp (sim_serial). CSV value formatting of CH12 12.2.1 (INF-SERIAL-v1): comma separator,
// LF line ends (also after the last row), no quotes, integers in decimal, booleans 0 and 1, real numbers by
// EQ-12-001, absent values as empty cells, string cells restricted to ^[A-Za-z0-9_.:+-]*$.
// The file writer (open, rename, E-IO) belongs to sim_log (CH02 2.1.3); this header only builds the bytes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace sim::serial {

// CH12 12.2.1 string cell rule (tokens, IDs, ID:VARIANT references, parameter keys, lower-case hex hashes).
bool is_csv_token(std::string_view s) noexcept;

// Header row: the column names joined by commas, then LF.
std::string csv_header(std::span<const std::string_view> names);

// One data row. Cells are added left to right; finish() appends the LF.
// The failing adders append nothing and return false; the caller raises E-NUM for a non-finite real
// (CH02 2.4b.4) and E-IO with rule CSV_TOKEN, message "<file> <column>", for a bad string cell (CH12 12.2.1).
class CsvRow {
 public:
  void clear() noexcept;
  void add_int(std::int64_t v);
  void add_uint(std::uint64_t v);
  void add_bool(bool b);
  [[nodiscard]] bool add_float(double x);            // EQ-12-001; false for NaN and +-inf
  // Fields that CH12 12.2.1 lets carry "no value" as NaN (LookOutcome.y_dwell, nis, pd_hat_used, ...): NaN gives an
  // empty cell; +-inf still returns false.
  [[nodiscard]] bool add_float_or_absent(double x);
  [[nodiscard]] bool add_token(std::string_view s);  // false when s breaks the 12.2.1 string rule
  void add_absent();                                 // empty cell
  std::size_t cells() const noexcept { return cells_; }
  const std::string& text() const noexcept { return line_; }
  // Ends the row with LF and returns it; the row can then be appended to the file buffer and cleared.
  const std::string& finish();

 private:
  void separator();
  std::string line_;
  std::size_t cells_ = 0;
};

}  // namespace sim::serial
