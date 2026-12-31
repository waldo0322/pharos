// SPDX-License-Identifier: MIT
// What the beam timeline reads from the record stores (CH13 13.2.7 data column), indexed once when rows arrive
// and not every frame (gui_shell advice): the LOOK rows (executed, discarded and cancelled jobs, with the 15 read-out
// cells of 13.2.7) and the finished look that a stopped recording has no row of (RecordStores::ended_look), the stops
// and reserved blocks of the EVENT rows (STOP_START / STOP_END, BLOCK_START / BLOCK_END pairs) and the decision
// reports. Rows the store has dropped by its cap (13.3b.6) are dropped here too. Live and replay fill the same store
// type, so the index serves both; it starts over when the stores belong to a new run.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <pharos/types.hpp>

#include "gui/display/ring_columns.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/panels/gantt/gantt_math.hpp"

namespace sim::gui::gantt {

// The looks.csv columns of the hover read-out (13.2.7), in the order the section lists them.
inline constexpr std::size_t kReadoutCount = 15;
inline constexpr std::array<int, kReadoutCount> kReadoutColumns{
    display::column_index(Ring::LOOK, "job_id"),      display::column_index(Ring::LOOK, "task_kind"),
    display::column_index(Ring::LOOK, "track_id"),    display::column_index(Ring::LOOK, "release_req_us"),
    display::column_index(Ring::LOOK, "release_us"),  display::column_index(Ring::LOOK, "deadline_us"),
    display::column_index(Ring::LOOK, "start_us"),    display::column_index(Ring::LOOK, "end_us"),
    display::column_index(Ring::LOOK, "lateness_us"), display::column_index(Ring::LOOK, "k"),
    display::column_index(Ring::LOOK, "dwell_us"),    display::column_index(Ring::LOOK, "wf0"),
    display::column_index(Ring::LOOK, "clamped"),     display::column_index(Ring::LOOK, "job_state"),
    display::column_index(Ring::LOOK, "end_cause")};

constexpr bool readout_columns_found() noexcept {
  for (const int c : kReadoutColumns) {
    if (c < 0) return false;
  }
  return true;
}
static_assert(readout_columns_found(), "a 13.2.7 read-out column is missing from the looks.csv table");

// One looks.csv row.
struct LookRec {
  std::uint64_t seq = 0;            // ring sequence number
  JobId job = 0;
  JobKindCode kind = JobKindCode::SEARCH;
  TrackId track = 0;                // 0: search job
  JobStateCode state = JobStateCode::DONE;
  Time t_req = kNoTimeUs;           // when the job was requested
  Time release_req = kNoTimeUs;     // r^req_J
  Time release = kNoTimeUs;         // r_J
  Time deadline = kNoTimeUs;        // d_J
  Time start = kNoTimeUs;           // s_J (empty unless DONE)
  Time end = kNoTimeUs;             // f_J
  Time t_term = kNoTimeUs;
  Time lateness = 0;                // L_J = f_J - d_J
  bool has_lateness = false;
  bool clamped = false;
  Cell end_cause = kEmptyCell;      // string index
  std::array<Cell, kReadoutCount> readout{};

  bool executed() const noexcept { return state == JobStateCode::DONE && start != kNoTimeUs && end > start; }
  bool late() const noexcept { return executed() && has_lateness && lateness > 0; }
  bool dropped() const noexcept { return state == JobStateCode::DISCARDED || state == JobStateCode::CANCELLED; }
};

inline const char* dropped_job_key(const LookRec& look) noexcept {
  return look.state == JobStateCode::CANCELLED ? "panel.gantt.canceled_job" : "panel.gantt.discarded_job";
}

// A stop (OVERHEAD, kind STOP_DECISION) or a reserved block (RESERVED) from the EVENT rows.
struct SpanRec {
  std::uint64_t seq = 0;                    // sequence number of the start row
  Time s = 0;
  Time e = kNoTimeUs;                       // start row: i1 (stop end) or i2 (block end); the end row's time once seen
  TimelineMark kind = TimelineMark::STOP_DECISION;
  std::int64_t block = 0;                   // block number (BLOCK_*), 0 for stops
  bool closed = false;                      // the end row has arrived
  std::array<Cell, 17> row{};               // the start row (hover read-out)
};

struct PointRec {                           // DECISION_REPORT
  std::uint64_t seq = 0;
  Time t = 0;
  std::array<Cell, 17> row{};
};

// Index entry: a time and the position of its record.
struct TimeRef {
  Time t = 0;
  std::uint32_t i = 0;
};

class TimelineIndex {
 public:
  // Brings the index up to the rows the stores hold now. run is any pointer that changes with the run (the RunStatic
  // copy); a different run or the rows of another run in the same stores start it over.
  // Rows whose string cells have not arrived yet are taken in a later call. Returns true when it started over.
  bool update(const RecordStores& st, const void* run);
  void clear();

  const std::vector<LookRec>& looks() const noexcept { return looks_; }
  const std::vector<SpanRec>& stops() const noexcept { return stops_; }
  const std::vector<SpanRec>& blocks() const noexcept { return blocks_; }
  const std::vector<PointRec>& decisions() const noexcept { return decisions_; }

  // Indices (into looks()) of executed looks that overlap [from, to).
  void executed_overlapping(Time from, Time to, std::vector<std::uint32_t>& out) const;
  // Looks whose [release, deadline] meets [from, to) (release-deadline bars and clamp markers).
  void released_overlapping(Time from, Time to, std::vector<std::uint32_t>& out) const;
  // Discarded and cancelled jobs with t_term in [from, to).
  void dropped_in(Time from, Time to, std::vector<std::uint32_t>& out) const;
  // Stops / blocks that overlap [from, to); an open span (no end time yet) reaches open_end.
  void stops_overlapping(Time from, Time to, Time open_end, std::vector<std::uint32_t>& out) const;
  void blocks_overlapping(Time from, Time to, Time open_end, std::vector<std::uint32_t>& out) const;
  // Decision reports with t in [from, to).
  void decisions_in(Time from, Time to, std::vector<std::uint32_t>& out) const;

  std::size_t live_looks() const noexcept { return looks_.size() - look_head_; }
  // End of the last executed look, kNoTimeUs without one. The beam runs one look at a time.
  Time last_look_end() const noexcept { return by_start_.empty() ? kNoTimeUs : looks_[by_start_.back().i].end; }

 private:
  bool add_look(const Cell* row, std::uint64_t seq, const StringTable& strings);
  bool add_event(const Cell* row, std::uint64_t seq, const StringTable& strings);
  void trim_looks(std::uint64_t first_live);
  void trim_events(std::uint64_t first_live);
  void rebuild_look_refs();

  const void* run_ = nullptr;
  std::uint64_t look_generation_ = 0;   // of the two stores
  std::uint64_t event_generation_ = 0;
  std::uint64_t look_seq_ = 0;       // last LOOK row indexed
  std::uint64_t event_seq_ = 0;      // last EVENT row looked at
  bool ended_look_read_ = false;     // RecordStores::ended_look is in looks_

  std::vector<LookRec> looks_;       // ring order; [look_head_, size) are live
  std::size_t look_head_ = 0;
  std::vector<TimeRef> by_start_;    // executed looks by start
  std::vector<TimeRef> by_release_;  // every look with a release time, by release
  std::vector<TimeRef> by_term_;     // discarded and cancelled jobs by t_term
  Time max_exec_us_ = 0;             // longest executed look (query margin)
  Time max_window_us_ = 0;           // longest deadline - release

  std::vector<SpanRec> stops_;       // start order; [stop_head_, size) are live
  std::vector<SpanRec> blocks_;
  std::vector<PointRec> decisions_;
  std::size_t stop_head_ = 0;
  std::size_t block_head_ = 0;
  std::size_t decision_head_ = 0;
  Time max_stop_us_ = 0;
  Time max_block_us_ = 0;
};

}  // namespace sim::gui::gantt
