// SPDX-License-Identifier: MIT
// Snapshot of CH13 13.3b.4: the only data the engine thread hands to the render thread (through the triple buffer of
// Algorithm 13.6). It holds the header, the state tables, the ring and string increments after the acknowledged
// sequence numbers (13.3b.6) and the open occupancy bins. The engine-side GuiObserver (or the fake run source) owns
// the back slot and writes it; the render thread owns the front slot and reads it until its next acquire().
//
// Each slot reserves its ring and string storage on first use. The ring sizes determine the ring capacity. The string
// area has a fixed size (kStringAreaBytes). The state tables grow by doubling in the writer's slot and never shrink, so
// publishing allocates nothing once the capacities are reached.
#pragma once

#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "eval/evaluator_api.hpp"
#include "gui/model/ring.hpp"
#include "gui/model/run_result.hpp"
#include "gui/model/run_static.hpp"

namespace sim::gui {

enum class Boundary : std::uint8_t { START, INSTANT, STEP, END };           // run start, instant, in-instant step, run end
enum class RunState : std::uint8_t { RUNNING, PAUSED, STEPPING, FINALIZING };  // Algorithm 13.5 mode; END -> FINALIZING

std::string_view to_token(Boundary b) noexcept;
std::string_view to_token(RunState s) noexcept;

struct SnapshotHeader {
  std::uint64_t seq = 0;                // 1, 2, ... (0: slot never written)
  Boundary boundary = Boundary::START;
  Time t_us = -1;                       // t_last; STEP: the instant in progress; -1 before the first instant
  std::int64_t step_in_instant = 0;     // STEP only
  Time t_next_us = -1;                  // t_n; -1 when the queue is empty. START: 0 (13.3b.4)
  RunState run_state = RunState::RUNNING;
  std::uint64_t step_interrupt_seq = 0; // acknowledged safe-boundary interruptions
  std::uint64_t step_done_seq = 0;      // finished single-step commands; increases -> STEP_REACHED (13.3b.10)
  std::int64_t speed_pm = 1000;         // S_pm, 0 = maximum speed
  std::int64_t anchor_t_us = 0;         // t_a
  std::int64_t anchor_w_us = 0;         // w_a
  std::int64_t t_hold_us = 0;           // t_hold
  std::int64_t lag_w_us = 0;            // Lambda_w of the last sample, 0 without a sample
  std::int64_t drop_us = 0;             // Lambda_drop
  std::int64_t wall_us = 0;             // wall clock at publication
  std::uint64_t n_instants = 0;         // instants processed so far
  std::uint64_t n_steps = 0;            // steps (CH03 3.9.1) processed so far
  std::uint64_t checksum = 0;           // FNV-1a 64 of the content (snapshot_checksum); 0 when not computed
  std::optional<StopInfo> stop;         // set in the END snapshot of a stopped run
  const RunStatic* run_static = nullptr;  // immutable copy owned by the render-side session
};

// The plug-in API enumerations (CH08 8.6.4), whose values are the CH12 record codes, and the evaluator's target state
// (CH11 Algorithm 11.5, eval/evaluator_api.hpp).
using JobKindCode = plugin::JobKind;      // TRACK = 1, INIT = 2, CONFIRM = 3, SEARCH = 4
using JobStateCode = plugin::JobState;    // DONE = 1, DISCARDED = 2, CANCELLED = 3, PENDING = 4, RELEASED = 5, RUNNING = 6
using BeamStateCode = plugin::BeamState;  // FREE = 0, LOOK = 1, OVERHEAD = 2, RESERVED = 3
using TargetEvalState = eval::TargetEvalState;  // PRE, OPEN, HELD, FAILED, CENSORED, EXCLUDED
// The display form of CH07 init_phase with a value for a confirmed track (NONE); the engine's code
// (EngineReadView::init_phase: 0 ACQUIRE, 1 CONFIRMING) is mapped by the GUI observer.
enum class InitPhase : std::uint8_t { NONE = 0, ACQUIRE = 1, CONFIRMING = 2 };

std::string_view to_token(JobKindCode k) noexcept;
std::string_view to_token(JobStateCode s) noexcept;
std::string_view to_token(BeamStateCode s) noexcept;

inline constexpr Time kNoTimeUs = -1;
inline constexpr double kNaNPosition = std::numeric_limits<double>::quiet_NaN();

// A host job as JobView (CH08 8.6.4) with the real TrackId (host_jobs(), not the plug-in view).
struct JobRow {
  JobId id = 0;
  JobKindCode kind = JobKindCode::SEARCH;
  TrackId track = 0;                    // 0 for SEARCH
  JobStateCode state = JobStateCode::PENDING;
  std::uint8_t release_mode = 0;        // plugin::ReleaseMode: 0 EXPLICIT, 1 PERIODIC
  Time request_us = kNoTimeUs, release_req_us = kNoTimeUs, release_us = kNoTimeUs, deadline_us = kNoTimeUs;
  Time expiry_us = kNoTimeUs, latest_start_us = kNoTimeUs, period_us = kNoTimeUs, fixed_start_us = kNoTimeUs;
  Time start_us = kNoTimeUs, end_us = kNoTimeUs;
  std::int8_t k = 1;                    // 0: not recorded (a job that waited when a run stopped)
  std::int8_t waveform = 0;
  Time exec_us = 0;                     // 0: unknown, as when k is not recorded
  Time dwell_us = 0;                    // length of each dwell where exec_us does not give it
  bool clamped = false;
  bool k_final = false;                 // replay: k is the final count, which a later revision can have set
  double weight = 0.0;
  std::int32_t search_cell = -1;
};

// Length of each dwell of a job, from exec_us = t_sw + k t_d or, without an execution time, from dwell_us.
constexpr Time job_dwell_us(const JobRow& j, Time t_sw_us) noexcept {
  if (j.dwell_us > 0) return j.dwell_us;
  return j.k > 0 && j.exec_us > t_sw_us ? (j.exec_us - t_sw_us) / j.k : 0;
}

struct DwellAim {                       // one started dwell of the running look (running_dwells())
  Time start_us = 0;
  double r_hat_m = 0.0, b_hat_rad = 0.0, e_hat_rad = 0.0;
};

struct RunningLook {
  JobRow job;                           // the RUNNING job of host_jobs()
  Time first_dwell_us = kNoTimeUs;      // s_J + t_sw
  double threshold_lin = 0.0;           // radar.threshold_lin(job.k)
  std::vector<DwellAim> dwells;         // started dwells, start order
};

struct Occupancy {                      // EQ-08-038 cumulative values (OccupancyUs)
  Time track_us = 0, init_us = 0, confirm_us = 0, search_us = 0, sw_us = 0, stop_decision_us = 0, reserved_us = 0,
       idle_us = 0;
};

struct BeamSnapshot {
  BeamStateCode state = BeamStateCode::FREE;
  Time busy_until_us = 0;
  bool has_running = false;
  RunningLook running;                  // valid when has_running
  Time pending_overhead_us = 0;         // W
  Time next_block_start_us = kNoTimeUs;
  Occupancy occupancy;
  double u_nom = 0.0;                   // EQ-08-039, the value the plug-in sees
};

struct PendingRow {                     // PendingInfo of TrackView
  Time release_us = kNoTimeUs, deadline_us = kNoTimeUs;
  std::int8_t k = 0;
};

struct TrackRow {                       // the TrackView fields of 13.3b.4 plus init_phase
  TrackId id = 0;
  TrackStatus status = TrackStatus::INIT;
  InitPhase init_phase = InitPhase::NONE;
  Time t_created_us = 0, t_confirmed_us = kNoTimeUs;
  double p_exist = 0.0;                 // NaN if the track keeps none
  std::int32_t consecutive_misses = 0, n_looks = 0, n_hits = 0, n_opp = 0;
  Time t_last_look_us = kNoTimeUs, t_last_update_us = kNoTimeUs;
  std::array<double, 6> x_upd{};
  std::array<double, 21> p_upd{};       // upper triangle of the 6 x 6 covariance, row by row
  std::array<double, 3> mu{};           // unused entries NaN
  double nis_last = 0.0;
  std::int32_t nis_dim = 0;
  std::int8_t k_decl = 0;
  bool has_pending = false;
  PendingRow pending;
  ClassId cls{};
};

struct EndedTrackRow {                  // ended within GuiParams::track_ended_fade_us (TRACK_DELETE, COVERAGE_EXIT rows)
  TrackId id = 0;
  Time t_us = 0;
  Cell event = kEmptyCell;              // string index: TRACK_DELETE or COVERAGE_EXIT
  Cell reason = kEmptyCell;             // string index of the reason token
  // Last posterior position at or before t_us in ENU meters. A track without a posterior has NaN coordinates.
  std::array<double, 3> p_last{kNaNPosition, kNaNPosition, kNaNPosition};
};

// TargetIds number from 0 (CH10 EQ-10-006; SCN-BLAIR-T1's only target is 0), so 0 cannot mean "no target". The GUI
// marks a missing binding with -1 (the record layer's world::kNoTarget, 0xFFFFFFFF, is mapped to it).
inline constexpr std::int64_t kNoTargetId = -1;

struct EvalTrackRow {
  TrackId id = 0;
  std::int64_t target_id = kNoTargetId;  // bound target pi(c); kNoTargetId when none
  bool f1_lost = false;
  Time t_f1_us = kNoTimeUs;
  bool misassoc = false;
  bool has_target() const noexcept { return target_id >= 0; }
};

struct TruthRow {                       // last grid truth row of a live target, truth.csv layout, plus evaluation state
  std::array<Cell, 17> cells{};
  TargetEvalState state = TargetEvalState::PRE;
  Cell cause = kEmptyCell;              // string index of the cause token
  Time t_in_us = kNoTimeUs;             // coverage entry
};

struct CounterRow {
  Cell name = kEmptyCell;               // string index of the summary.csv token or the W-* class
  std::int64_t value = 0;
};
struct PluginCounterRow {
  std::int32_t plugin = 0;              // plug-in ordinal
  Cell name = kEmptyCell;               // string index of the counter name
  double sum = 0.0;
};
struct Counters {
  std::vector<CounterRow> counts;       // summary.csv count rows so far (N_TRACKS, N_LOOKS, ...)
  std::int64_t deadline_misses = 0;
  std::vector<CounterRow> warnings;     // WARN_COUNT per W-* class
  std::vector<PluginCounterRow> plugin_counters;
};

struct OccBin {                         // one occupancy bin (EQ-13-005): bin number j and eight int64 us values
  std::int64_t j = 0;
  Occupancy o;
};
std::array<Cell, 9> occ_cells(const OccBin& b) noexcept;    // the OCC ring element (13.1.4 column order)
OccBin occ_from_cells(const Cell* cells) noexcept;

struct RingIncrement {                  // rows with seq in (max(a_q, head_q - N_ring), head_q], ascending
  std::uint64_t first_seq = 0;          // seq of the first row; 0 when n_rows = 0
  std::uint32_t n_rows = 0;
  std::vector<Cell> cells;              // n_rows x kRingColumns[q]
};

struct StringEntry {
  std::uint64_t index = 0;              // 1, 2, ...
  std::uint32_t offset = 0;             // into StringIncrement::bytes
  std::uint32_t size = 0;
};
struct StringIncrement {                // entries with index > a_str, ascending, up to the 262 144 B string area
  std::vector<StringEntry> entries;
  std::string bytes;                    // UTF-8
  std::uint64_t str_head = 0;           // last index of the tap's string table
};
inline constexpr std::size_t kStringAreaBytes = 262144;      // 4096 x 64 B per slot (TV-GUI-007)
inline constexpr std::size_t kStringEntryOverheadBytes = 12;  // index uint64 + byte count uint32 (13.3b.4)

struct Snapshot {
  SnapshotHeader head;
  BeamSnapshot beam;
  std::vector<JobRow> unstarted;        // PENDING and RELEASED host jobs, JobId ascending
  std::vector<TrackRow> tracks;         // live tracks, TrackId ascending
  std::vector<EndedTrackRow> ended;
  std::vector<EvalTrackRow> eval_tracks;  // TrackId ascending
  std::vector<TruthRow> truth;          // live targets, TargetId ascending
  Counters counters;
  std::vector<OccBin> occ_open;         // open occupancy bins, lowest open bin first
  std::array<RingIncrement, kRingCount> rings;
  std::array<std::uint64_t, kRingCount> ring_head{};
  StringIncrement strings;
};

// FNV-1a 64 over the header (checksum field and run_static pointer excluded) and then every table in the order of
// 13.3b.4; each scalar widened to 64 bits little-endian, doubles by their bits, vectors as count then elements
// (13.3b.4 checksum row).
std::uint64_t snapshot_checksum(const Snapshot& s) noexcept;

// Reserves the fixed part of a slot for the ring sizes of p (13.3b.5, 13.3b.8).
void reserve_slot(Snapshot& s, const GuiParams& p);

// Structural rules of a valid snapshot (ordering, increment shape, header consistency). Returns an empty string or the
// first broken rule; for tests and for the fake run source.
std::string check_snapshot(const Snapshot& s);

// TV-GUI-007 sizing (13.3b.8). Element sizes of the state tables are given as arguments so that the spec estimates
// (header 256, track 400, truth 160, job 128) and the real sizeof values can both be evaluated.
struct SlotBudget {
  std::uint64_t ring_bytes = 0;     // sum over rings of N_ring x columns x 8
  std::uint64_t string_bytes = 0;   // kStringAreaBytes
  std::uint64_t static_bytes = 0;   // header + tracks + truth + jobs
  std::uint64_t slot_bytes = 0;     // static + rings + strings
};
SlotBudget slot_budget(const GuiParams& p, std::uint64_t n_tracks, std::uint64_t n_truth, std::uint64_t n_jobs,
                       std::uint64_t header_b, std::uint64_t track_b, std::uint64_t truth_b, std::uint64_t job_b);

}  // namespace sim::gui
