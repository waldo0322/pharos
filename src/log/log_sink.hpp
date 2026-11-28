// SPDX-License-Identifier: MIT
// src/log/log_sink.hpp (sim_log). LogSink: the record bus of CH12 12.0.3 (Algorithm 12.0) and the run finalisation
// of CH12 12.1.3 (Algorithms 12.1, 12.1b) behind ILogSink (log/log_api.hpp, CH02 2.4.4).
//
//   hash_record   always: the five stream hashers (CH03 3.8, records unit's RecordHasher), at every level
//   row           a complete row: cell check, GUI tap, level and file filters, CSV writer
//   row_part      one contiguous column range of a multi-producer row (log/row_assembler.hpp)
//   row_close     the assembled row(s) of a key, then as row
//   warn          a run-time warning: tap, WARN_COUNT, the events.csv WARNING row if the class's level allows it
//   attach        the GUI tap (CH13 13.1.4), before the first row
//   begin_run     creates the CSV files of the effective level (after rc.wire(), CH12 12.0.3)
//   emit_run_metrics   the summary rows and their eval METRIC records (CH02 2.4.4, log/summary_rows.hpp);
//                 every row is checked as FINALIZE will write it before the first METRIC record is hashed, so a bad
//                 value (E-NUM NONFINITE "summary.csv value", ...) stops the run here, in the run-end stage
//   finalize      Algorithm 12.1: summary.csv rows, ERROR and RUN_END rows, close the CSV files, manifest.json (from
//                 the caller's ManifestWriter), model_card.md (from the caller's ModelCardWriter), DONE, rename.
//                 Calls that ILogSink forbids (an ABORT_* status without run.stop, OK or REJECTED with one, REJECTED
//                 after begin_run, OK without emit_run_metrics) are caller defects: the run is recorded as
//                 ABORT_RESOURCE with rule INTERNAL, so that DONE shows them
//
// Every row and part is checked before the tap and the filters (log/csv_writer.hpp check_cells), so a bad cell stops
// the run the same way at every log level.
// Algorithm 12.1: an error raised inside FINALIZE other than a close failure or a manifest schema failure (a file that
// cannot be created, a row of the bus's own that fails its check or its write, a tap that throws) changes the status
// to that of its error class (CH02 2.4b.3), with run.stop = that error, whatever the status was; the summary rows are
// then written in the ABORT form, and the ERROR and RUN_END rows are attempted in every case. The CSV_TOKEN and E-NUM
// checks are made when the bus receives a row or a part, at every level (CH12 12.2.1).
// SPEC-GAP: the bus is not told the engine time. Errors it raises carry the latest time it has seen in a t_us cell of
// a row or in a warning (deterministic: a function of the record sequence); in finalize, T_end for an OK run and
// run.stop.t_us otherwise.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <pharos/types.hpp>

#include "core/hash/record_hasher.hpp"
#include "core/records/eval_records.hpp"
#include "core/records/log_codes.hpp"
#include "core/records/log_schema.hpp"
#include "log/csv_writer.hpp"
#include "log/level.hpp"
#include "log/log_api.hpp"
#include "log/row_assembler.hpp"

namespace sim::log {

// What one run's bus needs to know (from the resolved configuration and run_one).
struct LogSinkSetup {
  std::filesystem::path run_dir;           // final run folder (CH12 12.1.1); the bus writes into run_dir + ".tmp",
                                           // which open_work_folder (log/run_folder.hpp) created
  std::uint32_t run = 0;                   // run number r: column 1 of every row
  LogLevel level = LogLevel::L1;           // effective level (effective_level, CH12 12.1a.2)
  FileSetSwitches files;                   // evaluation.gospa.enable
  Time t_end_us = 0;                       // T_end: t_us of the RUN_END row of an OK run
  bool overwrite = false;                  // --overwrite of a single run (Algorithm 12.1)
};

// What FINALIZE hands to the manifest builder (CH12 12.7, Algorithm 12.3; another unit). The builder makes the
// whole manifest.json, including run.status, run.stop, results.*, log.level, log.files, schemas.csv (from
// core::records::log_schemas()) and env.perf.
struct ManifestRequest {
  RunStatus status;                        // after the CSV files were closed (ABORT_IO if a close failed)
  const RunStop* stop;                     // run.stop; nullptr for OK and REJECTED
  const hash::ResultSummary& results;      // manifest results: streams and result hash (also for a stopped run)
  LogLevel level;                          // log.level
  std::span<const FileStats> files;        // log.files: the CSV logs in path order
  std::span<const std::pair<std::string, double>> extra_perf;   // IRunObserver::perf(), after INF-PERF-v1 values
  ManifestInputs& inputs;                  // the groups run_one recorded
};

struct ManifestResult {
  std::string bytes;                       // manifest.json exactly as it is written
  bool schema_ok = true;                   // false: the CH12 12.7.6 check failed and the builder already switched
                                           // the object to ABORT_IO / MANIFEST_SCHEMA (Algorithm 12.1)
};

using ManifestWriter = std::function<ManifestResult(const ManifestRequest&)>;
// model_card.md from the manifest bytes (Algorithm 12.4; another unit). Throws on failure.
using ModelCardWriter = std::function<std::string(std::string_view manifest_bytes)>;

class LogSink final : public ILogSink {
 public:
  // inputs: owned by the caller (run_one), returned by manifest(); manifest_writer is required; model_card_writer may
  // be empty (no model card).
  LogSink(LogSinkSetup setup, ManifestInputs& inputs, ManifestWriter manifest_writer,
          ModelCardWriter model_card_writer = {});
  ~LogSink() override;
  LogSink(const LogSink&) = delete;
  LogSink& operator=(const LogSink&) = delete;

  // IRecordSink
  void hash_record(core::StreamId s, std::span<const std::byte> encoded) override;
  void row(core::FileId f, const core::RowView& row) override;
  void row_part(core::FileId f, const core::RowKey& key, const core::RowPart& columns) override;
  void row_close(core::FileId f, const core::RowKey& key) override;
  void warn(std::string_view w_class, Time t_us, const core::RowView& args) override;

  // ILogSink
  void attach(core::IRecordSink* consumer) override;
  void begin_run(const ManifestView& view) override;
  ManifestInputs& manifest() override { return *inputs_; }
  void emit_run_metrics(std::span<const core::records::EvalMetricRec> rows) override;
  FinalResult finalize(RunStatus status, const RunStop* stop_or_null,
                       std::span<const std::pair<std::string, double>> extra_perf) override;

  // Read-only views for run_one, the manifest builder's tests and this unit's tests (producers never read the bus).
  const hash::RecordHasher& hasher() const noexcept { return hasher_; }
  std::uint64_t warn_count(std::size_t warn_class_index) const noexcept { return warn_counts_.at(warn_class_index); }
  std::size_t open_rows() const noexcept { return assembler_.open_rows(); }
  const std::vector<FileStats>& files() const noexcept { return files_; }   // after finalize
  const std::filesystem::path& work_dir() const noexcept { return work_dir_; }
  // After finalize: run.stop of the final status as DONE and manifest.json record it, or nullptr when there is none
  // (OK, REJECTED). It differs from the stop given to finalize when FINALIZE changed the status (see above); for a
  // manifest schema failure it is (ABORT_IO, E-IO, MANIFEST_SCHEMA) with the t_us rule of CH02 2.8.7 and the message
  // "MANIFEST_SCHEMA" (the builder's message names the first failing path). A run
  // whose DONE could not be written or whose folder could not be renamed (FinalResult.renamed false) keeps it as it was.
  const RunStop* final_stop() const noexcept { return final_stop_ ? &*final_stop_ : nullptr; }

 private:
  const core::records::FileSchema& schema_of(core::FileId f) const;
  void require_begun(const core::records::FileSchema& s) const;
  void open_writers(bool summary_only);
  void note_time(core::FileId f, std::span<const core::Cell> cells) noexcept;
  bool passes(core::FileId f, std::span<const core::Cell> cells) const noexcept;
  void deliver(core::FileId f, std::span<const core::Cell> cells);
  void summary_cells(RunStatus status, std::string_view hash16, const core::records::EvalMetricRec& row,
                     bool with_values, std::vector<core::Cell>& out) const;
  void build_summary_rows(RunStatus status, std::string_view hash16,
                          std::vector<std::vector<core::Cell>>& out) const;
  void write_end_rows(RunStatus status, const RunStop* stop);
  bool write_file(const std::filesystem::path& p, std::string_view bytes) const;

  LogSinkSetup setup_;
  ManifestInputs* inputs_;
  ManifestWriter manifest_writer_;
  ModelCardWriter model_card_writer_;
  std::filesystem::path work_dir_;
  hash::RecordHasher hasher_;
  RowAssembler assembler_;
  std::array<std::unique_ptr<CsvFileWriter>, core::file_id::kCount> writers_;
  std::array<std::uint16_t, core::file_id::kCount> t_col_{};   // 1-based t_us column of each file, 0 if none
  std::array<std::uint64_t, core::records::kWarnClassCount> warn_counts_{};
  std::vector<core::records::EvalMetricRec> summary_;          // kept by emit_run_metrics, WARN_COUNT included
  std::vector<FileStats> files_;
  core::records::RecordBuffer record_buf_;
  std::vector<core::Cell> row_buf_;
  core::IRecordSink* tap_ = nullptr;
  Time last_t_ = -1;
  bool begun_ = false;
  bool delivered_ = false;
  bool metrics_emitted_ = false;
  std::optional<FinalResult> final_;
  std::optional<RunStop> final_stop_;
};

}  // namespace sim::log
