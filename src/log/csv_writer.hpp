// SPDX-License-Identifier: MIT
// src/log/csv_writer.hpp (sim_log). The CSV log writer of CH12 12.2.1 and 12.2.7: the header row from the schema, one
// text row per cell row, buffered writes, and the values of manifest log.files (data rows, bytes on disk, SHA-256 of
// the bytes on disk and of the content handed to the writer).
// Also the cell check that every row passes before it reaches a tap or a writer: the cell type of the column, an
// empty cell (no value, or an empty string) only where the schema allows it, finite reals, the CH12 12.2.1 string rule
// and the enum token set.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include <pharos/types.hpp>

#include "core/hash/sha256.hpp"
#include "core/records/log_schema.hpp"
#include "core/records/row_view.hpp"
#include "core/serial/csv.hpp"

namespace sim::log {

// --- cell check --------------------------------------------------------------------------------------------------

enum class CellFault : std::uint8_t {
  NONE = 0,
  TYPE = 1,        // the cell holds another type than the column (E-RES INTERNAL)
  MISSING = 2,     // empty cell or empty string in a column that is not nullable (E-RES INTERNAL)
  NONFINITE = 3,   // NaN or +-Inf in a float64 column (E-NUM NONFINITE, CH12 12.2.1, CH02 2.4b.4)
  TOKEN = 4,       // a string breaks ^[A-Za-z0-9_.:+-]*$ (E-IO CSV_TOKEN, CH12 12.2.1)
  ENUM = 5,        // a token outside the schema's enum set (E-RES INTERNAL)
};

CellFault check_cell(const core::records::ColumnSpec& col, const core::Cell& cell) noexcept;

// Checks cells against the columns first_col .. first_col + cells.size() - 1 (1-based) of schema s and ends the run on
// the first fault: RunAbort with the class and rule of CellFault and the message "<file> <column>", at time t.
void check_cells(const core::records::FileSchema& s, std::uint16_t first_col, std::span<const core::Cell> cells,
                 Time t);

// --- writer --------------------------------------------------------------------------------------------------------

// One entry of manifest log.files (CH12 12.7.1). bytes and sha256 count only the writes that succeeded, so they
// describe the file on disk also after a write failure; rows and sha256_content describe what the writer was given
// (they differ from the disk only in a run that a write failure made ABORT_IO).
struct FileStats {
  std::string path;              // path relative to the run folder: the file name
  std::uint64_t rows = 0;        // data rows (header excluded)
  std::uint64_t bytes = 0;       // bytes on disk
  hash::Sha256Digest sha256{};          // SHA-256 of the bytes on disk
  hash::Sha256Digest sha256_content{};  // SHA-256 of the bytes handed to the writer (equal to sha256 once written)
};

class CsvFileWriter {
 public:
  // Creates <folder>/<file> and writes the header row. ok() is false if the file could not be created.
  CsvFileWriter(const std::filesystem::path& folder, const core::records::FileSchema& schema);
  CsvFileWriter(const CsvFileWriter&) = delete;
  CsvFileWriter& operator=(const CsvFileWriter&) = delete;
  ~CsvFileWriter();

  bool ok() const noexcept { return ok_; }
  const core::records::FileSchema& schema() const noexcept { return *schema_; }
  std::uint64_t rows() const noexcept { return rows_; }

  // Appends one row of checked cells (one per column). false on a write failure (the caller raises E-IO).
  bool append(std::span<const core::Cell> cells);
  // Writes what is buffered and closes the file. false on any failure. Call once.
  bool close(FileStats& stats);

 private:
  void content(std::string_view bytes);
  bool flush_disk();

  const core::records::FileSchema* schema_;
  std::filesystem::path path_;
  std::string name_;
  std::ofstream os_;
  serial::CsvRow row_;
  std::string disk_buf_;
  hash::Sha256 sha_disk_;
  hash::Sha256 sha_content_;
  std::uint64_t rows_ = 0;
  std::uint64_t disk_bytes_ = 0;
  bool ok_ = true;
  bool closed_ = false;
};

}  // namespace sim::log
