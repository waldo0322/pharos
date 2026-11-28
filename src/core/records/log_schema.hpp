// SPDX-License-Identifier: MIT
// src/core/records/log_schema.hpp (sim_core). The column tables of the CSV log schemas of CH12 12.2.5 as data: one
// FileSchema per file in ascending byte order of the file name (the thirteen schema files
// schemas/<file>.schema.toml), and the typed column handle Col used by core/records/log_columns.hpp and
// core/records/row_builder.hpp. Each FileSchema carries its FileId (core/services.hpp); log_schema() finds a schema by
// that value, so a FileId value without a schema (4, or file_id::kCount and above) gives nullptr.
// The table itself (log_schema_table.cpp) and the handles (log_columns.hpp) are generated from the schema files by
// tools/schema/log_schema_tool.py. Units, frames and descriptions stay in the schema files; the program needs names,
// types, nullability, enum tokens, versions and the minimum log level.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "core/services.hpp"   // FileId, file_id::k*

namespace sim::core::records {

enum class ColType : std::uint8_t { INT64, UINT64, FLOAT64, BOOL, STRING, ENUM };

struct ColumnSpec {
  std::string_view name;
  ColType type;
  bool nullable;                            // the column may hold an empty cell (CH12 12.2.1)
  std::span<const std::string_view> tokens;   // ENUM: the schema's token set in schema order; empty otherwise
};

struct FileSchema {
  FileId id;
  std::string_view file;      // "looks.csv"
  std::string_view schema;    // "looks" (manifest schemas.csv key)
  std::string_view version;   // "MAJOR.MINOR" (manifest schemas.csv value)
  std::uint8_t min_level;     // 0 - 3: the lowest log level that writes the file (CH12 12.1.2)
  std::span<const ColumnSpec> columns;
  std::string_view header;    // header row without the LF (CH12 12.2.1)
};

// The thirteen schemas in ascending byte order of the file name (= ascending FileId).
std::span<const FileSchema> log_schemas() noexcept;

// The schema of a FileId value; nullptr for a value without a schema.
const FileSchema* log_schema(FileId id) noexcept;

inline std::optional<FileId> find_log_file(std::string_view file) noexcept {
  for (const FileSchema& s : log_schemas()) {
    if (s.file == file) return s.id;
  }
  return std::nullopt;
}

// 1-based column number of `name`, 0 if the schema has no such column.
inline std::uint16_t find_column(const FileSchema& s, std::string_view name) noexcept {
  for (std::size_t i = 0; i < s.columns.size(); ++i) {
    if (s.columns[i].name == name) return static_cast<std::uint16_t>(i + 1);
  }
  return 0;
}

// Typed column handles (core/records/log_columns.hpp). File is the tag struct of one schema (cols::Looks, ...), Type
// one of the tags below, Nullable the schema's nullable flag; `no` is the 1-based column number of CH12 12.3 - 12.6.
namespace col_type {
struct I64 {};    // int64
struct U64 {};    // uint64
struct F64 {};    // float64
struct Bool {};   // bool
struct Str {};    // string (token, ID, hash text: CH12 12.2.1)
struct Enum {};   // enum{...}: a token of the schema's set
}  // namespace col_type
using col_type::Bool;
using col_type::Enum;
using col_type::F64;
using col_type::I64;
using col_type::Str;
using col_type::U64;

template <class File, class Type, bool Nullable>
struct Col {
  std::uint16_t no;
};

}  // namespace sim::core::records
