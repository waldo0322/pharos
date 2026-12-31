// SPDX-License-Identifier: MIT
// The input side of the running RT metrics of the RESOURCES screen (CH13 13.2.9): the records of the record stores
// turned into the rt_metrics argument records by the mapping table of CH11 11.8 (inputs from the logs), the
// request handed to the metrics worker, and the calculation the worker runs (rt_metrics of sim_eval, once for all
// tracks and once per track class, 13.2.9).
//
// Division of work (13.2.9: the worker reads inputs that do not change during the calculation, "copies or prefixes of
// append-only arrays"):
//   render thread  RtRecordLog::ingest() decodes each new LOOK and EVENT store row once into append-only logs;
//                  make_request() takes prefixes of the logs (shared, immutable chunks) and copies the small tables
//   worker         compute(): orders the records into the rt_metrics argument orders, joins JOB_REQUEST rows, builds
//                  the TrackSpans, and calls rt_metrics
// No CH11 formula is written here (REQ-GUI-001): every value comes out of eval::rt_metrics.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>
#include <pharos/types.hpp>

#include "core/services.hpp"
#include "eval/rt_metrics.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/snapshot.hpp"

namespace sim::gui::resources {

// An append-only array whose prefixes can be read by another thread while it grows: elements live in fixed chunks
// that are never moved, and a Prefix shares the chunks it covers.
template <class T>
class AppendLog {
 public:
  static constexpr std::size_t kChunk = 4096;

  class Prefix {
   public:
    std::size_t size() const noexcept { return n_; }
    const T& operator[](std::size_t i) const noexcept { return chunks_[i / kChunk][i % kChunk]; }

   private:
    friend class AppendLog;
    std::vector<std::shared_ptr<const T[]>> chunks_;
    std::size_t n_ = 0;
  };

  void push_back(const T& v) {
    if (n_ == chunks_.size() * kChunk) chunks_.push_back(std::make_shared<T[]>(kChunk));
    chunks_.back()[n_ % kChunk] = v;
    ++n_;
  }
  std::size_t size() const noexcept { return n_; }
  const T& operator[](std::size_t i) const noexcept { return chunks_[i / kChunk][i % kChunk]; }
  void clear() {   // prefixes taken before keep their chunks
    chunks_.clear();
    n_ = 0;
  }
  Prefix prefix() const {
    Prefix p;
    p.chunks_.assign(chunks_.begin(), chunks_.end());
    p.n_ = n_;
    return p;
  }

 private:
  std::vector<std::shared_ptr<T[]>> chunks_;
  std::size_t n_ = 0;
};

// One looks.csv row as the rt_metrics job record (CH11 11.8 mapping rows 1 - 4). deadline_req_us and mode are the
// row's deadline and PERIODIC until compute() joins the job's JOB_REQUEST row.
struct LookJob {
  core::JobRecordView job;
  Time t_row_us;  // t_term_us: when the row was made
};
struct JobRequestRow {   // events.csv JOB_REQUEST (L3): i2 = deadline at the request, reason = release mode
  JobId job;
  Time deadline_req_us;
  plugin::ReleaseMode mode;
  Time t_us;
};
struct StopRow {         // STOP_START: kind = reason, start = t_us, end = i1
  eval::StopSpan span;
};
struct BlockRow {        // BLOCK_START: block = i1, start = t_us, end = i2
  eval::BlockSpan span;
};
struct ClampRow {        // CLAMP_MIN_REVISIT: job_id, i1 = requested release, i2 = clamped release
  eval::ClampRec clamp;
  Time t_us;
};
enum class TrackEventKind : std::uint8_t { CONFIRM, END, UPDATE, DEFER, ADMIT, REJECT };
struct TrackEventRow {
  TrackEventKind kind;
  TrackId track;
  Time t_us;
  Time post_us;          // UPDATE: i2
  bool reject;           // END: TRACK_DELETE with reason REJECT
};

// Render side: the decoded records of one run. ingest() reads only rows newer than the last decoded one per ring, so
// its cost follows the number of new rows.
class RtRecordLog {
 public:
  void reset();
  // Decodes the LOOK and EVENT store rows that arrived since the last call and, once, RecordStores::ended_look. A row
  // with a string cell whose index has not arrived yet (13.3b.6) stops its ring until a later call. Returns true when
  // a record was added.
  bool ingest(const RecordStores& stores);
  // The track class of every track seen in a state table (13.3b.4 TrackRow::cls). Tracks never seen have no class.
  // Final track records can also supply the class through set_class().
  void observe_classes(std::span<const TrackRow> tracks);
  void set_class(TrackId track, std::string_view cls);

  std::uint64_t version() const noexcept { return version_; }  // increases with every added record or class
  const AppendLog<LookJob>& looks() const noexcept { return looks_; }
  const AppendLog<JobRequestRow>& requests() const noexcept { return requests_; }
  const AppendLog<StopRow>& stops() const noexcept { return stops_; }
  const AppendLog<BlockRow>& blocks() const noexcept { return blocks_; }
  const AppendLog<ClampRow>& clamps() const noexcept { return clamps_; }
  const AppendLog<TrackEventRow>& track_events() const noexcept { return track_events_; }
  const std::map<TrackId, std::string>& classes() const noexcept { return class_of_; }

 private:
  enum class Tok : std::int8_t;
  // The token of a string cell: -2 not arrived, -1 none of the tokens below, else a Tok.
  int token(Cell c, const StringTable& strings);
  bool ingest_look(const Cell* r, const StringTable& strings);
  bool ingest_event(const Cell* r, const StringTable& strings);

  AppendLog<LookJob> looks_;
  AppendLog<JobRequestRow> requests_;
  AppendLog<StopRow> stops_;
  AppendLog<BlockRow> blocks_;
  AppendLog<ClampRow> clamps_;
  AppendLog<TrackEventRow> track_events_;
  std::map<TrackId, std::string> class_of_;
  std::vector<std::int8_t> tok_cache_;   // by string index
  std::uint64_t look_seq_ = 0;           // last decoded sequence number per ring
  std::uint64_t event_seq_ = 0;
  bool ended_look_read_ = false;
  std::uint64_t version_ = 0;
};

// The run constants rt_metrics needs (RtParams of CH11 11.8) from RunStatic.
struct RtConstants {
  Time t_sw_us = 0;
  double rho_s = 0.0;
  std::vector<double> quantiles;   // evaluation.rt.quantiles
};
RtConstants rt_constants(const RunStatic& rs);

// One calculation handed to the worker; it owns or shares everything it reads.
struct RtRequest {
  std::uint64_t run_key = 0;
  Time t_cut = 0;
  bool final = false;          // the run-end calculation after the FINALIZING snapshot (13.2.9)
  RtConstants constants;
  AppendLog<LookJob>::Prefix looks;
  AppendLog<JobRequestRow>::Prefix requests;
  AppendLog<StopRow>::Prefix stops;
  AppendLog<BlockRow>::Prefix blocks;
  AppendLog<ClampRow>::Prefix clamps;
  AppendLog<TrackEventRow>::Prefix track_events;
  // Released and pending jobs without a looks.csv row yet (13.2.9: such jobs come from the snapshot unstarted[]), as
  // job records left at the end of [0, t_cut).
  std::vector<core::JobRecordView> unstarted;
  // The look on the beam when the run is over, which never gets a row. Its elapsed part counts in the shares of beam
  // time, as in the occupancy bins. It is no finished look.
  std::optional<core::JobRecordView> running;
  bool waiting_recorded = true;                                 // ViewModel::waiting_recorded
  std::vector<std::pair<TrackId, std::uint32_t>> track_class;   // TrackId ascending -> index into classes
  std::vector<std::string> classes;                             // class names, ASCII order
};

// The request at display time t_cut: prefixes of the logs, the unstarted jobs of the view model, the class map.
RtRequest make_request(const RtRecordLog& log, const RunStatic& rs, std::span<const JobRow> unstarted, Time t_cut,
                       bool final, std::uint64_t run_key);
// The unstarted job at t_cut (PENDING or RELEASED) with its own dwell length and k = 0 for a dwell count that is not
// recorded. The current deadline is a fallback until assemble joins the original deadline and release mode from
// JOB_REQUEST, as it does for completed jobs.
// RtRequest::unstarted holds only PENDING and RELEASED jobs, so the running job is not among them.
core::JobRecordView unstarted_job_record(const JobRow& j, Time t_sw_us, Time t_cut);
// The running job in the form of a finished look, whose span rt_metrics cuts at t_cut (RtRequest::running).
core::JobRecordView running_job_record(const JobRow& j, Time t_sw_us, Time t_cut);

// The rt_metrics arguments in their CH11 11.8 orders, built from a request (records made after t_cut left out).
struct RtInputs {
  std::vector<core::JobRecordView> jobs;   // JobId ascending
  std::vector<eval::StopSpan> stops;       // start ascending
  std::vector<eval::BlockSpan> blocks;     // start ascending
  std::vector<eval::ClampRec> clamps;      // record order
  std::vector<eval::TrackSpan> tracks;     // TrackId ascending; post_us points into posts
  std::vector<std::vector<Time>> posts;
  std::size_t n_requests_joined = 0;       // jobs whose JOB_REQUEST row was found
};
RtInputs assemble(const RtRequest& req);

struct ClassValues {
  std::string cls;
  std::size_t n_tracks = 0;   // confirmed tracks of the class
  eval::RtValues rt;          // rt_metrics over the class's TRACK jobs and tracks (metrics 76 - 79 are read)
};

struct RtResult {
  std::uint64_t run_key = 0;
  Time t_cut = 0;
  bool final = false;
  bool failed = false;                 // the calculation threw (the screen keeps the previous values)
  std::vector<double> quantiles;
  eval::RtValues all;
  Time unom_until = 0;                 // end of the steps of the requested utilization: t_cut, or the request of the
                                       // first waiting tracking job whose dwell count the recording does not hold, or
                                       // the first time at which a job that is not recorded can have been requested
  std::vector<ClassValues> classes;    // ASCII order of the class name
  std::size_t n_jobs = 0;              // job records in the call
  std::size_t n_tracks = 0;            // confirmed tracks
  std::size_t n_unclassified = 0;      // confirmed tracks without a known class (in the all-classes values only)
};

// The worker's calculation: assemble(), then rt_metrics for all tracks and once per class. The requested utilization
// (metrics 42 and 43) is undefined when a waiting tracking job or its dwell count is not recorded.
RtResult compute(const RtRequest& req);

}  // namespace sim::gui::resources
