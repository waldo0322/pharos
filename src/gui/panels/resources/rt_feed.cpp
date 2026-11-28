// SPDX-License-Identifier: MIT
#include "gui/panels/resources/rt_feed.hpp"

#include <algorithm>
#include <cstring>
#include <optional>
#include <unordered_map>
#include <utility>

#include "core/records/codes.hpp"
#include "gui/display/ring_columns.hpp"

namespace sim::gui::resources {

namespace {

namespace rec = core::records;
using display::column_index;
using plugin::JobKind;
using plugin::JobState;

// looks.csv columns (CH12 12.5.2) of the CH11 11.8 mapping table.
constexpr int kLJob = column_index(Ring::LOOK, "job_id");
constexpr int kLKind = column_index(Ring::LOOK, "task_kind");
constexpr int kLTrack = column_index(Ring::LOOK, "track_id");
constexpr int kLState = column_index(Ring::LOOK, "job_state");
constexpr int kLCause = column_index(Ring::LOOK, "end_cause");
constexpr int kLReq = column_index(Ring::LOOK, "t_req_us");
constexpr int kLRelReq = column_index(Ring::LOOK, "release_req_us");
constexpr int kLRel = column_index(Ring::LOOK, "release_us");
constexpr int kLDeadline = column_index(Ring::LOOK, "deadline_us");
constexpr int kLStart = column_index(Ring::LOOK, "start_us");
constexpr int kLEnd = column_index(Ring::LOOK, "end_us");
constexpr int kLTerm = column_index(Ring::LOOK, "t_term_us");
constexpr int kLK = column_index(Ring::LOOK, "k");
constexpr int kLClamped = column_index(Ring::LOOK, "clamped");
constexpr int kLWf0 = column_index(Ring::LOOK, "wf0");
static_assert(kLJob >= 0 && kLKind >= 0 && kLTrack >= 0 && kLState >= 0 && kLCause >= 0 && kLReq >= 0 &&
              kLRelReq >= 0 && kLRel >= 0 && kLDeadline >= 0 && kLStart >= 0 && kLEnd >= 0 && kLTerm >= 0 &&
              kLK >= 0 && kLClamped >= 0 && kLWf0 >= 0 && column_index(Ring::LOOK, "wf5") == kLWf0 + 5);

// events.csv columns (CH12 12.3.3).
constexpr int kETime = column_index(Ring::EVENT, "t_us");
constexpr int kEEvent = column_index(Ring::EVENT, "event");
constexpr int kETrack = column_index(Ring::EVENT, "track_id");
constexpr int kEJob = column_index(Ring::EVENT, "job_id");
constexpr int kEReason = column_index(Ring::EVENT, "reason");
constexpr int kEI1 = column_index(Ring::EVENT, "i1");
constexpr int kEI2 = column_index(Ring::EVENT, "i2");
static_assert(kETime >= 0 && kEEvent >= 0 && kETrack >= 0 && kEJob >= 0 && kEReason >= 0 && kEI1 >= 0 && kEI2 >= 0);

constexpr std::int8_t kNotArrived = -2;
constexpr std::int8_t kOther = -1;

Time int_or(Cell c, Time none) noexcept { return cell_empty(c) ? none : cell_as_int(c); }

// Index of the first row with a sequence number above seq (rows are kept oldest first, ascending).
std::size_t first_after(const RecordStore& s, std::uint64_t seq) noexcept {
  std::size_t lo = 0;
  std::size_t hi = s.size();
  while (lo < hi) {
    const std::size_t mid = lo + (hi - lo) / 2;
    if (s.seq(mid) <= seq) lo = mid + 1; else hi = mid;
  }
  return lo;
}

}  // namespace

// Every token the mapping table reads (event names, task kinds, job states, end causes, reasons).
enum class RtRecordLog::Tok : std::int8_t {
  TRACK_CONFIRM, TRACK_DELETE, COVERAGE_EXIT, TRACK_UPDATE, JOB_REQUEST, STOP_START, BLOCK_START, CLAMP_MIN_REVISIT,
  REJECT, SCENARIO_END, EXPLICIT, PERIODIC, DECISION, TRACK, INIT, CONFIRM, SEARCH, DONE, DISCARDED,
  CANCELLED, PENDING, RELEASED, EXPIRY, PLUGIN, TRACK_END, TRACK_ADMISSION, DEFER, ADMIT, AUTO_ADMIT
};

namespace {

constexpr std::string_view kTokNames[] = {
    "TRACK_CONFIRM", "TRACK_DELETE", "COVERAGE_EXIT", "TRACK_UPDATE", "JOB_REQUEST", "STOP_START", "BLOCK_START",
    "CLAMP_MIN_REVISIT", "REJECT", "SCENARIO_END", "EXPLICIT", "PERIODIC", "DECISION", "TRACK", "INIT", "CONFIRM",
    "SEARCH", "DONE", "DISCARDED", "CANCELLED", "PENDING", "RELEASED", "EXPIRY", "PLUGIN", "TRACK_END",
    "TRACK_ADMISSION", "DEFER", "ADMIT", "AUTO_ADMIT"};

std::int8_t token_code(std::string_view s) noexcept {
  for (std::size_t i = 0; i < std::size(kTokNames); ++i) {
    if (kTokNames[i] == s) return static_cast<std::int8_t>(i);
  }
  return kOther;
}

}  // namespace

void RtRecordLog::reset() {
  looks_.clear();
  requests_.clear();
  stops_.clear();
  blocks_.clear();
  clamps_.clear();
  track_events_.clear();
  class_of_.clear();
  tok_cache_.clear();
  look_seq_ = 0;
  event_seq_ = 0;
  ++version_;
}

int RtRecordLog::token(Cell c, const StringTable& strings) {
  if (cell_empty(c)) return kOther;
  if (c >= tok_cache_.size()) tok_cache_.resize(static_cast<std::size_t>(c) + 1, kNotArrived);
  std::int8_t& t = tok_cache_[static_cast<std::size_t>(c)];
  if (t == kNotArrived) {
    if (!strings.has(c)) return kNotArrived;
    t = token_code(strings.text(c));
  }
  return t;
}

bool RtRecordLog::ingest_look(const Cell* r, const StringTable& strings) {
  const int kind = token(r[kLKind], strings);
  const int state = token(r[kLState], strings);
  const int cause = token(r[kLCause], strings);
  if (kind == kNotArrived || state == kNotArrived || cause == kNotArrived) return false;
  core::JobRecordView j{};
  j.job_id = r[kLJob];
  switch (static_cast<Tok>(kind)) {
    case Tok::TRACK: j.kind = JobKind::TRACK; break;
    case Tok::INIT: j.kind = JobKind::INIT; break;
    case Tok::CONFIRM: j.kind = JobKind::CONFIRM; break;
    case Tok::SEARCH: j.kind = JobKind::SEARCH; break;
    default: return true;   // not a job row this function can read: skipped
  }
  switch (static_cast<Tok>(state)) {
    case Tok::DONE: j.state = JobState::DONE; break;
    case Tok::DISCARDED: j.state = JobState::DISCARDED; break;
    case Tok::CANCELLED: j.state = JobState::CANCELLED; break;
    case Tok::PENDING: j.state = JobState::PENDING; break;
    case Tok::RELEASED: j.state = JobState::RELEASED; break;
    default: return true;
  }
  switch (cause < 0 ? Tok::DONE : static_cast<Tok>(cause)) {
    case Tok::EXPIRY: j.end_cause = rec::JobEndCause::EXPIRY; break;
    case Tok::PLUGIN: j.end_cause = rec::JobEndCause::PLUGIN; break;
    case Tok::TRACK_END: j.end_cause = rec::JobEndCause::TRACK_END; break;
    case Tok::SCENARIO_END: j.end_cause = rec::JobEndCause::SCENARIO_END; break;
    default: j.end_cause = rec::JobEndCause::NONE; break;
  }
  j.track_id = static_cast<TrackId>(int_or(r[kLTrack], 0));
  j.request_us = cell_as_int(r[kLReq]);
  j.release_req_us = cell_as_int(r[kLRelReq]);
  j.release_us = cell_as_int(r[kLRel]);
  j.deadline_us = cell_as_int(r[kLDeadline]);
  j.deadline_req_us = j.deadline_us;
  j.start_us = int_or(r[kLStart], plugin::kNoTime);
  j.end_us = int_or(r[kLEnd], plugin::kNoTime);
  j.k = static_cast<std::int8_t>(int_or(r[kLK], 0));
  for (int q = 0; q < 6; ++q) j.waveform[q] = static_cast<std::int8_t>(int_or(r[kLWf0 + q], 0));
  j.t_state_us = cell_as_int(r[kLTerm]);
  j.clamped = !cell_empty(r[kLClamped]) && r[kLClamped] != 0;
  j.mode = plugin::ReleaseMode::PERIODIC;
  looks_.push_back(LookJob{j, j.t_state_us});
  return true;
}

bool RtRecordLog::ingest_event(const Cell* r, const StringTable& strings) {
  const int ev = token(r[kEEvent], strings);
  if (ev == kNotArrived) return false;
  if (ev < 0) return true;
  const Time t = cell_as_int(r[kETime]);
  const auto track = static_cast<TrackId>(int_or(r[kETrack], 0));
  switch (static_cast<Tok>(ev)) {
    case Tok::TRACK_CONFIRM:
      track_events_.push_back(TrackEventRow{TrackEventKind::CONFIRM, track, t, 0, false});
      return true;
    case Tok::COVERAGE_EXIT:
      track_events_.push_back(TrackEventRow{TrackEventKind::END, track, t, 0, false});
      return true;
    case Tok::TRACK_UPDATE:
      // CH11 11.8: i2 is the posterior time; an empty i2 is an ACQUIRE least-squares fix and is left out.
      if (!cell_empty(r[kEI2])) {
        track_events_.push_back(TrackEventRow{TrackEventKind::UPDATE, track, t, cell_as_int(r[kEI2]), false});
      }
      return true;
    default: break;
  }
  const int reason = token(r[kEReason], strings);
  if (reason == kNotArrived) return false;
  const auto rs = reason < 0 ? std::optional<Tok>{} : std::optional<Tok>{static_cast<Tok>(reason)};
  switch (static_cast<Tok>(ev)) {
    case Tok::TRACK_ADMISSION: {
      if (!rs || cell_empty(r[kETrack])) return true;
      TrackEventKind action;
      switch (*rs) {
        case Tok::DEFER: action = TrackEventKind::DEFER; break;
        case Tok::ADMIT:
        case Tok::AUTO_ADMIT: action = TrackEventKind::ADMIT; break;
        case Tok::REJECT: action = TrackEventKind::REJECT; break;
        default: return true;
      }
      track_events_.push_back({action, track, t, 0, false});
      return true;
    }
    case Tok::TRACK_DELETE:
      // SPEC-GAP: CH11 11.8 maps TRACK_DELETE to the track end; a delete with reason SCENARIO_END is the run end, which
      // the evaluator records as "no end" (it never calls check_at_termination for it, CH02 2.3.2a), so it is skipped.
      if (rs != Tok::SCENARIO_END) {
        track_events_.push_back(TrackEventRow{TrackEventKind::END, track, t, 0, rs == Tok::REJECT});
      }
      return true;
    case Tok::JOB_REQUEST:
      requests_.push_back(JobRequestRow{
          r[kEJob], cell_as_int(r[kEI2]),
          rs == Tok::EXPLICIT ? plugin::ReleaseMode::EXPLICIT : plugin::ReleaseMode::PERIODIC, t});
      return true;
    case Tok::STOP_START:
      if (rs == Tok::DECISION) {
        stops_.push_back(StopRow{eval::StopSpan{core::StopKind::DECISION, t, cell_as_int(r[kEI1])}});
      }
      return true;
    case Tok::BLOCK_START:
      blocks_.push_back(
          BlockRow{eval::BlockSpan{static_cast<std::uint64_t>(cell_as_int(r[kEI1])), t, cell_as_int(r[kEI2])}});
      return true;
    case Tok::CLAMP_MIN_REVISIT:
      clamps_.push_back(ClampRow{eval::ClampRec{r[kEJob], cell_as_int(r[kEI1]), cell_as_int(r[kEI2])}, t});
      return true;
    default: return true;
  }
}

bool RtRecordLog::ingest(const RecordStores& stores) {
  const std::uint64_t before = version_;
  const RecordStore& looks = stores[Ring::LOOK];
  for (std::size_t i = first_after(looks, look_seq_); i < looks.size(); ++i) {
    const std::size_t n = looks_.size();
    if (!ingest_look(looks.row(i), stores.strings)) break;
    look_seq_ = looks.seq(i);
    if (looks_.size() != n) ++version_;
  }
  const RecordStore& events = stores[Ring::EVENT];
  for (std::size_t i = first_after(events, event_seq_); i < events.size(); ++i) {
    const std::size_t n = requests_.size() + stops_.size() + blocks_.size() + clamps_.size() + track_events_.size();
    if (!ingest_event(events.row(i), stores.strings)) break;
    event_seq_ = events.seq(i);
    if (requests_.size() + stops_.size() + blocks_.size() + clamps_.size() + track_events_.size() != n) ++version_;
  }
  return version_ != before;
}

void RtRecordLog::set_class(TrackId track, std::string_view cls) {
  auto [it, added] = class_of_.try_emplace(track, cls);
  if (added) {
    ++version_;
  } else if (it->second != cls) {
    it->second.assign(cls);
    ++version_;
  }
}

void RtRecordLog::observe_classes(std::span<const TrackRow> tracks) {
  for (const TrackRow& t : tracks) {
    const std::size_t n = ::strnlen(t.cls.name, sizeof t.cls.name);
    set_class(t.id, std::string_view(t.cls.name, n));
  }
}

RtConstants rt_constants(const RunStatic& rs) {
  return RtConstants{rs.t_d_us, rs.t_sw_us, rs.search.rho_s, rs.rt_quantiles};
}

core::JobRecordView unstarted_job_record(const JobRow& j, Time t_cut) {
  core::JobRecordView v{};
  v.job_id = j.id;
  v.kind = static_cast<JobKind>(j.kind);
  v.track_id = j.track;
  v.request_us = j.request_us;
  v.release_req_us = j.release_req_us;
  v.release_us = j.release_us;
  v.deadline_req_us = j.deadline_us;
  v.deadline_us = j.deadline_us;
  v.start_us = plugin::kNoTime;
  v.end_us = plugin::kNoTime;
  v.k = j.k;
  for (int q = 0; q < 6; ++q) v.waveform[q] = q < j.k ? j.waveform : std::int8_t{0};
  v.state = j.state == JobStateCode::RELEASED ? JobState::RELEASED : JobState::PENDING;
  v.end_cause = rec::JobEndCause::NONE;
  v.t_state_us = t_cut;
  v.clamped = j.clamped;
  v.mode = j.release_mode == 0 ? plugin::ReleaseMode::EXPLICIT : plugin::ReleaseMode::PERIODIC;
  return v;
}

RtRequest make_request(const RtRecordLog& log, const RunStatic& rs, std::span<const JobRow> unstarted, Time t_cut,
                       bool final, std::uint64_t run_key) {
  RtRequest r;
  r.run_key = run_key;
  r.t_cut = t_cut;
  r.final = final;
  r.constants = rt_constants(rs);
  r.looks = log.looks().prefix();
  r.requests = log.requests().prefix();
  r.stops = log.stops().prefix();
  r.blocks = log.blocks().prefix();
  r.clamps = log.clamps().prefix();
  r.track_events = log.track_events().prefix();
  r.unstarted.reserve(unstarted.size());
  for (const JobRow& j : unstarted) {
    if (j.state == JobStateCode::PENDING || j.state == JobStateCode::RELEASED) {
      r.unstarted.push_back(unstarted_job_record(j, t_cut));
    }
  }
  for (const auto& [track, cls] : log.classes()) {
    if (std::find(r.classes.begin(), r.classes.end(), cls) == r.classes.end()) r.classes.push_back(cls);
  }
  std::sort(r.classes.begin(), r.classes.end());
  r.track_class.reserve(log.classes().size());
  for (const auto& [track, cls] : log.classes()) {
    const auto it = std::lower_bound(r.classes.begin(), r.classes.end(), cls);
    r.track_class.emplace_back(track, static_cast<std::uint32_t>(it - r.classes.begin()));
  }
  return r;
}

RtInputs assemble(const RtRequest& req) {
  RtInputs in;
  const Time t_cut = req.t_cut;
  // JOB_REQUEST rows by JobId (CH11 11.8: deadline_req_us, mode).
  std::unordered_map<JobId, std::size_t> request_of;
  request_of.reserve(req.requests.size());
  for (std::size_t i = 0; i < req.requests.size(); ++i) {
    if (req.requests[i].t_us <= t_cut) request_of.emplace(req.requests[i].job, i);
  }
  in.jobs.reserve(req.looks.size() + req.unstarted.size());
  for (std::size_t i = 0; i < req.looks.size(); ++i) {
    const LookJob& l = req.looks[i];
    if (l.t_row_us > t_cut) continue;   // 11.8: only records produced through t_cut
    core::JobRecordView j = l.job;
    if (const auto it = request_of.find(j.job_id); it != request_of.end()) {
      j.deadline_req_us = req.requests[it->second].deadline_req_us;
      j.mode = req.requests[it->second].mode;
      ++in.n_requests_joined;
    }
    in.jobs.push_back(j);
  }
  const std::size_t n_rows = in.jobs.size();
  in.jobs.insert(in.jobs.end(), req.unstarted.begin(), req.unstarted.end());
  // JobId ascending; a job with a looks.csv row and an unstarted entry keeps the row (rows come first, stable sort).
  std::vector<std::size_t> order(in.jobs.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(),
                   [&](std::size_t a, std::size_t b) { return in.jobs[a].job_id < in.jobs[b].job_id; });
  std::vector<core::JobRecordView> sorted;
  sorted.reserve(order.size());
  for (const std::size_t i : order) {
    if (!sorted.empty() && sorted.back().job_id == in.jobs[i].job_id) continue;
    if (i >= n_rows && in.jobs[i].request_us > t_cut) continue;
    sorted.push_back(in.jobs[i]);
  }
  in.jobs = std::move(sorted);

  for (std::size_t i = 0; i < req.stops.size(); ++i) {
    if (req.stops[i].span.start_us <= t_cut) in.stops.push_back(req.stops[i].span);
  }
  std::stable_sort(in.stops.begin(), in.stops.end(),
                   [](const eval::StopSpan& a, const eval::StopSpan& b) { return a.start_us < b.start_us; });
  for (std::size_t i = 0; i < req.blocks.size(); ++i) {
    if (req.blocks[i].span.start_us <= t_cut) in.blocks.push_back(req.blocks[i].span);
  }
  std::stable_sort(in.blocks.begin(), in.blocks.end(),
                   [](const eval::BlockSpan& a, const eval::BlockSpan& b) { return a.start_us < b.start_us; });
  for (std::size_t i = 0; i < req.clamps.size(); ++i) {
    if (req.clamps[i].t_us <= t_cut) in.clamps.push_back(req.clamps[i].clamp);
  }

  // TrackSpans in record order, as the evaluator forms them from its notifications: a posterior time counts once the
  // track is confirmed and only when it is later than the last one kept; the first end ends the track; a REJECT
  // delete at the confirmation microsecond is the L3 refusal.
  struct State {
    bool confirmed = false;
    Time t_conf = 0;
    std::optional<Time> end;
    bool rejected = false;
    bool deferred = false;
    std::vector<Time> posts;
  };
  std::map<TrackId, State> tracks;
  for (std::size_t i = 0; i < req.track_events.size(); ++i) {
    const TrackEventRow& e = req.track_events[i];
    if (e.t_us > t_cut) continue;
    State& s = tracks[e.track];
    switch (e.kind) {
      case TrackEventKind::CONFIRM:
        if (!s.confirmed && !s.end) {
          s.confirmed = true;
          s.t_conf = e.t_us;
        }
        break;
      case TrackEventKind::UPDATE:
        if (s.confirmed && !s.end && (s.posts.empty() || s.posts.back() < e.post_us)) s.posts.push_back(e.post_us);
        break;
      case TrackEventKind::END:
        if (!s.end) {
          s.end = e.t_us;
          s.rejected |= s.deferred || (e.reject && s.confirmed && e.t_us == s.t_conf);
        }
        break;
      case TrackEventKind::DEFER:
      case TrackEventKind::ADMIT:
        if (!s.end) s.deferred = e.kind == TrackEventKind::DEFER;
        break;
      case TrackEventKind::REJECT:
        s.rejected |= s.deferred || (s.confirmed && e.t_us == s.t_conf);
        break;
    }
  }
  in.posts.reserve(tracks.size());
  for (auto& [id, s] : tracks) {
    if (s.confirmed) in.posts.push_back(std::move(s.posts));
  }
  std::size_t k = 0;
  for (const auto& [id, s] : tracks) {
    if (!s.confirmed) continue;
    in.tracks.push_back(eval::TrackSpan{id, s.t_conf, s.rejected || s.deferred, s.end, in.posts[k]});
    ++k;
  }
  return in;
}

RtResult compute(const RtRequest& req) {
  RtResult out;
  out.run_key = req.run_key;
  out.t_cut = req.t_cut;
  out.final = req.final;
  out.quantiles = req.constants.quantiles;
  const RtInputs in = assemble(req);
  const eval::RtParams prm{req.constants.t_d_us, req.constants.t_sw_us, req.constants.rho_s, out.quantiles};
  out.all = eval::rt_metrics(in.jobs, in.stops, in.blocks, in.clamps, in.tracks, prm, req.t_cut);
  out.n_jobs = in.jobs.size();
  out.n_tracks = in.tracks.size();

  // Per class (13.2.9): the same function over the class's TRACK jobs and tracks.
  auto class_of = [&](TrackId id) -> std::optional<std::uint32_t> {
    const auto it = std::lower_bound(req.track_class.begin(), req.track_class.end(), id,
                                     [](const std::pair<TrackId, std::uint32_t>& p, TrackId v) { return p.first < v; });
    if (it == req.track_class.end() || it->first != id) return std::nullopt;
    return it->second;
  };
  std::vector<std::vector<core::JobRecordView>> jobs_c(req.classes.size());
  std::vector<std::vector<eval::TrackSpan>> spans_c(req.classes.size());
  for (const eval::TrackSpan& s : in.tracks) {
    if (const auto c = class_of(s.track)) spans_c[*c].push_back(s); else ++out.n_unclassified;
  }
  for (const core::JobRecordView& j : in.jobs) {
    if (j.kind != JobKind::TRACK) continue;
    if (const auto c = class_of(j.track_id)) jobs_c[*c].push_back(j);
  }
  for (std::size_t c = 0; c < req.classes.size(); ++c) {
    if (spans_c[c].empty()) continue;   // a class without a confirmed track has no 76 - 79 values
    ClassValues v;
    v.cls = req.classes[c];
    v.n_tracks = spans_c[c].size();
    v.rt = eval::rt_metrics(jobs_c[c], {}, {}, {}, spans_c[c], prm, req.t_cut);
    out.classes.push_back(std::move(v));
  }
  return out;
}

}  // namespace sim::gui::resources
