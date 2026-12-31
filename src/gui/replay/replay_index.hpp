// SPDX-License-Identifier: MIT
// The replay index of CH13 13.2.15: the run folder's CSV logs in the record-store type of the live view (uncapped),
// the time index, RunStatic from build_run_static, and the view-model state tables at a replay time t by the nine-row
// source table of 13.2.15:
//
//   live tracks         tracks.csv rows with t_create_us <= t < t_end_us
//   status              CONFIRMED iff t_confirm_us <= t; init_phase (live-only in 13.2.15) is ACQUIRE until the
//                       track's first looks.csv row with posterior columns at or before t, then CONFIRMING
//   posterior x, P      the track's last DONE row with filled posterior columns and end_us <= t (x_*, v_*, cov_*;
//                       reference time t_post_us); none: NaN (the track is not drawn)
//   p_exist, misses, Pd the track's last DONE row with end_us <= t
//   pending jobs        looks.csv rows with t_req_us <= t and start_us > t (started) or t_term_us > t (not started);
//                       release mode, clamp, releases, deadline and dwell length from events through t (L3); in a
//                       stopped run also the jobs without a looks.csv row, from their events alone (L3)
//   beam                the row with start_us <= t < end_us; STOP_* and BLOCK_* events
//   live targets        targets.csv rows with t_spawn_us <= t < t_end_us
//   truth               the target's last truth.csv grid sample <= t
//   wedges              dwells.csv (L3) dwells started at or before t, else the looks.csv aim columns
//
// Besides the table: the evaluation binding of a live track from its last DONE row (13.2.8); its F1 state as the live
// evaluator gives it (eval::TrackEval): lost once the eval_events.csv EVAL_FAIL row with cause F1 of the target the
// track is primary of has been processed (t_us <= t), at that row's event time t_evt_us, and an ended track keeps the
// state it had at its end; the last posterior position of an ended track from the later of its looks.csv posterior
// rows and its updates.csv rows (L3), as the live tap takes it, for every TrackId the logs hold whether or not
// tracks.csv has its row (a stopped run writes a header only, CH12 12.1.2); the look a run left running at its end or
// stop (L3 LOOK_START without a looks.csv row) in the beam and the OCC bins, with the same event history as pending
// jobs (CH12 12.3.2); a look that finished at the stop without a looks.csv row in the beam up to its LOOK_END row (L3),
// with the looks.csv cells that its events and dwells give (RecordStores::ended_look); the jobs that waited when a run
// stopped, which have no looks.csv row, from JOB_REQUEST to the start of the look, a cancellation, a discard or the
// stop, with the dwell count of their JOB_RELEASE or LOOK_START row and without a count where the events give none;
// the final tracks.csv record of every track (track_finals); the plug-in counters of the PLUGIN_COUNT rows and, from
// the run end on, the WARN_COUNT totals of summary.csv. The equality conditions of the table's last column are
// reported by conditions_at (TST-GUI-013 counts the fields that are excluded by them).
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <unordered_map>
#include <vector>

#include <pharos/types.hpp>

#include "core/serial/json.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/model/view_model.hpp"
#include "gui/replay/csv_load.hpp"
#include "gui/replay/open_checks.hpp"

namespace sim::gui::replay {

// State tables at one replay time, owned by the caller and reused frame to frame.
struct ReplayTables {
  Time t_us = -1;
  std::vector<TrackRow> tracks;           // TrackId ascending
  std::vector<EndedTrackRow> ended;
  std::vector<EvalTrackRow> eval_tracks;  // TrackId ascending
  std::vector<EvalTrackRow> ended_eval;   // the tracks of `ended` as evaluated at their end, TrackId ascending
  std::vector<TruthRow> truth;            // TargetId ascending
  std::vector<JobRow> unstarted;          // JobId ascending
  BeamSnapshot beam;
  Counters counters;
  std::vector<Wedge> wedges;              // dwell start order
};

// The "must be equal" column of the 13.2.15 table at one time t.
struct ReplayConditions {
  std::vector<TrackId> posterior_unequal;  // live tracks whose posterior may differ from live: no row with posterior
                                           // columns (ACQUIRE), an opportunistic update after the last own look, or no
                                           // way to rule one out (L2 with opportunistic updates possible)
  std::vector<JobId> job_unequal;          // pending jobs with a JOB_UPDATE after t, every pending job at L2, or a
                                           // job of a stopped run whose dwell count no event gives
  bool wedges_equal = false;               // L3: the dwell set comes from dwells.csv
  bool truth_equal = false;                // truth.csv present: every grid sample (CH12 12.6.3)
};

// The RunStatic of a checked run folder (13.2.15: the replay overload of sim_app's build_run_static on the folder's
// config.resolved.toml and scenario.resolved.toml). The program on the engine passes sim_app's function, the one the
// live run's on_run_start value comes from (app/run_static.hpp); nullopt and *error refuse the index. It runs on the
// index worker thread. Without one (builds without the engine: unit tests, the demo program) the configuration-only
// form of run_static_build.hpp is used, which leaves the values the world models compute empty.
using RunStaticBuilder = std::function<std::optional<RunStatic>(const RunFolder& folder, std::string* error)>;

class ReplayIndex {
 public:
  // Builds the index from a checked folder. False (and error()) when a file does not parse or the build was
  // cancelled. bytes_done counts parsed CSV bytes (progress of RunFolder::csv_bytes()).
  bool build(RunFolder folder, const std::atomic<bool>* cancel = nullptr,
             std::atomic<std::uint64_t>* bytes_done = nullptr, const RunStaticBuilder& run_static = {});
  const std::string& error() const noexcept { return error_; }
  // True when this version refuses a saved setting. A new run needs another value for it.
  bool setting_refused() const noexcept { return setting_refused_; }

  const RunStatic& run_static() const noexcept { return rs_; }
  const RecordStores& stores() const noexcept { return stores_; }
  const serial::Value& manifest() const noexcept { return folder_.manifest; }
  const std::optional<StopInfo>& stop() const noexcept { return stop_; }
  Time t_end() const noexcept { return final_time_; }
  log::LogLevel level() const noexcept { return folder_.level; }
  // The checked folder. After build() the CSV texts are released (csv[f] is an empty string); has_value() still tells
  // which logs the folder holds.
  const RunFolder& folder() const noexcept { return folder_; }

  // Time index. next_record_time: the smallest record time > t (T_end when none). The event jumps use events.csv.
  Time next_record_time(Time t) const noexcept;
  std::optional<Time> next_event_time(Time t) const noexcept;
  std::optional<Time> prev_event_time(Time t) const noexcept;
  std::optional<Time> event_row_time(std::size_t event_store_row) const noexcept;
  // Rows are ordered by (time, original CSV ordinal). A time-only position is just before
  // the first event at that time. An identified event has a distinct predecessor/successor.
  using EventFilter = std::function<bool(std::size_t)>;
  std::optional<std::size_t> adjacent_event(Time time, std::optional<std::size_t> cursor, bool forward,
                                            const EventFilter& eligible) const;
  std::optional<Time> track_start(TrackId id) const noexcept;
  std::optional<Time> target_spawn(std::int64_t target_id) const noexcept;
  std::optional<std::size_t> creation_event(TrackId id) const noexcept;
  std::optional<std::size_t> appearance_event(std::int64_t id) const noexcept;
  // The second target of a configuration warning, if its recorded finding identifies the pair.
  std::optional<std::int64_t> separation_partner(std::size_t event_row) const noexcept;
  // The final tracks.csv record of every track, TrackId ascending (ViewModel::track_finals).
  const std::vector<TrackFinal>& track_finals() const noexcept { return finals_; }
  // False for a run stopped below L3: the folder does not hold the jobs that waited at the stop.
  bool waiting_recorded() const noexcept { return !stop_ || folder_.level == log::LogLevel::L3; }

  // State tables at t (13.2.15 rules). n_wedges: GuiParams::ppi_wedge_count; fade_us: GuiParams::track_ended_fade_us.
  void tables_at(Time t, std::int64_t n_wedges, std::int64_t fade_us, ReplayTables& out) const;
  ReplayConditions conditions_at(Time t) const;

 private:
  struct Look {                      // one looks.csv row (LOOK store row `row`)
    std::size_t row = 0;
    JobId job = 0;
    JobKindCode kind = JobKindCode::SEARCH;
    TrackId track = 0;
    JobStateCode state = JobStateCode::DONE;
    bool scenario_end = false;       // end_cause = SCENARIO_END (left at the run end)
    Time t_req = 0, release_req = 0, release = 0, deadline = 0, start = kNoTimeUs, end = kNoTimeUs, t_term = 0;
    std::int32_t k = 1;
    Time dwell = 0;                  // dwell_us, the length of each dwell
    bool posterior = false;          // posterior columns filled
  };
  struct UpdatePosition {                 // one updates.csv row: LOOK_END time and posterior position
    Time t = 0;
    std::array<double, 3> p{};
  };
  struct TrackInfo {                      // one tracks.csv row
    TrackId id = 0;
    Time t_create = 0, t_confirm = kNoTimeUs, t_end = 0, t_mis = kNoTimeUs;
    std::string cls;
    std::vector<Time> opportunistic;      // TRACK_UPDATE times with i1 = 1 (L3)
  };
  struct TrackLog {                       // what looks.csv, updates.csv and eval_events.csv hold for one TrackId
    std::vector<std::size_t> done;        // own DONE rows (looks_ indices), end order
    std::vector<std::size_t> posterior;   // the subset with posterior columns
    std::vector<UpdatePosition> updates;  // updates.csv rows (L3), row order
    Time f1_t_us = kNoTimeUs;             // EVAL_FAIL with cause F1 naming the track (its target's primary): t_us,
    Time f1_t_evt_us = kNoTimeUs;         // the processing time, and t_evt_us, the event time
  };
  struct RunningAtEnd {                   // a look running at the run end or stop: an L3 LOOK_START row of a job
    JobId job = 0;                        // without a looks.csv row (CH13 13.2.9, 13.2.15)
    Cell tag = kEmptyCell;                // the task kind token of the row
    JobKindCode kind = JobKindCode::SEARCH;
    TrackId track = 0;
    Time start = 0, first_dwell = 0;      // t_us and i2 (first dwell start) of the row
    std::int32_t k = 1;                   // i1
    Time dwell = 0;                       // f1, the length of each dwell
    Time end = kNoTimeUs;                 // t_us of the job's LOOK_END row, none for a look that did not finish
  };
  struct OpenJob {                        // a job of a stopped run without a looks.csv row: an L3 JOB_REQUEST row
    JobId job = 0;
    JobKindCode kind = JobKindCode::SEARCH;
    TrackId track = 0;
    Time t_req = 0, end = 0;              // it waited in [t_req, end)
  };
  struct TargetInfo {
    std::int64_t id = 0;
    Time t_spawn = 0, t_end = 0;
    bool to_scenario_end = false;         // end_reason = SCENARIO_END
    std::vector<std::size_t> truth_rows;  // truth_ rows, time order
    Time t_in = kNoTimeUs, t_evt = kNoTimeUs;
    TargetEvalState final_state = TargetEvalState::CENSORED;
    Cell cause = kEmptyCell;
  };
  struct Interval {
    Time a = 0, b = 0;                    // [a, b)
    std::size_t item = 0;
  };
  // Intervals bucketed by time, for the stabbing queries of every frame.
  class Buckets {
   public:
    void build(const std::vector<Interval>& iv, Time t_end);
    template <class F>
    void stab(Time t, const std::vector<Interval>& iv, F&& f) const;

   private:
    Time width_ = 1;
    std::vector<std::vector<std::uint32_t>> b_;
  };

  bool fail(std::string what);
  bool load_files(const std::atomic<bool>* cancel, std::atomic<std::uint64_t>* bytes_done);
  void index_looks();
  void index_tracks_targets();
  void index_updates();
  void index_summary();
  bool index_events();
  void index_eval_events();
  void index_dwells();
  void index_running_at_end();
  void index_occupancy();
  void index_times();
  Time pending_end(const Look& l) const noexcept;
  bool alive_target(const TargetInfo& g, Time t) const noexcept;
  std::size_t last_end_at_or_before(const std::vector<std::size_t>& rows, Time t) const noexcept;
  TrackRow track_row_at(const TrackInfo& k, Time t) const;
  Time look_time(std::int32_t k, Time dwell) const noexcept;   // k dwells and the beam switch
  JobRow job_row(const Look& l) const;
  JobRow job_row(const OpenJob& o) const;
  void apply_job_times(JobRow& job, Time t) const;
  const TargetInfo* target_of(std::int64_t id) const noexcept;
  const TrackInfo* track_info(TrackId id) const noexcept;   // its tracks.csv row, or nullptr
  const TrackLog& log_of(TrackId id) const noexcept;
  // The evaluation row of a track at t (13.2.8): the binding of its last DONE row with end_us <= t, the F1 state of
  // its TrackLog at t, and the misassociation from its tracks.csv t_mis_us.
  EvalTrackRow eval_row_at(TrackId id, Time t) const;
  // The last posterior position of a track at or before t: its last looks.csv row with posterior columns and
  // end_us <= t, or a later updates.csv row with t_us <= t (a looks.csv row wins at the same microsecond, it arrives
  // after the update rows of its look); NaN when there is none.
  std::array<double, 3> last_position(const TrackLog& g, Time t) const;

  RunFolder folder_;
  std::string error_;
  bool setting_refused_ = false;
  RunStatic rs_;
  RecordStores stores_;
  StringInterner strings_;
  CsvTable truth_, tracks_tab_, targets_tab_, summary_tab_;
  std::vector<std::pair<TrackId, UpdatePosition>> update_rows_;  // updates.csv while loading, file order
  std::optional<StopInfo> stop_;
  bool opportunistic_off_ = false;        // tracker.assoc.opportunistic = OFF or OWN-ECHO
  std::vector<TrackFinal> finals_;        // tracks.csv final records, TrackId ascending

  std::vector<Look> looks_;
  std::unordered_map<JobId, std::size_t> look_of_job_;
  std::vector<TrackInfo> tracks_;         // TrackId ascending
  std::unordered_map<TrackId, TrackLog> logs_;
  std::optional<RunningAtEnd> running_at_end_;
  std::vector<OpenJob> open_jobs_;        // row order of the requests
  std::vector<TargetInfo> targets_;       // TargetId ascending
  std::vector<Interval> pending_iv_, running_iv_, stop_iv_, block_iv_;
  Buckets pending_b_, running_b_;
  struct EndedEvent {
    Time t = 0;
    TrackId id = 0;
    Cell event = kEmptyCell, reason = kEmptyCell;
  };
  std::vector<EndedEvent> ended_;         // TRACK_DELETE, COVERAGE_EXIT rows, time order
  std::unordered_map<JobId, std::vector<Time>> job_updates_;  // JOB_UPDATE times (L3)
  std::unordered_map<JobId, std::uint8_t> request_mode_;      // JOB_REQUEST reason (L3): plugin::ReleaseMode value
  struct ReleaseFrom {  // JOB_REQUEST, JOB_UPDATE or the RELOOK_ADVANCE of v1.0.x, effective from t
    Time t = 0;
    Time requested = kNoTimeUs, release = kNoTimeUs, deadline = kNoTimeUs;
    Time dwell = 0;                                             // f1, the length of each dwell
    std::int8_t k = 0;  // the number of dwells, from a later JOB_RELEASE or LOOK_START; 0: no event gives it
  };
  std::unordered_map<JobId, std::vector<ReleaseFrom>> job_times_;   // row order
  std::vector<Time> deadline_miss_times_;
  struct WarnEvent {
    Time t = 0;
    Cell code = kEmptyCell;
  };
  std::vector<WarnEvent> warnings_;
  std::vector<CounterRow> final_warnings_;  // summary.csv WARN_COUNT rows with a count above 0, row order
  bool has_final_warnings_ = false;         // summary.csv has the WARN_COUNT rows
  Time final_time_ = 0;                     // T_end, or run.stop t_us of a stopped run
  struct PluginCount {                      // a PLUGIN_COUNT row: plug-in index i1, counter name tag, total f1
    Time t = 0;
    PluginCounterRow row;
  };
  std::vector<PluginCount> plugin_counts_;
  std::vector<std::size_t> dwells_by_start_;  // DWELL store rows, start order
  std::vector<Time> dwell_start_;             // their start times
  std::vector<Time> event_times_;             // EVENT store row times
  std::vector<std::pair<Time, std::size_t>> ordered_events_;
  std::unordered_map<TrackId, std::size_t> creation_events_;
  std::unordered_map<std::int64_t, std::size_t> appearance_events_;
  std::unordered_map<std::size_t, std::int64_t> separation_partners_;
  std::vector<Time> record_times_;            // sorted, unique
};

}  // namespace sim::gui::replay
