// SPDX-License-Identifier: MIT
// src/log/log_sink.cpp (sim_log). CH12 Algorithm 12.0 (record pipeline) and Algorithm 12.1 (FINALIZE_RUN).
#include "log/log_sink.hpp"

#include <fstream>
#include <new>
#include <system_error>
#include <variant>

#include "app/platform/platform.hpp"
#include "core/errors.hpp"
#include "core/records/codes.hpp"
#include "core/records/log_codes.hpp"
#include "core/records/log_columns.hpp"
#include "core/records/row_builder.hpp"
#include "log/output_guide.hpp"
#include "log/run_folder.hpp"
#include "log/summary_rows.hpp"

namespace sim::log {

namespace fs = std::filesystem;
namespace rec = core::records;
namespace fid = core::file_id;
namespace ev = rec::cols::events;

namespace {

// result_hash16 of the rows that emit_run_metrics checks before the result hash exists: any 16 hex digits.
constexpr std::string_view kHash16Placeholder = "0000000000000000";

[[noreturn]] void internal(Time t, std::string_view file, std::string_view what) {
  core::abort_run(core::ErrorClass::RES, t, "INTERNAL", "{} {}", file, what);
}

std::string_view status_token(RunStatus s) noexcept {
  return rec::token(static_cast<rec::RunStatus>(static_cast<std::uint16_t>(s)));
}

// The RunStatus of a run_status token of the CH02 2.4b.3 table (StopRecord::status).
RunStatus status_of(const core::StopRecord& s) noexcept {
  for (std::uint16_t v = static_cast<std::uint16_t>(RunStatus::OK);
       v <= static_cast<std::uint16_t>(RunStatus::ABORT_USER); ++v) {
    if (rec::token(static_cast<rec::RunStatus>(v)) == s.status) return static_cast<RunStatus>(v);
  }
  return RunStatus::ABORT_RESOURCE;
}

// CH02 2.4b.3: E-IO FILE_WRITE for a CSV file that could not be created, written or closed; the message is the file
// name.
core::StopRecord io_stop(Time t, std::string_view file) noexcept {
  return core::stop_of(core::RunError{core::ErrorClass::IO, t, "FILE_WRITE", core::format_message("{}", file)});
}

core::StopRecord internal_stop(Time t, std::string_view what) noexcept {
  return core::stop_of(core::RunError{core::ErrorClass::RES, t, "INTERNAL", core::format_message("{}", what)});
}

// The stop record of the exception being handled, by the rows of the CH02 2.4b.3 table. Call inside a catch block.
core::StopRecord stop_of_current_exception(Time t) noexcept {
  try {
    throw;
  } catch (const core::RunAbort& e) {
    return core::stop_of(e.error());
  } catch (const std::bad_alloc&) {
    return core::stop_of_bad_alloc(t);
  } catch (...) {
    return core::stop_of_other_exception(t);
  }
}

std::string_view cell_text(const core::Cell& c) noexcept {
  const auto* s = std::get_if<std::string_view>(&c);
  return s ? *s : std::string_view{};
}

}  // namespace

LogSink::LogSink(LogSinkSetup setup, ManifestInputs& inputs, ManifestWriter manifest_writer,
                 ModelCardWriter model_card_writer)
    : setup_(std::move(setup)),
      inputs_(&inputs),
      manifest_writer_(std::move(manifest_writer)),
      model_card_writer_(std::move(model_card_writer)),
      work_dir_(work_folder(setup_.run_dir)),
      assembler_(std::int64_t{setup_.run}) {
  for (const rec::FileSchema& s : rec::log_schemas()) t_col_[s.id] = rec::find_column(s, "t_us");
}

LogSink::~LogSink() = default;

// ---------------------------------------------------------------------------------------------------------------
// IRecordSink

const rec::FileSchema& LogSink::schema_of(core::FileId f) const {
  const rec::FileSchema* s = rec::log_schema(f);
  if (s == nullptr) internal(last_t_, "FileId", "unknown file");
  return *s;
}

void LogSink::require_begun(const rec::FileSchema& s) const {
  if (!begun_) internal(last_t_, s.file, "record before begin_run");
  if (final_) internal(last_t_, s.file, "record after finalize");
}

void LogSink::hash_record(core::StreamId s, std::span<const std::byte> encoded) {
  if (final_) internal(last_t_, rec::stream_name(s), "hash record after finalize");
  hasher_.add(s, encoded);
}

void LogSink::note_time(core::FileId f, std::span<const core::Cell> cells) noexcept {
  const std::uint16_t c = t_col_[f];
  if (c == 0 || c > cells.size()) return;
  if (const auto* t = std::get_if<std::int64_t>(&cells[c - 1u]); t && *t > last_t_) last_t_ = *t;
}

bool LogSink::passes(core::FileId f, std::span<const core::Cell> cells) const noexcept {
  if (!writers_[f]) return false;   // the file is not in the effective level's set (CH12 12.1a.1)
  if (f == fid::kEvents) {
    const std::optional<LogLevel> min = event_min_level(cell_text(cells[ev::event.no - 1u]));
    return min && *min <= setup_.level;
  }
  return true;   // truth.csv takes every grid time (CH12 12.1a.3)
}

void LogSink::deliver(core::FileId f, std::span<const core::Cell> cells) {
  const rec::FileSchema& s = *rec::log_schema(f);
  if (tap_ != nullptr) tap_->row(f, core::RowView{s.file, cells});   // before every filter (CH13 13.1.4)
  delivered_ = true;
  if (!passes(f, cells)) return;
  if (!writers_[f]->append(cells)) core::abort_run(core::ErrorClass::IO, last_t_, "FILE_WRITE", "{}", s.file);
}

void LogSink::row(core::FileId f, const core::RowView& v) {
  const rec::FileSchema& s = schema_of(f);
  require_begun(s);
  if (v.file != s.file) internal(last_t_, s.file, "row view names another file");
  if (v.cells.size() != s.columns.size()) internal(last_t_, s.file, "cell count differs from the schema");
  if (!std::holds_alternative<std::monostate>(v.cells[0])) internal(last_t_, s.file, "column run set by a producer");
  if (f == fid::kEvents) {
    const std::string_view e = cell_text(v.cells[ev::event.no - 1u]);
    // WARNING rows come from warn() (WARN_COUNT), ERROR and RUN_END rows from finalize (Algorithm 12.1).
    if (e == rec::token(rec::Event::WARNING) || e == rec::token(rec::Event::RUN_ERROR) ||
        e == rec::token(rec::Event::RUN_END)) {
      internal(last_t_, s.file, "WARNING, ERROR and RUN_END rows belong to the bus");
    }
  }
  row_buf_.assign(v.cells.begin(), v.cells.end());
  row_buf_[0] = core::Cell{std::int64_t{setup_.run}};
  note_time(f, row_buf_);
  check_cells(s, 1, row_buf_, last_t_);
  deliver(f, row_buf_);
}

void LogSink::row_part(core::FileId f, const core::RowKey& key, const core::RowPart& part) {
  const rec::FileSchema& s = schema_of(f);
  require_begun(s);
  if (part.cells.empty() || part.first_col < 2 || part.first_col - 1u + part.cells.size() > s.columns.size()) {
    internal(last_t_, s.file, "row_part column range");
  }
  check_cells(s, part.first_col, part.cells, last_t_);
  assembler_.add(f, key, part, last_t_);
}

void LogSink::row_close(core::FileId f, const core::RowKey& key) {
  const rec::FileSchema& s = schema_of(f);
  require_begun(s);
  assembler_.close(f, key, last_t_, [&](std::span<const core::Cell> cells) {
    note_time(f, cells);
    deliver(f, cells);
  });
}

void LogSink::warn(std::string_view w_class, Time t_us, const core::RowView& args) {
  const rec::FileSchema& s = *rec::log_schema(fid::kEvents);
  require_begun(s);
  const std::optional<std::size_t> cls = rec::find_warn_class(w_class);
  if (!cls) internal(last_t_, s.file, "warn() of a class not recorded in events (CH02 2.4b.2)");
  if (args.cells.size() != s.columns.size()) internal(last_t_, s.file, "warn() args is not a 17-cell row");
  if (cell_text(args.cells[ev::source.no - 1u]).empty()) internal(last_t_, s.file, "warn() without a source");
  if (t_us > last_t_) last_t_ = t_us;
  // The bus sets run, t_us, event, qclass and code (CH12 Algorithm 12.0).
  row_buf_.assign(args.cells.begin(), args.cells.end());
  row_buf_[0] = core::Cell{std::int64_t{setup_.run}};
  row_buf_[ev::t_us.no - 1u] = core::Cell{std::int64_t{t_us}};
  row_buf_[ev::event.no - 1u] = core::Cell{rec::token(rec::Event::WARNING)};
  row_buf_[ev::qclass.no - 1u] = core::Cell{};
  row_buf_[ev::code.no - 1u] = core::Cell{rec::kWarnClasses[*cls].name};
  check_cells(s, 1, row_buf_, last_t_);
  // Algorithm 12.0: the tap gets the completed row, the same cells as events.csv.
  if (tap_ != nullptr) tap_->warn(rec::kWarnClasses[*cls].name, t_us, core::RowView{s.file, row_buf_});
  delivered_ = true;
  ++warn_counts_[*cls];
  if (writers_[fid::kEvents] && static_cast<std::uint8_t>(setup_.level) >= rec::kWarnClasses[*cls].min_level) {
    if (!writers_[fid::kEvents]->append(row_buf_)) {
      core::abort_run(core::ErrorClass::IO, last_t_, "FILE_WRITE", "{}", s.file);
    }
  }
}

// ---------------------------------------------------------------------------------------------------------------
// ILogSink

void LogSink::attach(core::IRecordSink* consumer) {
  if (delivered_) internal(last_t_, "tap", "attach after the first row");
  if (tap_ != nullptr) internal(last_t_, "tap", "a second attach");
  tap_ = consumer;
}

// Creates the CSV writers of the set that do not exist yet. Every file of the set is attempted, so that one file that
// cannot be created does not take the others with it (CH12 12.1.2: a stopped run writes all files of its level); the
// first failure, in file-name order, is raised after the loop.
void LogSink::open_writers(bool summary_only) {
  const rec::FileSchema* failed = nullptr;
  for (const rec::FileSchema& s : rec::log_schemas()) {
    if (summary_only ? s.id != fid::kSummary : !file_in_level(s.id, setup_.level, setup_.files)) continue;
    if (writers_[s.id]) continue;
    auto w = std::make_unique<CsvFileWriter>(work_dir_, s);
    if (!w->ok()) {
      if (failed == nullptr) failed = &s;
      continue;
    }
    writers_[s.id] = std::move(w);
  }
  if (failed != nullptr) core::abort_run(core::ErrorClass::IO, last_t_, "FILE_WRITE", "{}", failed->file);
}

void LogSink::begin_run(const ManifestView& view) {
  if (begun_ || final_) internal(last_t_, "begin_run", "called twice");
  if (view.level != setup_.level) internal(last_t_, "begin_run", "level differs from the bus setup");
  open_writers(false);
  begun_ = true;
}

void LogSink::summary_cells(RunStatus status, std::string_view hash16, const rec::EvalMetricRec& row,
                            bool with_values, std::vector<core::Cell>& out) const {
  rec::RowCells<rec::cols::Summary> c;
  fill_summary_row(c, status_token(status), hash16, row, with_values);
  const core::RowView v = c.view();   // the cells hold values and string views that outlive c
  out.assign(v.cells.begin(), v.cells.end());
  out[0] = core::Cell{std::int64_t{setup_.run}};
  check_cells(*rec::log_schema(fid::kSummary), 1, out, last_t_);
}

void LogSink::emit_run_metrics(std::span<const rec::EvalMetricRec> rows) {
  const rec::FileSchema& s = *rec::log_schema(fid::kSummary);
  require_begun(s);
  if (metrics_emitted_) internal(last_t_, s.file, "emit_run_metrics called twice");
  // SPEC-GAP: every multi-producer row is closed by now (tracks.csv rows close right after IEvaluator::finish,
  // CH12 Algorithm 12.1b step 6); an open one is a producer defect.
  if (assembler_.open_rows() != 0) internal(last_t_, s.file, "multi-producer rows still open at the run end");
  if (const std::optional<std::size_t> i = first_row_set_mismatch(rows)) {
    core::abort_run(core::ErrorClass::RES, last_t_, "INTERNAL", "{} row {} differs from the fixed row set", s.file,
                    *i);
  }
  const std::vector<rec::SummaryRowDef> set = summary_row_set();
  summary_.clear();
  summary_.reserve(set.size());
  for (std::size_t i = 0; i < set.size(); ++i) {
    rec::EvalMetricRec r{};
    if (i < rows.size()) {
      r = rows[i];
      // The cells the 12.6.4 form table fills: RATIO and RMS always carry a and b; a defined MEAN row carries y, and
      // a defined QUANT row carries Q_p in y (log/summary_rows.hpp).
      const bool sums = r.form == rec::Form::RATIO || r.form == rec::Form::RMS;
      const bool needs_y = r.defined && (r.form == rec::Form::MEAN || r.form == rec::Form::QUANT);
      if ((sums && (!r.a || !r.b)) || (needs_y && !r.y)) {
        core::abort_run(core::ErrorClass::RES, last_t_, "INTERNAL", "{} row {} lacks its sums or value", s.file, i);
      }
    } else {
      const std::size_t w = i - rows.size();
      r = rec::EvalMetricRec{0, {}, {}, rec::Form::COUNT, true, std::nullopt, std::nullopt, std::nullopt,
                             static_cast<std::int64_t>(warn_counts_[w])};
    }
    r.metric = set[i].metric;   // the table's own string views: the evaluator's may not live until finalize
    r.group = set[i].group;
    summary_.push_back(r);
  }
  // Every row as FINALIZE will write it, so that a value it cannot write (a defined RATIO row with b = 0 gives
  // E-NUM NONFINITE "summary.csv value") stops the run here, in the run-end stage, before any METRIC record is
  // hashed (CH12 12.6.4, REQ-LOG-015).
  std::vector<core::Cell> cells;
  for (const rec::EvalMetricRec& r : summary_) summary_cells(RunStatus::OK, kHash16Placeholder, r, true, cells);
  // The METRIC encoder applies the 12.6.4 form table itself (the y of a QUANT row is not encoded).
  for (const rec::EvalMetricRec& r : summary_) hasher_.add(core::StreamId::EVAL, rec::encode(r, record_buf_));
  metrics_emitted_ = true;
}

void LogSink::build_summary_rows(RunStatus status, std::string_view hash16,
                                 std::vector<std::vector<core::Cell>>& out) const {
  const bool ok = status == RunStatus::OK;
  const std::vector<rec::SummaryRowDef> set = summary_row_set();
  out.assign(set.size(), {});
  for (std::size_t i = 0; i < set.size(); ++i) {
    // ABORT_*: the same rows with a, b, y, value empty and n = 0 (CH12 12.6.4).
    const rec::EvalMetricRec def{set[i].e, set[i].metric, set[i].group, set[i].form, false,
                                 std::nullopt, std::nullopt, std::nullopt, 0};
    summary_cells(status, hash16, ok ? summary_[i] : def, ok, out[i]);
  }
}

void LogSink::write_end_rows(RunStatus status, const RunStop* stop) {
  if (!writers_[fid::kEvents] && tap_ == nullptr) return;
  const Time t_stop = stop != nullptr ? (stop->t_us < 0 ? 0 : stop->t_us) : 0;   // -1 is written as 0 (12.3.2)
  const rec::FileSchema& s = *rec::log_schema(fid::kEvents);
  auto put = [&](rec::EventRow& e) {
    const core::RowView v = e.view();
    row_buf_.assign(v.cells.begin(), v.cells.end());
    row_buf_[0] = core::Cell{std::int64_t{setup_.run}};
    check_cells(s, 1, row_buf_, last_t_);
    deliver(fid::kEvents, row_buf_);
  };
  // Algorithm 12.1: one ERROR row just before RUN_END when run.stop.code is not null.
  if (stop != nullptr && !stop->code.empty()) {
    rec::EventRow e(rec::Event::RUN_ERROR, t_stop, stop->src);
    e.code(stop->code).reason(stop->rule);
    put(e);
  }
  rec::EventRow end(rec::Event::RUN_END, status == RunStatus::OK ? setup_.t_end_us : t_stop);
  end.reason(status_token(status));
  put(end);
}

bool LogSink::write_file(const fs::path& p, std::string_view bytes) const {
  std::ofstream os(p, std::ios::binary | std::ios::out | std::ios::trunc);
  if (!os.is_open()) return false;
  os.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  os.close();
  return !os.fail();
}

FinalResult LogSink::finalize(RunStatus status, const RunStop* stop_in,
                              std::span<const std::pair<std::string, double>> extra_perf) {
  if (final_) return *final_;
  std::optional<RunStop> stop;
  if (stop_in != nullptr) stop = *stop_in;
  const auto stop_ptr = [&]() -> const RunStop* { return stop ? &*stop : nullptr; };
  // Time of an error raised here: T_end for an OK run, run.stop.t_us otherwise.
  last_t_ = status == RunStatus::OK ? setup_.t_end_us : (stop ? stop->t_us : last_t_);
  // An error inside FINALIZE: status <- the status of its class, run.stop <- the error (see log_sink.hpp).
  const auto stop_with = [&](const core::StopRecord& s) {
    status = status_of(s);
    stop = s;
  };
  const auto from_exception = [&] { stop_with(stop_of_current_exception(last_t_)); };

  // 0. Calls that ILogSink forbids (CH02 2.4.4 ILogSink::finalize): an ABORT_* status without run.stop, OK or
  // REJECTED with one, and REJECTED after begin_run are recorded as ABORT_RESOURCE INTERNAL, so that DONE shows the
  // defect and the rows take the ABORT form.
  const bool aborted = status != RunStatus::OK && status != RunStatus::REJECTED;
  if (aborted != stop.has_value()) {
    stop_with(internal_stop(last_t_, "finalize: run status and run.stop do not match"));
  } else if (status == RunStatus::REJECTED && begun_) {
    stop_with(internal_stop(last_t_, "finalize: REJECTED after begin_run"));
  }

  // 1. Files of a run whose begin_run was never called (see log_api.hpp), or the REJECTED summary.csv.
  try {
    if (status == RunStatus::REJECTED) {
      if (!writers_[fid::kSummary]) open_writers(true);
    } else if (!begun_) {
      open_writers(false);
    }
  } catch (...) {
    from_exception();
  }
  begun_ = true;

  // SPEC-GAP: an OK run whose summary rows never came (no emit_run_metrics) is a caller defect that FINALIZE cannot
  // repair; it is recorded as ABORT_RESOURCE INTERNAL so that DONE shows it and the rows take the ABORT form.
  if (status == RunStatus::OK && !metrics_emitted_) {
    stop_with(internal_stop(setup_.t_end_us, "summary rows missing (emit_run_metrics)"));
  }

  // 2. Hashes (CH03 EQ-03-024, EQ-03-025): the records made so far.
  const hash::ResultSummary results = hasher_.summary();
  const std::string hash16 = results.result.hex16();

  // 3. summary.csv rows and the ERROR and RUN_END rows (Algorithm 12.1); none for REJECTED. The summary rows are built
  //    and checked first and written after, so that a refused row changes the status before any row is written and the
  //    whole set takes the ABORT form; the ERROR and RUN_END rows are attempted whatever happened to the summary rows.
  if (status != RunStatus::REJECTED) {
    std::vector<std::vector<core::Cell>> summary_rows;
    for (int attempt = 0; attempt < 2; ++attempt) {
      try {
        build_summary_rows(status, hash16, summary_rows);
        break;
      } catch (...) {
        summary_rows.clear();
        from_exception();
      }
    }
    try {
      for (const std::vector<core::Cell>& r : summary_rows) deliver(fid::kSummary, r);
    } catch (...) {
      from_exception();
    }
    try {
      write_end_rows(status, stop_ptr());
    } catch (...) {
      from_exception();
    }
  }

  // 4. Close the CSV writers in file-name order (= FileId order); open multi-producer rows are dropped. A close
  // failure makes the status ABORT_IO whatever it was, with run.stop of the first file that failed (Algorithm 12.1).
  // Rows a stop inside the run-end stage has already written and hashed are kept as written (12.1.2): the records
  // cannot be taken back, and the files then match the stream hashes.
  assembler_.clear();
  files_.clear();
  for (auto& w : writers_) {
    if (!w) continue;
    FileStats st;
    if (!w->close(st) && status != RunStatus::ABORT_IO) stop_with(io_stop(last_t_, st.path));
    files_.push_back(std::move(st));
    w.reset();
  }

  // 5. manifest.json, model_card.md, flushes, DONE, rename. A failure here leaves the folder as <name>.tmp and the
  //    run ABORT_IO (CH02 Algorithm 2.3: "if FINALIZE itself fails").
  FinalResult fin{status, {}, false};
  bool done = false;
  try {
    const ManifestResult m = manifest_writer_(
        ManifestRequest{status, stop_ptr(), results, setup_.level, files_, extra_perf, *inputs_});
    if (!m.schema_ok) {
      // The builder switched the manifest to ABORT_IO / MANIFEST_SCHEMA (Algorithm 12.1); t_us as CH02 2.8.7.
      const Time t = stop ? stop->t_us : (status == RunStatus::OK ? setup_.t_end_us : Time{-1});
      stop = core::StopRecord{"ABORT_IO", t, "E-IO", "MANIFEST_SCHEMA", core::StopText("MANIFEST_SCHEMA")};
      status = RunStatus::ABORT_IO;
    }
    fin.status = status;
    bool ok = write_file(work_dir_ / "manifest.json", m.bytes);
    const bool with_card = status != RunStatus::REJECTED && m.schema_ok && model_card_writer_;
    if (ok && with_card) {
      ok = write_file(work_dir_ / "model_card.md", model_card_writer_(m.bytes));
    }
    if (ok) {
      std::vector<std::string_view> names{"manifest.json", "DONE"};
      if (with_card) names.push_back("model_card.md");
      for (const auto name : {"config.resolved.toml", "scenario.resolved.toml"}) {
        if (fs::is_regular_file(work_dir_ / name)) names.push_back(name);
      }
      for (const FileStats& file : files_) names.push_back(file.path);
      ok = write_file(work_dir_ / "README.txt", output_guide(names));
    }
    // Only manifest.json and DONE are forced to the storage device: logging.fsync is the internal constant
    // MANIFEST-DONE (CH12 12.2 internal constants, 12.2.7, Algorithm 12.1).
    ok = ok && platform::flush_file(work_dir_ / "manifest.json").ok();
    if (ok) {
      // result_hash of the final status: empty only when it is REJECTED (CH12 12.1.3).
      const std::string hash_hex = status == RunStatus::REJECTED ? std::string() : results.result.hex();
      const std::string done_bytes = done_text(status_token(status), hash_hex, hash::to_hex(hash::sha256(m.bytes)));
      ok = write_file(work_dir_ / "DONE.part", done_bytes) && platform::flush_file(work_dir_ / "DONE.part").ok() &&
           platform::rename_write_through(work_dir_ / "DONE.part", work_dir_ / "DONE").ok();
    }
    done = ok;
  } catch (...) {
    done = false;
  }
  if (done) fin.renamed = publish_run_folder(setup_.run_dir, setup_.overwrite).renamed;
  if (!fin.renamed) fin.status = RunStatus::ABORT_IO;
  if (fin.status != RunStatus::REJECTED) fin.result_hash = results.result.bytes;
  final_ = fin;
  final_stop_ = stop;
  return fin;
}

}  // namespace sim::log
