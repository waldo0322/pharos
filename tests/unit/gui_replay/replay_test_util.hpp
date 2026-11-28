// SPDX-License-Identifier: MIT
// Shared helpers of the gui_replay tests: test data and output folders (UTF-8 paths of the build tree), a schema row
// with default cells, and a run-folder writer that uses the log unit's own writers (log::CsvFileWriter, done_text)
// with a manifest made from the TV-LOG-006 sample (CH12 12.7.7) so that it passes the embedded schema.
#pragma once

#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/records/log_schema.hpp"
#include "core/records/row_view.hpp"
#include "core/serial/json.hpp"
#include "core/services.hpp"
#include "log/csv_writer.hpp"

#ifndef GUI_REPLAY_DATA_DIR_U8
#error "GUI_REPLAY_DATA_DIR_U8 must name the copied test data folder (cmake/units/gui_replay.cmake)"
#endif
#ifndef GUI_REPLAY_OUT_DIR_U8
#error "GUI_REPLAY_OUT_DIR_U8 must name the test output folder (cmake/units/gui_replay.cmake)"
#endif

namespace replay_test {

namespace fs = std::filesystem;
using sim::core::FileId;

fs::path data_path(std::string_view name);
std::string read_file(const fs::path& p);
std::string read_data(std::string_view name);
void write_file(const fs::path& p, std::string_view bytes);
// A fresh, empty folder under the test output root.
fs::path fresh_dir(std::string_view name);
std::string utf8(const fs::path& p);

// One row of a CSV log schema: nullable columns start empty, the others with a type default (0, 0.0, false, the
// first enum token, ""), so a test sets only the columns it cares about.
class SchemaRow {
 public:
  explicit SchemaRow(FileId f);
  SchemaRow& set(std::string_view column, sim::core::Cell v);
  SchemaRow& set_missing(std::string_view column) { return set(column, std::monostate{}); }
  std::span<const sim::core::Cell> cells() const noexcept { return cells_; }
  const sim::core::records::FileSchema& schema() const noexcept { return *schema_; }

 private:
  const sim::core::records::FileSchema* schema_;
  std::vector<sim::core::Cell> cells_;
};

struct FinishSpec {
  std::string level = "L3";
  std::string status = "OK";
  std::string scenario_id = "SCN-BLAIR-T1";
  std::int64_t master_seed = 20261023;
  std::uint32_t run_index = 7;
  std::string config_toml;      // config.resolved.toml
  std::string scenario_toml;    // scenario.resolved.toml
};

// Writes one run folder: CSV logs (rows through log::CsvFileWriter, or whole contents as given), the two resolved
// TOML files, manifest.json and DONE.
class FolderWriter {
 public:
  explicit FolderWriter(fs::path dir);
  ~FolderWriter();
  FolderWriter(const FolderWriter&) = delete;
  FolderWriter& operator=(const FolderWriter&) = delete;

  const fs::path& dir() const noexcept { return dir_; }
  // Rows of f, checked with log::check_cells first. The file is created at the first row (or by touch()).
  void row(FileId f, std::span<const sim::core::Cell> cells);
  void touch(FileId f);                       // header-only file
  void raw(FileId f, std::string_view content);  // the whole content (TV-LOG-004 blocks)
  void finish(const FinishSpec& spec);

 private:
  sim::log::CsvFileWriter& writer(FileId f);
  fs::path dir_;
  std::vector<std::unique_ptr<sim::log::CsvFileWriter>> writers_;
  std::vector<sim::log::FileStats> raw_stats_;
};

// Rewrites manifest.json through edit, then DONE from it: the manifest's run.status and results.result_hash (empty
// when results is null) and its new SHA-256.
void edit_manifest(const fs::path& dir, const std::function<void(sim::serial::Value&)>& edit);
// Changes the byte at offset of a file (adds 1).
void flip_byte(const fs::path& file, std::size_t offset);

// A minimal config.resolved.toml / scenario.resolved.toml pair for a run of end time t_end_us.
std::string minimal_config(std::int64_t t_end_us);
std::string minimal_scenario();

// The 13 TV-LOG-004 files (CH12 12.12.2) as a complete L3 folder.
void write_tv_log_004_folder(const fs::path& dir, const FinishSpec& spec);

}  // namespace replay_test
