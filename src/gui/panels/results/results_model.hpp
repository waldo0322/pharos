// SPDX-License-Identifier: MIT
// Content of the RESULTS screen (CH13 13.2.12), headless: the header from manifest.json and DONE, the summary.csv
// table, the target table with the cause counts, the tracks.csv table, the per-target lifetime bands and the series the
// band figure exports. Every table cell keeps its CSV bytes for the exact copy (REQ-GUI-045) and gets its screen text
// once, by the 13.4.4 rule of its column, when the folder is read.
//
// Operator view (13.3.2): the target table and its cause bars are shown in both views (13.3.2 last bullet). The
// summary.csv rows of the 13.3.2 closed list, the evaluator columns 21 - 31 of tracks.csv and the lifetime bands are
// analyst elements.
// SPEC-GAP: 13.2.12 says "the summary.csv rows as they are"; 13.3.2 names only the RESOURCES summary values in its closed
// list; RESULTS applies the same list (gui/model/truth_filter.hpp), and treats the evaluator columns of tracks.csv
// (CH12 12.6.1 producer table, rows 21 - 31) and the bands (coverage interval, F1 marks) as truth elements.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/display/quantity.hpp"
#include "gui/panels/results/csv_text.hpp"
#include "gui/panels/results/run_files.hpp"
#include "gui/panels/results/series_export.hpp"

namespace sim::gui::results {

// ------------------------------------------------------------------------------------------------- tables

enum class TextRule : std::uint8_t {
  QUANTITY,       // the 13.4.4 row of the column's quantity kind
  SUMMARY_VALUE   // summary.csv value: the token-suffix rule of 13.4.4 with the unit after the number
};

struct ColumnDef {
  std::string_view name;                                   // CSV field name, retained for exact copy and tooltips
  display::Quantity quantity = display::Quantity::TOKEN;   // 13.4.4 screen kind
  std::string_view unit;                                   // CH12 unit of the column, "" for none
  bool analyst = false;                                    // shown only with truth display on (13.3.2)
  TextRule rule = TextRule::QUANTITY;
};

// The summary.csv columns (e, metric, group, form, a, b, y, value, n), the ten targets.csv columns of the target
// table, and the tracks.csv columns (CH12 12.6.1, all 32; columns 21 - 31 are analyst columns).
std::span<const ColumnDef> summary_columns() noexcept;
std::span<const ColumnDef> target_columns() noexcept;
std::span<const ColumnDef> track_columns() noexcept;

// Screen text of one CSV cell by its column (empty stays empty; text that is not a number is shown as it is).
std::string cell_screen_text(std::string_view cell, const ColumnDef& col);
// Column head: the CSV name with the screen unit, "t_evt_us [s]".
std::string column_head_text(const ColumnDef& col);

// A CSV log with the columns one table shows. Columns the file does not have are left out; a tracks.csv column the
// list does not know (a later MINOR version) is shown as text.
class TextTable {
 public:
  TextTable(CsvText csv, std::span<const ColumnDef> shown, bool all_file_columns = false);

  const CsvText& csv() const noexcept { return csv_; }
  std::span<const ColumnDef> columns() const noexcept { return cols_; }
  std::size_t rows() const noexcept { return csv_.rows(); }
  std::string_view exact(std::size_t row, std::size_t col) const noexcept { return csv_.cell(row, csv_col_[col]); }
  const std::string& screen(std::size_t row, std::size_t col) const noexcept { return screen_[row * cols_.size() + col]; }
  std::optional<std::size_t> find(std::string_view name) const noexcept;  // shown column of that CSV name
  // All rows sorted by shown column col: numbers by value, tokens by bytes, empty cells last; ties keep file order.
  std::vector<std::size_t> sorted(std::size_t col, bool descending) const;

 private:
  CsvText csv_;
  std::vector<std::string> extra_names_;  // names of file columns the list does not know (cols_ points into them)
  std::vector<ColumnDef> cols_;
  std::vector<std::size_t> csv_col_;
  std::vector<std::string> screen_;   // rows x shown columns
};

// ------------------------------------------------------------------------------------------------- header

struct FlagFact {
  std::string_view name;     // manifest flags.<name>
  std::optional<bool> value;
};
struct StopFact {
  std::string t_us, code, rule, message;   // manifest run.stop (code is "" for null)
};

struct ResultsHeader {
  bool has_manifest = false;
  std::string status;                      // manifest run.status; DONE status when there is no manifest
  std::string result_hash;                 // manifest results.result_hash; DONE's when there is no manifest
  std::string policy_name, scenario_id, master_seed, run_id, log_level;
  std::uint32_t run_index = 0;
  std::optional<bool> exploratory;         // flags.exploratory (standard-option classification, CH12 Algorithm 12.3)
  std::vector<std::string> reasons;        // flags.exploratory_reasons
  std::array<FlagFact, 3> flags{{{"oracle", {}}, {"plugin_lenient", {}}, {"allow_unknown_keys", {}}}};
  std::string commit;                      // tool.code.commit
  std::optional<bool> dirty;               // tool.code.dirty
  std::string tag;                         // tool.code.tag ("" for null)
  std::optional<StopFact> stop;            // run.stop
  std::string spec_version, config_hash, h_cfg;
  Time t_end_us = -1;                      // config.resolved run.end_us
};
using Qualifications = std::vector<std::pair<std::string, std::string>>;
Qualifications run_qualifications(const serial::Value* record, const std::filesystem::path& folder);
ResultsHeader read_header(const RunFiles& f);

// Something the screen says about the folder instead of (or next to) its content.
enum class NoteKind : std::uint8_t {
  NO_DONE, DONE_FORMAT, NO_MANIFEST, MANIFEST_JSON, MANIFEST_HASH, DONE_MANIFEST, NO_FILE, FILE_UNREADABLE, CSV_FORMAT
};
struct Note {
  NoteKind kind;
  std::string file;
  std::string detail;
};
std::string_view note_key(NoteKind k) noexcept;   // string-table key; placeholders {file}, {detail}

// ------------------------------------------------------------------------------------------------- targets

// The cause bars of 13.2.12, in this order: FAILED with cause F0, F1, F2A, F2B, F3, and CENSORED.
inline constexpr std::array<std::string_view, 6> kCauseBars{"F0", "F1", "F2A", "F2B", "F3", "CENSORED"};
inline constexpr std::size_t kExcludedFilter = kCauseBars.size();
inline constexpr std::size_t kFailuresFilter = kExcludedFilter + 1;
inline constexpr std::size_t kEvaluatedFilter = kFailuresFilter + 1;
inline constexpr std::array outcome_labels{"Never confirmed", "Position-error loss", "Primary track deleted in coverage",
    "Primary track deleted outside coverage", "Policy rejection or drop", "Ended without scored failure", "Excluded",
    "Failures", "Evaluated targets"};
struct CauseCounts {
  std::array<std::int64_t, kCauseBars.size()> n{};
  std::int64_t failed = 0;
  std::int64_t excluded = 0;   // state EXCLUDED (no bar)
  std::int64_t max() const noexcept;
};
// Bar of one targets.csv row (state, cause), or nullopt (EXCLUDED, or a token the table does not know).
std::optional<std::size_t> cause_bar(std::string_view state, std::string_view cause) noexcept;
CauseCounts count_causes(const CsvText& targets);
// Length of a bar of count n in a width of width_px, the longest bar max_n filling it.
float bar_length(std::int64_t n, std::int64_t max_n, float width_px) noexcept;

// ------------------------------------------------------------------------------------------------- lifetime bands

struct TimeSpan {
  Time a = 0;   // [a, b)
  Time b = 0;
};

// SPEC-GAP: 13.2.12 names the band parts only (coverage interval, track interval, F1, deletion, censoring). Taken here:
// One target's band: coverage interval [t_in_us, t_out_g_us) (t_out_g_us empty: T_end), the primary track
// [t_create_us, t_end_us) from tracks.csv (without tracks.csv: [t_conf_us, t_del_us)), the other tracks bound to the
// target (tracks.csv bind_target_id, analyst), and the marks: F1 at t_f1_us, delete at t_del_us unless the primary
// track lived to the scenario end (del_reason SCENARIO_END is no delete), censored at t_evt_us when state = CENSORED.
struct LifetimeBand {
  std::size_t row = 0;                 // targets.csv row
  std::int64_t target_id = 0;
  std::optional<TimeSpan> coverage;
  std::optional<TimeSpan> primary;
  std::int64_t primary_id = -1;
  std::vector<TimeSpan> others;
  std::optional<Time> f1, del, censor;
  bool excluded = false;               // state EXCLUDED
};
std::vector<LifetimeBand> build_bands(const CsvText& targets, const CsvText* tracks, Time t_end);

// The series of the band figure (13.2.12 export). SPEC-GAP: the tokens are not listed (fixed
// tokens next to the plot code):
//   COVERED_TARGETS  number of shown targets inside their coverage interval at t
//   TRACKED_TARGETS  number of shown targets whose primary track is alive at t
inline constexpr std::string_view kSeriesCoveredTargets = "COVERED_TARGETS";
inline constexpr std::string_view kSeriesTrackedTargets = "TRACKED_TARGETS";
std::vector<Series> band_series(std::span<const LifetimeBand> bands, std::span<const std::size_t> shown);
// Step function of the number of spans that contain t: a point at t = 0 and at every time the number changes.
std::vector<SeriesPoint> count_series(std::vector<TimeSpan> spans);

// Horizontal time axis of the band figure: [0, T_end] onto [x0, x0 + width].
struct TimeAxis {
  Time t_end = 0;
  float x0 = 0.0f;
  float width = 0.0f;
  float x(Time t) const noexcept;        // t clamped to [0, T_end]
  Time t_at(float px) const noexcept;    // inverse, clamped
};
// Tick times 0, s, 2s, ... <= T_end with s = {1, 2, 5} x 10^k us (k >= 3), the smallest step whose ticks are at
// least min_gap_px apart.
std::vector<Time> time_ticks(Time t_end, float width_px, float min_gap_px);
// Tick label in seconds: EQ-13-020 txt_s without the trailing zeros of the fraction ("12.5", "120").
std::string tick_text(Time t);

// ------------------------------------------------------------------------------------------------- model

std::string recorded_target(const serial::Value* manifest, std::int64_t id);
class ResultsModel;

// Rows the screen lists, in the given order. Summary: the operator view leaves out the 13.3.2 list; text (if any) must
// occur in the metric or group token, ASCII letters without case. Targets: the rows of one cause bar, or all.
std::vector<std::size_t> summary_rows(const ResultsModel& m, std::span<const std::size_t> order, bool truth_shown,
                                      std::string_view text);
std::vector<std::size_t> target_rows(const TextTable& targets, std::span<const std::size_t> order,
                                     std::optional<std::size_t> bar);

class ResultsModel {
 public:
  // Builds everything from the files; t_end_hint (RunStatic T_end, or -1) is used when the manifest has no
  // run.end_us.
  void load(RunFiles files, Time t_end_hint);
  void clear();
  bool loaded() const noexcept { return loaded_; }

  const RunFiles& files() const noexcept { return files_; }
  const ResultsHeader& header() const noexcept { return header_; }
  std::span<const Note> notes() const noexcept { return notes_; }
  const TextTable* summary() const noexcept { return summary_ ? &*summary_ : nullptr; }
  const TextTable* targets() const noexcept { return targets_ ? &*targets_ : nullptr; }
  const TextTable* tracks() const noexcept { return tracks_ ? &*tracks_ : nullptr; }
  // Per summary.csv row: hidden in the operator view (the 13.3.2 closed list).
  bool summary_hidden(std::size_t row) const noexcept { return row < summary_hidden_.size() && summary_hidden_[row]; }
  std::size_t summary_hidden_count() const noexcept;
  const CauseCounts& causes() const noexcept { return causes_; }
  std::span<const LifetimeBand> bands() const noexcept { return bands_; }
  Time t_end() const noexcept { return t_end_; }
  ExportIdentity export_identity() const;

 private:
  std::optional<TextTable> table(FileText& f, std::string_view file, std::span<const ColumnDef> cols, bool all);

  bool loaded_ = false;
  RunFiles files_;
  ResultsHeader header_;
  std::vector<Note> notes_;
  std::optional<TextTable> summary_, targets_, tracks_;
  std::vector<std::uint8_t> summary_hidden_;
  CauseCounts causes_;
  std::vector<LifetimeBand> bands_;
  Time t_end_ = 0;
};

}  // namespace sim::gui::results
