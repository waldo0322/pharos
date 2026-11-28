// SPDX-License-Identifier: MIT
// src/log/csv_writer.cpp (sim_log). CH12 12.2.1 cells and rows, 12.2.7 file writing.
#include "log/csv_writer.hpp"

#include <cmath>
#include <variant>

#include "core/errors.hpp"

namespace sim::log {

namespace rec = core::records;

namespace {

constexpr std::size_t kDiskBuffer = std::size_t{1} << 16;   // 64 KiB writes; not normative (CH12 12.2.7)

template <class T>
bool holds(const core::Cell& c) {
  return std::holds_alternative<T>(c);
}

}  // namespace

CellFault check_cell(const rec::ColumnSpec& col, const core::Cell& cell) noexcept {
  if (holds<std::monostate>(cell)) return col.nullable ? CellFault::NONE : CellFault::MISSING;
  switch (col.type) {
    case rec::ColType::INT64: return holds<std::int64_t>(cell) ? CellFault::NONE : CellFault::TYPE;
    case rec::ColType::UINT64: return holds<std::uint64_t>(cell) ? CellFault::NONE : CellFault::TYPE;
    case rec::ColType::BOOL: return holds<bool>(cell) ? CellFault::NONE : CellFault::TYPE;
    case rec::ColType::FLOAT64:
      if (!holds<double>(cell)) return CellFault::TYPE;
      return std::isfinite(std::get<double>(cell)) ? CellFault::NONE : CellFault::NONFINITE;
    case rec::ColType::STRING: {
      if (!holds<std::string_view>(cell)) return CellFault::TYPE;
      const std::string_view v = std::get<std::string_view>(cell);
      // CH12 12.2.1: a missing value is an empty cell, so an empty string is one too.
      if (v.empty()) return col.nullable ? CellFault::NONE : CellFault::MISSING;
      return serial::is_csv_token(v) ? CellFault::NONE : CellFault::TOKEN;
    }
    case rec::ColType::ENUM: {
      if (!holds<std::string_view>(cell)) return CellFault::TYPE;
      const std::string_view v = std::get<std::string_view>(cell);
      for (const std::string_view t : col.tokens) {
        if (t == v) return CellFault::NONE;
      }
      return CellFault::ENUM;
    }
  }
  return CellFault::TYPE;
}

// CH12 12.2.1: a non-finite real is E-NUM NONFINITE, a string outside the token rule E-IO CSV_TOKEN; a cell of another
// type than its column, an empty cell in a column that is not nullable and an enum token outside the schema's set are
// producer defects, E-RES INTERNAL.
void check_cells(const rec::FileSchema& s, std::uint16_t first_col, std::span<const core::Cell> cells, Time t) {
  for (std::size_t i = 0; i < cells.size(); ++i) {
    const rec::ColumnSpec& col = s.columns[first_col - 1u + i];
    switch (check_cell(col, cells[i])) {
      case CellFault::NONE: break;
      case CellFault::NONFINITE:
        core::abort_run(core::ErrorClass::NUM, t, "NONFINITE", "{} {}", s.file, col.name);
      case CellFault::TOKEN:
        core::abort_run(core::ErrorClass::IO, t, "CSV_TOKEN", "{} {}", s.file, col.name);
      case CellFault::TYPE:
        core::abort_run(core::ErrorClass::RES, t, "INTERNAL", "{} {}: cell type", s.file, col.name);
      case CellFault::MISSING:
        core::abort_run(core::ErrorClass::RES, t, "INTERNAL", "{} {}: empty cell", s.file, col.name);
      case CellFault::ENUM:
        core::abort_run(core::ErrorClass::RES, t, "INTERNAL", "{} {}: token outside the schema", s.file, col.name);
    }
  }
}

CsvFileWriter::CsvFileWriter(const std::filesystem::path& folder, const rec::FileSchema& schema)
    : schema_(&schema), name_(schema.file) {
  path_ = folder / std::filesystem::path(name_);   // ASCII file name
  os_.open(path_, std::ios::binary | std::ios::out | std::ios::trunc);
  ok_ = os_.is_open();
  disk_buf_.reserve(kDiskBuffer + 4096);
  std::string header(schema.header);
  header += '\n';
  content(header);
}

CsvFileWriter::~CsvFileWriter() = default;

void CsvFileWriter::content(std::string_view bytes) {
  sha_content_.update(bytes);
  disk_buf_.append(bytes);
  if (disk_buf_.size() >= kDiskBuffer) ok_ = flush_disk() && ok_;
}

bool CsvFileWriter::flush_disk() {
  if (disk_buf_.empty()) return true;
  bool written = false;
  if (os_.is_open() && os_) {
    os_.write(disk_buf_.data(), static_cast<std::streamsize>(disk_buf_.size()));
    os_.flush();   // the stream's own buffer too, so that a failed write shows here and not at close
    written = static_cast<bool>(os_);
  }
  // log.files bytes and sha256 describe the bytes that reached the file (CH12 12.7.1 "bytes on disk").
  if (written) {
    sha_disk_.update(disk_buf_);
    disk_bytes_ += disk_buf_.size();
  }
  disk_buf_.clear();
  return written;
}

bool CsvFileWriter::append(std::span<const core::Cell> cells) {
  if (!ok_ || closed_) return false;
  row_.clear();
  for (const core::Cell& c : cells) {
    bool ok = true;
    if (const auto* i = std::get_if<std::int64_t>(&c)) {
      row_.add_int(*i);
    } else if (const auto* u = std::get_if<std::uint64_t>(&c)) {
      row_.add_uint(*u);
    } else if (const auto* d = std::get_if<double>(&c)) {
      ok = row_.add_float(*d);
    } else if (const auto* b = std::get_if<bool>(&c)) {
      row_.add_bool(*b);
    } else if (const auto* s = std::get_if<std::string_view>(&c)) {
      ok = row_.add_token(*s);
    } else {
      row_.add_absent();
    }
    if (!ok) return false;   // a value the CH12 12.2.1 text cannot hold (check_cells refuses these first)
  }
  content(row_.finish());
  ++rows_;
  return ok_;
}

bool CsvFileWriter::close(FileStats& stats) {
  if (closed_) return false;
  closed_ = true;
  ok_ = flush_disk() && ok_;
  if (os_.is_open()) {
    os_.flush();
    ok_ = ok_ && static_cast<bool>(os_);
    os_.close();
    ok_ = ok_ && !os_.fail();
  }
  stats.path = name_;
  stats.rows = rows_;
  stats.bytes = disk_bytes_;
  stats.sha256 = sha_disk_.finish();
  stats.sha256_content = sha_content_.finish();
  return ok_;
}

}  // namespace sim::log
