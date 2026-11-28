// SPDX-License-Identifier: MIT
// src/log/log_api.hpp  (sim_log) -- the record bus as run_one sees it: the types LogLevel and RunStatus of CH12 12.0.3
// and the declarations of the CH02 2.4.4 block (RunStop, ManifestView, ILogSink).
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <pharos/types.hpp>

#include "core/errors.hpp"                 // core::StopRecord: one row of the run.stop table (CH02 2.4b.3)
#include "core/records/codes.hpp"          // records::RunStatus (CH12 12.8.2 codes)
#include "core/records/eval_records.hpp"   // records::EvalMetricRec: one summary.csv row
#include "core/records/row_view.hpp"       // core::Cell, core::RowView (CH12 12.11.1)
#include "core/services.hpp"               // core::IRecordSink

namespace sim::log {

using Cell = core::Cell;
using RowView = core::RowView;

enum class LogLevel : std::uint8_t { L0 = 0, L1 = 1, L2 = 2, L3 = 3 };
enum class RunStatus : std::uint16_t { OK = 1, REJECTED = 2, ABORT_PLUGIN = 3, ABORT_NUMERIC = 4,
                                       ABORT_RESOURCE = 5, ABORT_IO = 6, ABORT_USER = 7 };
static_assert(static_cast<int>(RunStatus::OK) == static_cast<int>(core::records::RunStatus::OK) &&
              static_cast<int>(RunStatus::ABORT_USER) == static_cast<int>(core::records::RunStatus::ABORT_USER),
              "RunStatus = the CH12 12.8.2 run_status codes");

struct ManifestView {                  // manifest fields known at run start
  std::string_view scenario_id;        // run.scenario_id
  std::string_view run_id;             // run.run_id
  std::string_view policy_name;        // run.policy_name
  std::int64_t master_seed;            // run.master_seed, [0, 2^63-1] (CH02 2.4.5)
  std::uint32_t run_index;             // run.run_index
  LogLevel level;                      // effective log level (log.level)
};

// Internal types of CH02 2.4.5.
struct FinalResult {
  RunStatus status;                            // final status: ABORT_IO if the finalisation itself failed
  std::array<std::uint8_t, 32> result_hash;    // all zero for REJECTED
  bool renamed;                                // the run folder lost its .tmp suffix
};

// run.stop of the CH02 2.4b.3 table and the source of the events.csv ERROR row: the StopRecord that the table functions
// of core/errors.hpp return (code empty = JSON null for ABORT_USER).
using RunStop = core::StopRecord;

// src/log/manifest_inputs.hpp: one member group per stage of CH02 Algorithm 2.8, written by run_one only; a group that
// was never written takes the value CH12 12.7.5 gives for a REJECTED run (CH02 2.4.4).
struct ManifestInputs;

class ILogSink : public core::IRecordSink {                   // RecordBus with writers and hashers
 public:
  virtual void attach(core::IRecordSink* consumer) = 0;      // GUI tap (CH13 13.1.4): receives every complete row view
                                                             // (row(), and each multi-producer row at its row_close)
                                                             // and every warn() call, before the level and file
                                                             // filters; hash_record() and row_part() are not
                                                             // forwarded; attached once before the first record;
                                                             // consumer only (CH12 Algorithm 12.0)
  // Once, right after rc.wire() and before attach(); never for a REJECTED run; creates the CSV writers (CH02 2.4.4,
  // CH12 12.0.3). A row or a row part before begin_run is E-RES INTERNAL. SPEC-GAP: CH02 2.4.4 does not say what
  // finalize does for a run that stopped before begin_run; if finalize gets a status other than REJECTED and
  // begin_run was never called, it performs begin_run itself first, so that every ABORT run has the files of its
  // level (CH12 12.1.2).
  virtual void begin_run(const ManifestView&) = 0;
  virtual ManifestInputs& manifest() = 0;                    // see ManifestInputs; run_one only
  // The summary.csv rows of an OK run (CH02 2.4.4, CH12 12.6.4). rows: the RunEvalSummary rows, summary.csv order,
  // without WARN_COUNT. The bus appends the WARN_COUNT rows from its counters as they are at this call, emits one eval
  // METRIC record per row in that order, and keeps the rows for Algorithm 12.1. Called once, between
  // IEvaluator::finish() and IEvaluator::emit_quant(); never for a run that is not OK.
  // The rows carry what the CH12 12.6.4 form table writes (eval::RunEvalSummary): a defined QUANT row has Q_p
  // (CH11 EQ-11-041) in y; the bus writes it in the `value` column of summary.csv, leaves the `y` column empty and
  // encodes the METRIC record without y. A defined MEAN or QUANT row without y, a RATIO or RMS row without a and b,
  // or a value that is not finite ends the run here (E-RES INTERNAL, E-NUM NONFINITE).
  // Every multi-producer row is closed by now (the tracks.csv rows close right after IEvaluator::finish()); a row
  // that still waits for its row_close is E-RES INTERNAL.
  virtual void emit_run_metrics(std::span<const core::records::EvalMetricRec> rows) = 0;
  virtual FinalResult finalize(RunStatus status, const RunStop* stop_or_null,
                               std::span<const std::pair<std::string, double>> extra_perf) = 0;
                                                             // CH12 Algorithm 12.1; called exactly once;
                                                             // stop_or_null: nullptr for OK and REJECTED;
                                                             // extra_perf = IRunObserver::perf(), into env.perf
};
}  // namespace sim::log
