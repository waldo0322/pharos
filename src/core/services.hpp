// SPDX-License-Identifier: MIT
// src/core/services.hpp (sim_core) -- interfaces shared across the firewall; no truth types (CH02 2.4.4).
// The declarations are those of the CH02 2.4.4 block.
// This header has no truth firewall guard (CH02 2.3.1); the identifier check of CH02 Algorithm 2.2 searches it, so
// the code here names no truth type and no truth field.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include <pharos/plugin_api.hpp>   // plugin::StopKind, plugin::JobState, plugin::JobKind; rng::Stream (CH08 8.6.4)
#include <pharos/track_view.hpp>   // PredictResult (CH07 7.13.5)
#include <pharos/types.hpp>

#include "core/event_queue.hpp"         // QueueItem (CH02 2.4.1)
#include "core/records/codes.hpp"       // records::JobEndCause, records::InitCause (CH12 12.8.2 codes)
#include "core/records/row_view.hpp"    // RowView, Cell (CH12 12.11.1)
#include "core/records/stream_id.hpp"   // StreamId { TRUTH, TIMELINE, MEAS, TRACK, EVAL } in the CH03 3.8.1 order;
                                        // declared there because the record hasher needs nothing else of this header

namespace sim::core {

// ---------------------------------------------------------------------------------------------------------------------
// Record bus (CH12 12.0.3).

using FileId = std::uint16_t;                                 // index of a CH12 file schema
// CH02 2.4.4: the thirteen CSV schemas of CH12 12.2.5 in ascending byte order of the file name; IDs 0 - 13, value 4
// unused.
namespace file_id {
inline constexpr FileId kDetections = 0;    // detections.csv
inline constexpr FileId kDwells = 1;        // dwells.csv
inline constexpr FileId kEvalEvents = 2;    // eval_events.csv
inline constexpr FileId kEvents = 3;        // events.csv
inline constexpr FileId kGospa = 5;         // gospa.csv; value 4 is not used
inline constexpr FileId kGridErr = 6;       // grid_err.csv
inline constexpr FileId kLooks = 7;         // looks.csv
inline constexpr FileId kQuant = 8;         // quant.csv
inline constexpr FileId kSummary = 9;       // summary.csv
inline constexpr FileId kTargets = 10;      // targets.csv
inline constexpr FileId kTracks = 11;       // tracks.csv
inline constexpr FileId kTruth = 12;        // truth.csv
inline constexpr FileId kUpdates = 13;      // updates.csv
inline constexpr std::size_t kCount = 14;
}  // namespace file_id

// Key of a multi-producer row (CH02 2.2.4, 2.4.4); unused parts 0. seq is the DetectionId of a detections.csv row and
// the first DetectionId of an updates.csv row.
//
// The record bus joins the parts of a row by the whole key, so every producer of a file and the run assembler's
// row_close use the same key. The keys, and the only code that builds them (the makers of
// core/records/row_builder.hpp):
//
//   file             { job,   track,   dwell,    seq }                               maker
//   looks.csv        { JobId, TrackId, 0,        0 }           TrackId 0 for SEARCH  looks_key(job, track)
//   tracks.csv       { 0,     TrackId, 0,        0 }                                 tracks_key(track)
//   dwells.csv       { JobId, TrackId, DwellKey, 0 }           the dwell's columns   dwell_key(job, track, dwell)
//                    { JobId, TrackId, DwellKey, 1 + TargetId } one truth row        dwell_truth_key(job, track, dwell, target)
//   detections.csv   { 0,     0,       0,        DetectionId }                       detection_key(det)
//   updates.csv      { 0,     TrackId, 0,        first DetectionId of the update }   update_key(track, first_det)
//                                                0 if the update used no detection
//
// A dwells.csv row closes with dwell_key (seq 0); its truth rows close with it.
struct RowKey {
  JobId job;
  TrackId track;
  DwellKey dwell;
  std::uint64_t seq;
};

// Some columns of a multi-producer row: one contiguous range of the schema's columns (CH02 2.4.4).
struct RowPart {
  std::uint16_t first_col;                  // 1-based column number of the CH12 column table (12.4 - 12.6)
  std::span<const Cell> cells;              // cells of columns first_col, first_col + 1, ...
};

class IRecordSink {                                           // CH12 12.0.3 RecordBus, synchronous
 public:
  virtual ~IRecordSink() = default;
  virtual void hash_record(StreamId, std::span<const std::byte> encoded) = 0;   // CH03 EQ-03-023, CH12 12.8.3
  virtual void row(FileId, const RowView& row) = 0;                               // CH12 12.3 - 12.6
  virtual void row_part(FileId, const RowKey&, const RowPart& columns) = 0;       // some columns of a row that
                                                  // several components fill (2.2.4); a column sent twice for one
                                                  // key is E-RES INTERNAL
  // RunContext closes looks, updates and tracks. WorldRecorder closes dwells and detections.
  // An unset column at close or a row still open at emit_run_metrics gives E-RES INTERNAL.
  virtual void row_close(FileId, const RowKey&) = 0;
  // 2.4b.2. args is a complete 17-column events.csv row (CH12 12.3.3): the caller sets `source`, the ID cells that
  // CH12 12.3.2 allows for a WARNING, `reason` (only W-PLG), tag, i1, i2 and f1 - f3 and leaves every other cell
  // missing; the bus sets run, t_us, event = WARNING and code = w_class (CH12 Algorithm 12.0). A missing source is
  // E-RES INTERNAL.
  virtual void warn(std::string_view w_class, Time t_us, const RowView& args) = 0;
};

// ---------------------------------------------------------------------------------------------------------------------
// Services between components.

class IPredictService {                                       // implemented by sim_control, read by sim_eval only
 public:
  virtual ~IPredictService() = default;
  virtual std::optional<PredictResult> predict(TrackId, Time t_us) const = 0;   // pure; nullopt if not live
  virtual std::optional<Vec<3>> accel(TrackId, Time t_us) const = 0;   // pure; CH07 EQ-07-062, same as accel_estimate
};

class IPluginRngFactory {      // purpose 6 (PLUGIN) streams only; holds M and r privately (2.3.2, 2.7.4)
 public:
  virtual ~IPluginRngFactory() = default;
  virtual rng::Stream make(std::uint64_t entity, std::uint64_t index) = 0;   // starts at K_plg of EQ-02-011;
                                                                             // counts the stream in the ledger
};

// The queue path of CONTROL objects (CH02 2.4.4): RunContext implements it (= *this, like IEvalTap), forwards to
// Engine::enqueue and passes it to the constructors of track management, the resource manager and the plug-in host.
// Items are built with make_item
// (core/event_queue.hpp), which sets class and rank from the kind. Nobody calls enqueue from a constructor: the
// first call is in RunContext::enqueue_initial_items() or in IPluginHost::init_all().
// The hook data of class-4 items do not pass through this interface: see control::IHookSink (control_api.hpp).
class IEventSink {
 public:
  virtual ~IEventSink() = default;
  virtual void enqueue(const QueueItem& item) = 0;   // the rules of Engine::enqueue (CH02 2.4.1): assigns key.seq;
                                                     // t < now or queue_max exceeded -> RunAbort(E-RES)
};

// ---------------------------------------------------------------------------------------------------------------------
// CONTROL -> evaluator notifications.

// Views of CONTROL-side records read by the evaluator. No truth. Their fields are the columns of the CH11 11.0.3
// input table ("evaluator input records", CH02 2.4.4); the views are not written to records.
enum class TrackRecordKind : std::uint8_t { TRACK_INIT = 1, TRACK_CONFIRM = 2, TRACK_UPDATE = 3 };

struct TrackRecordView {
  TrackRecordKind kind;
  TrackId track_id;
  Time t_us;                           // TRACK_INIT, TRACK_CONFIRM: the processing time. TRACK_UPDATE: equal to proc_us
  // TRACK_INIT (CH07 7.13.4)
  records::InitCause cause;            // CUE or SEARCH; NONE for the other kinds
  std::uint64_t source_id;             // CUE: cue_id; SEARCH: the initiating DetectionId
  // TRACK_UPDATE (right after APPLY_UPDATE, CH07 7.6.5)
  Time proc_us;                        // the LOOK_END time at which the update was applied
  JobId job_id;                        // the look that produced the detections
  bool opportunistic;
  // CH02 2.4.4: true for an ACQUIRE least-squares fix (CH07 ADD_LS_FIX), notified as TRACK_UPDATE, not an IMM update;
  // it has no updates.csv row and no track/1 UPDATE record, so the run assembler closes no row.
  bool ls_fix;
  Time t_post_us;                      // measurement time of the update
  Vec<3> x_pre_pos;                    // combined predicted position before the update at t_post_us, ENU m
                                       // (the value used for gating, CH07 EQ-07-027)
  std::span<const DetectionId> det_ids;   // every detection that this APPLY_UPDATE used; valid during the call
  Vec<6> x_upd;                        // ENU m, m/s
  Mat<6, 6> p_upd;
  double d2;                           // nu^T S^-1 nu over exactly the m_dim components that the update used
  std::int32_t m_dim;                  // 3: range and angles, 2: angles, 1: range
};

struct JobRecordView {                 // CH11 11.0.3 row JOB (CH08 8.5.2); sent when the job enters a terminal state,
                                       // or as JOB_UNSERVED at SCENARIO_END (state PENDING or RELEASED kept)
  JobId job_id;
  plugin::JobKind kind;
  TrackId track_id;                    // real TrackId; 0 for SEARCH
  Time request_us;                     // time at which the request was accepted (CH08 8.2.1)
  Time release_req_us;
  Time release_us;
  Time deadline_req_us;                // deadline set when the request was accepted; not changed by update_pending
  Time deadline_us;                    // last deadline
  Time start_us, end_us;               // plugin::kNoTime if the job never started
  std::int8_t k;
  Time dwell_us;                       // length of each dwell of the job, in every state (EQ-06-092)
  std::int8_t waveform[6];             // per dwell; all equal radar.waveform.id (CH08 8.2.1); unused entries 0
  plugin::JobState state;              // DONE, DISCARDED, CANCELLED, PENDING or RELEASED
  records::JobEndCause end_cause;      // EXPIRY, PLUGIN, TRACK_END, SCENARIO_END; NONE for DONE (CH12 12.5.2)
  Time t_state_us;                     // processing time at which the terminal state was entered; T_end for a job
                                       // left at the end
  bool clamped;
  plugin::ReleaseMode mode;
};

enum class TerminationReason : std::uint8_t {  // CH07 7.10.3 tokens except SCENARIO_END; = CH12 12.8.2 track_end_reason
  EXISTENCE = 1, COUNT_K = 2, SCORE = 3, NO_UPDATE = 4, COVARIANCE = 5, COVERAGE_EXIT = 6, SHED = 7, REJECT = 8,
  INIT_FAIL = 9 };
enum class PolicyAction : std::uint8_t { SHED = 1, REJECT = 2,     // CH11 11.0.3; codes internal, records use tokens
                                         DEFER = 3, ADMIT = 4 };   // the admission of a confirmed track was deferred;
                                                                   // a deferred track was admitted (no termination)
using StopKind = plugin::StopKind;   // CH08 8.6.4: DECISION = 1 = CH12 12.8.2 stop_kind code

struct DwellAim {                      // first DwellCommand of the look after CH08 EQ-08-011
  double r_hat_m, b_hat_rad, e_hat_rad;
  Time dwell_us = 1000;                // length of the dwells of the look: its receive window (EQ-04-037)
};

class IEvalTap {               // CONTROL -> evaluator, one way; implemented by RunContext, forwards to the evaluator
 public:
  virtual ~IEvalTap() = default;
  // -> check_before_pointing (CH02 2.3.2 routing table: every look with a track). The resource manager calls it at
  // the dispatch of every look whose job has a track (TRACK, INIT and CONFIRM), never for SEARCH. The evaluator stores
  // the aim of each; it judges, samples and warns only for the own TRACK looks of the primary confirmed track (CH11
  // 11.0.3).
  virtual void before_pointing(TrackId, Time t0, const PredictResult&, const DwellAim& aim) = 0;
  // -> on_track_record. The TRACK_INIT notifications name every TrackId of the run, each once: the run assembler
  // closes the tracks.csv rows from them in the run-end stage. After a TRACK_UPDATE notification that is not a
  // least-squares fix the run assembler closes the updates.csv row update_key(track_id, det_ids.front() or 0);
  // track management sent its columns before the call and the evaluator sends its own inside on_track_record.
  virtual void track_record(const TrackRecordView&) = 0;
  virtual void before_track_removed(TrackId, Time, TerminationReason) = 0;        // -> check_at_termination
  // -> on_job_record, and ITrackManager::on_job_end. One call per JOB record; it opens the looks.csv row
  // looks_key(job_id, track_id) of that job, which the run assembler closes at the CH12 12.5.1 row time (see
  // control::IResourceManager::fill_look_row).
  virtual void job_record(const JobRecordView&) = 0;
  virtual void policy_action(TrackId, Time, PolicyAction) = 0;                    // -> on_policy_action
  virtual void stop_record(StopKind, Time start_us, Time end_us) = 0;     // -> on_stop; CH08 Algorithm 8.8 START_STOP
  virtual void reserved_block(std::uint64_t block, Time start_us, Time end_us) = 0;   // -> on_reserved_block;
                                                                          //    CH08 Algorithm 8.10
  virtual void clamp_record(JobId, Time release_req_us, Time release_us) = 0;   // -> on_clamp; every
                                                                          //    CLAMP_MIN_REVISIT record (CH08 8.2.3)
  virtual void decision_record(std::uint16_t plugin_index, std::uint16_t decision_kind, Time) = 0;
                                                                          // -> on_decision; report_decision (CH08 8.13.1)
};

// The codes that cross from CONTROL to the records and the evaluator are equal by construction.
static_assert(static_cast<int>(TerminationReason::EXISTENCE) == static_cast<int>(EndReason::EXISTENCE) &&
              static_cast<int>(TerminationReason::INIT_FAIL) == static_cast<int>(EndReason::INIT_FAIL),
              "TerminationReason 1-9 = sim::EndReason 1-9 (CH07 7.13.5)");
static_assert(static_cast<int>(PolicyAction::SHED) + 6 == static_cast<int>(EndReason::SHED) &&
              static_cast<int>(PolicyAction::REJECT) + 6 == static_cast<int>(EndReason::REJECT),
              "PolicyAction + 6 = the EndReason of the same name");
static_assert(static_cast<int>(plugin::JobState::RELEASED) == static_cast<int>(records::JobState::RELEASED) &&
              static_cast<int>(plugin::JobKind::SEARCH) == static_cast<int>(records::TaskKind::SEARCH),
              "plug-in API codes = CH12 12.8.2 record codes");

}  // namespace sim::core
