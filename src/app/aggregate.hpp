// SPDX-License-Identifier: MIT
// src/app/aggregate.hpp (sim_app). The campaign aggregation of CH12 Algorithm 12.5 with the batch files of 12.10.3:
//   - RunData: what Algorithm 12.5 reads from one run folder (DONE, manifest, summary.csv, quant.csv, targets.csv,
//     grid_err.csv, scenario.resolved.toml); read_run_folder() (aggregate_read.cpp) fills it from the files, never
//     from worker memory (CH03 3.9.2);
//   - aggregate(): batch_runs rows, the DESC rows of the summary rows, the KM / AJ rows and the target-class rows,
//     the DECISION rows with the abort imputation, batch_timeseries, batch_capacity and batch_pairs, on the
//     statistics of MDL-EVL-STAT-v1 (src/eval/stats); the H_camp records; the campaign warnings;
//   - the CSV text of the five batch files (CH12 12.2.1 value rules).
// Sums run over runs in ascending run number and are one binary64 operation each (CH12 12.10.4), so the result does
// not depend on the number of worker threads or on a resume.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/json.hpp"
#include "eval/stats/capacity.hpp"
#include "eval/stats/metric_row.hpp"
#include "eval/stats/paired.hpp"
#include "eval/stats/stat_types.hpp"
#include "eval/stats/target_terms.hpp"
#include "log/log_api.hpp"
#include "log/manifest_campaign.hpp"

namespace sim::app::campaign {

namespace stats = sim::eval::stats;

// One summary.csv row (CH12 12.6.4, columns 4 - 12).
struct SummaryRow {
  std::optional<std::int64_t> e;          // empty for a count row
  std::string metric;
  std::string group;
  std::string form;                       // RATIO, RMS, MEAN, QUANT, COUNT
  std::optional<double> a, b, y, value;
  std::int64_t n = 0;
};

struct QuantSamples {                     // quant.csv of one metric: the multiset, counts expanded, ascending
  std::int64_t e = 0;
  std::vector<double> values;
};

struct GridErrRow {                       // grid_err.csv (CH12 12.6.7) columns the time series reads
  std::int64_t target_id = 0;
  std::int64_t t_rel_us = 0;
  double e2_pos_m2 = 0.0;
  double e2_vel_m2ps2 = 0.0;
  double e2_acc_m2ps4 = 0.0;
};

// What Algorithm 12.5 reads of one planned run.
struct RunData {
  std::int64_t cell = 0;
  std::uint32_t run = 0;
  std::uint8_t stage = 1;
  log::RunStatus status = log::RunStatus::OK;
  bool exploratory = false;                         // manifest flags.exploratory
  std::vector<std::string> exploratory_reasons;     // manifest flags.exploratory_reasons
  std::string result_hash_hex;                      // DONE result_hash (64 digits; empty for REJECTED)
  std::array<std::uint8_t, 32> result_hash{};       // the same 32 bytes (EQ-12-012); all zero for REJECTED
  std::string build_identity;                       // JCS of tool.code.commit, tool.spec_version, build, registry.hash
  std::string l1_identity;                          // JCS of the L1 owner, parameters and class dwell counts, empty if unknown
  std::vector<SummaryRow> summary;                  // summary.csv rows (empty for REJECTED)
  std::vector<QuantSamples> quant;                  // quant.csv, by e
  std::vector<stats::TargetRow> targets;            // targets.csv, TargetId order
  std::optional<std::vector<GridErrRow>> grid_err;  // grid_err.csv when the run wrote it (level L2 or higher)
  std::int64_t n_max = 0;                           // scenario target count of scenario.resolved.toml (stopped runs)
  std::map<std::string, std::int64_t> n_max_class;  // the same per track class
};

// The configuration of a cell that the aggregation needs (from its resolved configuration C).
struct CellSetup {
  std::int64_t cell = 0;
  std::string arm;                                  // arm name; empty without arms
  bool excluded = false;
  std::vector<std::size_t> axis_index;              // i_l of EQ-10-020
  stats::AccSampleSet acc = stats::AccSampleSet::kMaintained;     // evaluation.acc.sample_set
  stats::CostSampleSet cost = stats::CostSampleSet::kMaintained;  // evaluation.cost.sample_set
  std::vector<double> rt_quantiles{0.5, 0.95, 0.99};              // evaluation.rt.quantiles (metrics 28 - 30)
  std::vector<std::int64_t> survival_metrics;       // KM / AJ rows in ascending e: 74, 75, 100 + j, 200 + 10 q' + j
  std::vector<std::int64_t> report_times_us;        // tau_j of evaluation.survival.report_times_s, microseconds
  std::vector<SummaryRow> fixed_rows;               // the summary row set with empty values (REJECTED runs)
  double rho_s = 0.0;                               // declared search occupancy rho_s of C (CH08 EQ-08-025)
};

struct PairDecl {                                   // one [[pair]] (CH10 10.8.1)
  std::string hypothesis;
  std::string base;
  std::vector<std::string> arms;                    // resolved: never empty (every arm but base when the file says [])
  std::vector<std::int64_t> metrics;
};

struct CapacityAxis {                               // evaluation.cap.axis
  std::size_t axis = 0;                             // axis index l of EQ-10-020
  std::vector<std::int64_t> n;                      // numeric value of the capacity key at each axis index
};

struct AggregateInput {
  std::vector<std::size_t> axis_sizes;              // n_l
  std::vector<std::string> arms;                    // arm names in file order (empty without arms)
  bool decision = true;                             // campaign.cell_kind = DECISION
  stats::StatParams params;                         // evaluation.stat.*, evaluation.cap.f_max, M
  stats::Criterion criterion = stats::Criterion::kPooled;   // evaluation.cap.criterion
  std::optional<CapacityAxis> capacity;
  std::vector<PairDecl> pairs;
  std::vector<CellSetup> cells;                     // every cell, cell order
  // The planned runs of one cell, any order (sorted by run number here). The aggregation asks for one cell at a time
  // and drops its data after the cell's rows (pairs ask for their two cells again), so the memory held is that of
  // one or two cells. The product reads run folders (CH03 3.9.2: never worker memory) and throws AggregateReadError
  // when a file check fails; tests use in_memory().
  std::function<std::vector<RunData>(std::int64_t cell)> load;
  std::int64_t stage1_runs = 0;                     // N1 (the stage-1 runs of a cell are r0 .. r0 + N1 - 1)
  std::int64_t run_index_base = 0;                  // r0
  bool intervals = true;                            // false: every interval is NONE (the CH12 TV-LOG-009 and
                                                    // TV-LOG-011 blocks print rows without intervals)
};

// One batch_cells.csv row: the MetricRow, the form token as written (COUNT rows are MEAN rows of the statistics) and
// the cell's search_share_low (column 22, CH12 12.10.3).
struct CellRow {
  stats::MetricRow row;
  std::string form;
  bool search_share_low = false;
};

// One batch_pairs.csv row: the paired-comparison row and comparable (column 18, CH12 12.10.3).
struct PairCsvRow {
  stats::PairRow row;
  bool comparable = false;
  std::string reason;  // README.txt
};

struct TimeseriesRow {
  std::int64_t cell = 0;
  std::int64_t t_rel_us = 0;
  std::int64_t n_runs = 0;
  double rmse_pos_m = 0.0;
  double rmse_vel_mps = 0.0;
  double rmse_acc_mps2 = 0.0;
};

// The decision of one decision cell for metric 1 under evaluation.cap.criterion (the stage-2 rule, CH12 12.10.4,
// and cells[].decision of the campaign manifest).
struct CellDecisionSummary {
  std::int64_t cell = 0;
  stats::Decision decision = stats::Decision::kUndecided;
  std::optional<double> lower;                      // L^dec_{a_s}, U^dec_{a_s} of the ALL row (POOLED only)
  std::optional<double> upper;
  std::int64_t n_stopped = 0;                       // deterministic stops among the cell's runs
};

// The text of one batch file and its data-row count.
struct BatchText {
  std::string text;
  std::int64_t rows = 0;
};

// A run folder that fails a check of Algorithm 12.5 while a cell is loaded (E-IO, exit code 1, no campaign file).
class AggregateReadError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct AggregateResult {
  BatchText runs_csv;                               // batch_runs.csv, written while the cells are read
  std::vector<CellRow> cells;                       // batch_cells.csv rows in file order
  std::vector<PairCsvRow> pairs;                    // batch_pairs.csv
  std::vector<stats::CapacityRow> capacity;         // batch_capacity.csv (rows = present points)
  std::vector<TimeseriesRow> timeseries;            // batch_timeseries.csv
  std::vector<CellDecisionSummary> decisions;       // decision cells (not excluded), cell order
  std::vector<log::CampaignWarning> warnings;       // W-ABORTED, W-EMPTYCELL, W-BOOTUNDEF in the order they arose
  std::vector<log::CampaignRun> hash_runs;          // H_camp records, plan order
  bool mixed_build = false;
};

// Algorithm 12.5 on runs that passed the file checks (no run stopped for an environment cause). StatsError from the
// statistics is a process-level error of the caller.
[[nodiscard]] AggregateResult aggregate(const AggregateInput& in);

// --- batch file text (CH12 12.10.3, 12.2.1) --------------------------------------------------------------------------

// A loader over runs held in memory (tests, and data built elsewhere).
[[nodiscard]] std::function<std::vector<RunData>(std::int64_t cell)> in_memory(std::vector<RunData> runs);

[[nodiscard]] BatchText batch_cells_csv(std::span<const CellRow> rows);
[[nodiscard]] BatchText batch_pairs_csv(std::span<const PairCsvRow> rows);
[[nodiscard]] BatchText batch_capacity_csv(std::span<const stats::CapacityRow> rows);
[[nodiscard]] BatchText batch_timeseries_csv(std::span<const TimeseriesRow> rows);

// --- run folder files (aggregate_read.cpp) --------------------------------------------------------------------------

// The three lines of DONE (CH12 12.1.3); nullopt when the file is missing or malformed.
struct DoneFile {
  log::RunStatus status = log::RunStatus::OK;
  std::string result_hash;                          // 64 hex digits, empty for REJECTED
  std::string manifest_sha256;
};
[[nodiscard]] std::optional<DoneFile> parse_done(std::string_view text);
[[nodiscard]] std::optional<DoneFile> read_done(const std::filesystem::path& run_dir);

// DONE against the manifest it authenticates (CH12 12.1.3, 12.7.1), the check of log::done_contradiction: the DONE
// status is run.status, and the DONE result_hash is results.result_hash, or empty with results null for REJECTED.
// What differs first, as text; nullopt when they agree. The aggregation (read_run_folder) applies it to every folder.
[[nodiscard]] std::optional<std::string> done_manifest_mismatch(const DoneFile& done, const serial::Value& manifest);

// run.stop of a manifest (CH12 12.7.1): rule and t_us text, empty when null.
struct StopTriple {
  log::RunStatus status = log::RunStatus::OK;
  std::string rule;
  std::string t_us;
  friend bool operator==(const StopTriple&, const StopTriple&) = default;
};

struct RunRead {
  enum class Kind : std::uint8_t { kOk, kNoDone, kMismatch };
  Kind kind = Kind::kOk;
  std::string detail;                               // what failed (kNoDone, kMismatch)
  RunData data;
  StopTriple stop;                                  // status from DONE, rule and t_us from manifest run.stop
  std::string reason;                               // code, t_us and message of a stop, or the first validation error
                                                    // of a REJECTED run; empty for OK
};

// Algorithm 12.5 for one run folder: DONE and the manifest against DONE.manifest_sha256 and done_manifest_mismatch
// (status, stop, flags, build identity); with read_files also the CSV files the aggregation reads (summary.csv,
// quant.csv, targets.csv, grid_err.csv) against sha256_content of manifest log.files. An OK run must list
// summary.csv, quant.csv and targets.csv there, and grid_err.csv when its log.level is L2 or L3; its summary.csv must
// hold the fixed row set of CH12 12.6.4 (log::summary_row_set()). A stopped (ABORT_*) run must list summary.csv, with
// the fixed row set in the ABORT form (a, b, y, value empty, n = 0). A numeric summary.csv cell (e, a, b, y, value, n)
// that is neither a number of its column nor, where the column is nullable, empty is a mismatch. With read_scenario,
// scenario.resolved.toml is checked against its manifest config.files SHA-256 before its target counts are read (a
// stopped run).
[[nodiscard]] RunRead read_run_folder(const std::filesystem::path& run_dir, std::int64_t cell, std::uint32_t run,
                                      std::uint8_t stage, bool read_files, bool read_scenario);

// Scenario target counts of scenario.resolved.toml text: all targets, and per track_class.
struct TargetCounts {
  std::int64_t all = 0;
  std::map<std::string, std::int64_t> by_class;
};
[[nodiscard]] std::optional<TargetCounts> scenario_target_counts(std::string_view toml_text);

// Run status <-> token (CH12 12.1.3).
[[nodiscard]] std::string_view status_token(log::RunStatus s) noexcept;
[[nodiscard]] std::optional<log::RunStatus> parse_status(std::string_view token) noexcept;
[[nodiscard]] stats::RunStatus stats_status(log::RunStatus s) noexcept;

// CH12 12.1.3: a stop whose cause is the environment (ABORT_IO, ABORT_USER, ABORT_RESOURCE with rule MEMORY,
// INTERNAL, MXCSR_START, MXCSR_ENGINE or MXCSR_END). Every other ABORT_* is deterministic.
[[nodiscard]] bool environment_stop(log::RunStatus s, std::string_view rule) noexcept;

// The KM / AJ metric list of a cell (CH11 11.10.9): 74, 75, 100 + j and 200 + 10 q' + j for j < J report times.
[[nodiscard]] std::vector<std::int64_t> survival_metric_list(std::size_t report_times);
// The batch_cells.csv metric token of a KM / AJ row (CH12 12.10.3).
[[nodiscard]] std::string survival_token(std::int64_t e);

}  // namespace sim::app::campaign
