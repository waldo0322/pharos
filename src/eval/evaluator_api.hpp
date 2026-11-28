// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/evaluator_api.hpp  (sim_eval) -- the evaluator as the run assembler sees it (CH02 2.4.4, CH11 11.0.3).
// The declarations are those of the CH02 2.4.4 block.

#include <cstdint>
#include <optional>
#include <vector>

#include <pharos/track_view.hpp>   // PredictResult (CH07 7.13.5)
#include <pharos/types.hpp>

#include "core/records/codes.hpp"          // records::Cause (CH12 12.8.2)
#include "core/records/eval_records.hpp"   // records::EvalMetricRec: one summary.csv row / eval METRIC record
#include "core/services.hpp"               // DwellAim, TrackRecordView, JobRecordView, TerminationReason, PolicyAction
#include "world/ids.hpp"                   // TargetId, TruthEndReason
#include "world/radar/truth_sidecar.hpp"   // TruthSidecar (CH06 6.13.1)
#include "world/target/target_api.hpp"     // CueEvent (CH02 2.4.2)

namespace sim::eval {

using core::DwellAim;
using core::JobRecordView;
using core::PolicyAction;
using core::TerminationReason;
using core::TrackRecordView;

// CH11 11.12 RunEvalSummary: the run values of the evaluator. finish() itself emits the eval TARGET records and the
// targets.csv and tracks.csv rows; what it returns are the summary.csv rows that the run assembler passes to
// ILogSink::emit_run_metrics: the metric rows in ascending e, then the count rows in the CH12 12.6.4 order, without
// the WARN_COUNT rows, which the record bus appends from its own counters.
// The rows carry what the 12.6.4 form table writes: a RATIO or RMS row its sums a and b (0.0 without samples), a
// defined MEAN row its value in y, and a defined QUANT row the quantile Q_p of CH11 EQ-11-041 in y (the bus has no
// sample multiset to compute it from; it writes y of a QUANT row into the `value` column, leaves the `y` column
// empty and encodes the METRIC record without y). An undefined MEAN or QUANT row has y empty.
struct RunEvalSummary {
  std::vector<core::records::EvalMetricRec> rows;   // metric and group tokens are string literals
};

// Evaluator state that the read view of CH13 13.3b.4 shows (eval_tracks, eval_targets) and that the oracle and the
// dwells.csv "bound" column need (CH02 2.4.4 IEvalReadView). Pure reads; they change nothing and write no record.
enum class TargetEvalState : std::uint8_t { PRE = 0, OPEN = 1, HELD = 2, FAILED = 3, CENSORED = 4, EXCLUDED = 5 };
                                       // CH11 Algorithm 11.5: PRE before the coverage entry, OPEN while judged

struct TrackEval {
  world::TargetId target;              // binding pi(c) of CH11 EQ-11-003; world::kNoTarget if none
  bool f1_lost;                        // F1 state of the track: true once a lost judgement is on record
  Time t_f1_us;                        // time of that judgement; -1 if none
  bool misassoc;                       // EVAL_MISASSOC recorded for the track
};

struct TargetEval {
  TargetEvalState state;
  core::records::Cause cause;          // F0 .. F3; NONE unless FAILED
  Time t_in_us;                        // coverage entry; -1 while PRE
};

class IEvalReadView {                  // what core::EngineReadView::eval() returns
 public:
  virtual ~IEvalReadView() = default;
  virtual std::optional<world::TargetId> bound_target(TrackId) const = 0;   // pi(c); nullopt: no binding or not live
  virtual TrackEval track_eval(TrackId) const = 0;
  virtual TargetEval target_eval(world::TargetId) const = 0;
};

class IEvaluator : public IEvalReadView {                     // CH11 11.0.3 Evaluator plus the sidecar input
 public:
  virtual ~IEvaluator() = default;
  virtual void on_truth_spawn(world::TargetId, Time) = 0;
  virtual void on_cue(const world::CueEvent&) = 0;
  virtual void on_sidecar(const world::TruthSidecar&) = 0;    // LOOK_END, before CONTROL processing (2.2.2)
  virtual void on_eval_tick(Time) = 0;                        // class 3
  // aim: r_hat_m, b_hat_rad, e_hat_rad of the first DwellCommand after CH08 EQ-08-011. Called at the dispatch of
  // every look whose job has a track (TRACK, INIT, CONFIRM; see core::IEvalTap::before_pointing): the aim columns of
  // looks.csv (CH12 12.5.2, 99 - 107) are filled for all of them. The F1 judgement, the pointing sample and
  // W-EVLBWCLAMP are made only for own TRACK looks of the primary confirmed track (CH11 11.0.3).
  virtual void check_before_pointing(TrackId, Time t0, const PredictResult&, const DwellAim& aim) = 0;
  // TRACK_INIT, TRACK_CONFIRM, TRACK_UPDATE (CH11 11.0.3). For a TRACK_UPDATE the evaluator sends updates.csv
  // columns 51 - 61 with the key update_key(track_id, first DetectionId or 0) of core/records/row_builder.hpp.
  // TrackRecordView::ls_fix marks a notification without an updates.csv row: no columns are due for it, and the
  // run assembler drops any that an implementation still sends (src/app/record_gate.hpp).
  virtual void on_track_record(const TrackRecordView&) = 0;
  virtual void check_at_termination(TrackId, Time, TerminationReason) = 0;
  virtual void on_job_record(const JobRecordView&) = 0;
  virtual void on_policy_action(TrackId, Time, PolicyAction) = 0;
  virtual void on_stop(core::StopKind, Time start_us, Time end_us) = 0;          // STOP intervals (CH11 11.0.3)
  virtual void on_reserved_block(std::uint64_t block, Time start_us, Time end_us) = 0;   // RESERVED intervals
  virtual void on_clamp(JobId, Time release_req_us, Time release_us) = 0;        // CLAMP_MIN_REVISIT
  virtual void on_decision(std::uint16_t plugin_index, std::uint16_t decision_kind, Time) = 0;   // N_DECISIONS
  virtual void on_truth_end(world::TargetId, Time, world::TruthEndReason) = 0;
  virtual void on_scenario_end(Time t_end) = 0;
  // The evaluator's columns of a looks.csv row (CH12 12.5.2 columns 98 - 125). The run assembler calls this right
  // before every looks.csv row_close, after control::IResourceManager::fill_look_row of the same job; the evaluator
  // sends its columns with IRecordSink::row_part and the key looks_key(job, track). track = 0 (SEARCH job): every
  // cell missing.
  virtual void fill_look_row(JobId job, TrackId track, Time now) = 0;
  virtual RunEvalSummary finish() = 0;            // run-end stage, status OK only: TARGET records, targets.csv
                                                  // and tracks.csv rows; returns the summary rows
  // The eval stream order is TARGET, METRIC, QUANT (CH12 12.8.4) and the METRIC records hold the WARN_COUNT rows that
  // only the record bus can count, so the run-end stage is finish() -> ILogSink::emit_run_metrics(rows) ->
  // emit_quant(), which writes the QUANT records and quant.csv (CH02 2.4.4).
  virtual void emit_quant() = 0;
};
}  // namespace sim::eval
