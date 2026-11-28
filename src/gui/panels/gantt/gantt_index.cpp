// SPDX-License-Identifier: MIT
#include "gui/panels/gantt/gantt_index.hpp"

#include <algorithm>
#include <optional>
#include <string_view>

#include "gui/model/truth_filter.hpp"  // EventColumn

namespace sim::gui::gantt {

namespace {

using display::column_index;

constexpr int kLJob = column_index(Ring::LOOK, "job_id");
constexpr int kLKind = column_index(Ring::LOOK, "task_kind");
constexpr int kLTrack = column_index(Ring::LOOK, "track_id");
constexpr int kLState = column_index(Ring::LOOK, "job_state");
constexpr int kLCause = column_index(Ring::LOOK, "end_cause");
constexpr int kLRelReq = column_index(Ring::LOOK, "release_req_us");
constexpr int kLRel = column_index(Ring::LOOK, "release_us");
constexpr int kLDead = column_index(Ring::LOOK, "deadline_us");
constexpr int kLStart = column_index(Ring::LOOK, "start_us");
constexpr int kLEnd = column_index(Ring::LOOK, "end_us");
constexpr int kLTerm = column_index(Ring::LOOK, "t_term_us");
constexpr int kLLate = column_index(Ring::LOOK, "lateness_us");
constexpr int kLClamped = column_index(Ring::LOOK, "clamped");
static_assert(kLJob >= 0 && kLKind >= 0 && kLTrack >= 0 && kLState >= 0 && kLCause >= 0 && kLRelReq >= 0 &&
              kLRel >= 0 && kLDead >= 0 && kLStart >= 0 && kLEnd >= 0 && kLTerm >= 0 && kLLate >= 0 && kLClamped >= 0);

constexpr std::size_t kEventCells = 17;
static_assert(kRingColumns[ring_index(Ring::EVENT)] == static_cast<int>(kEventCells));

// A compaction moves the live records to the front once the dropped prefix is this long and at least half the vector.
constexpr std::size_t kCompactMin = 4096;

Time time_cell(Cell c) noexcept { return cell_empty(c) ? kNoTimeUs : cell_as_int(c); }

std::optional<JobKindCode> kind_of(std::string_view s) noexcept {
  if (s == "TRACK") return JobKindCode::TRACK;
  if (s == "INIT") return JobKindCode::INIT;
  if (s == "CONFIRM") return JobKindCode::CONFIRM;
  if (s == "SEARCH") return JobKindCode::SEARCH;
  return std::nullopt;
}

std::optional<JobStateCode> state_of(std::string_view s) noexcept {
  if (s == "DONE") return JobStateCode::DONE;
  if (s == "DISCARDED") return JobStateCode::DISCARDED;
  if (s == "CANCELLED") return JobStateCode::CANCELLED;
  if (s == "PENDING") return JobStateCode::PENDING;
  if (s == "RELEASED") return JobStateCode::RELEASED;
  if (s == "RUNNING") return JobStateCode::RUNNING;
  return std::nullopt;
}

std::optional<TimelineMark> stop_kind_of(std::string_view s) noexcept {
  if (s == "DECISION") return TimelineMark::STOP_DECISION;
  return std::nullopt;
}

void insert_ref(std::vector<TimeRef>& v, TimeRef r) {
  if (v.empty() || v.back().t <= r.t) {
    v.push_back(r);
    return;
  }
  const auto at = std::upper_bound(v.begin(), v.end(), r.t, [](Time t, const TimeRef& x) { return t < x.t; });
  v.insert(at, r);
}

template <class Rec, class Key>
void insert_sorted(std::vector<Rec>& v, std::size_t head, Rec r, Key key) {
  if (v.size() == head || key(v.back()) <= key(r)) {
    v.push_back(std::move(r));
    return;
  }
  const auto at = std::upper_bound(v.begin() + static_cast<std::ptrdiff_t>(head), v.end(), key(r),
                                   [&key](Time t, const Rec& x) { return t < key(x); });
  v.insert(at, std::move(r));
}

std::vector<TimeRef>::const_iterator first_at_or_after(const std::vector<TimeRef>& v, Time t) {
  return std::lower_bound(v.begin(), v.end(), t, [](const TimeRef& x, Time u) { return x.t < u; });
}

template <class Rec>
void drop_prefix(std::vector<Rec>& v, std::size_t& head) {
  if (head >= kCompactMin && head * 2 >= v.size()) {
    v.erase(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(head));
    head = 0;
  }
}

template <class Rec>
void advance_head(const std::vector<Rec>& v, std::size_t& head, std::uint64_t first_live) {
  while (head < v.size() && v[head].seq < first_live) ++head;
}

// Spans of v (from head on) that overlap [from, to); an open span ends at open_end.
void spans_overlapping(const std::vector<SpanRec>& v, std::size_t head, Time max_len, Time from, Time to,
                       Time open_end, std::vector<std::uint32_t>& out) {
  out.clear();
  const auto begin = v.begin() + static_cast<std::ptrdiff_t>(head);
  const auto lo = std::lower_bound(begin, v.end(), from - max_len, [](const SpanRec& x, Time t) { return x.s < t; });
  // Spans without an end time (the start row had no end and the end row has not come) can start before lo.
  for (auto it = begin; it != lo; ++it) {
    if (it->e == kNoTimeUs && open_end > from && it->s < to) out.push_back(static_cast<std::uint32_t>(it - v.begin()));
  }
  for (auto it = lo; it != v.end() && it->s < to; ++it) {
    const Time e = it->e == kNoTimeUs ? open_end : it->e;
    if (e > from) out.push_back(static_cast<std::uint32_t>(it - v.begin()));
  }
}

}  // namespace

void TimelineIndex::clear() {
  look_seq_ = look_received_ = event_seq_ = event_received_ = 0;
  first_look_seq_ = 0;
  first_look_job_ = 0;
  looks_.clear();
  look_head_ = 0;
  by_start_.clear();
  by_release_.clear();
  by_term_.clear();
  max_exec_us_ = max_window_us_ = 0;
  stops_.clear();
  blocks_.clear();
  decisions_.clear();
  stop_head_ = block_head_ = decision_head_ = 0;
  max_stop_us_ = max_block_us_ = 0;
}

bool TimelineIndex::same_run(const RecordStore& looks) const {
  if (first_look_seq_ == 0 || looks.size() == 0 || looks.seq(0) > first_look_seq_) return true;
  std::size_t lo = 0;
  std::size_t hi = looks.size();
  while (lo < hi) {  // the store's sequence numbers increase
    const std::size_t mid = lo + (hi - lo) / 2;
    if (looks.seq(mid) < first_look_seq_) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  if (lo == looks.size() || looks.seq(lo) != first_look_seq_) return true;  // a missed row: nothing to compare
  return looks.row(lo)[kLJob] == cell_uint(first_look_job_);
}

bool TimelineIndex::update(const RecordStores& st, const void* run) {
  const RecordStore& lk = st[Ring::LOOK];
  const RecordStore& ev = st[Ring::EVENT];
  const bool restart = &st != stores_ || run != run_ || lk.last_seq() < look_seq_ || lk.received() < look_received_ ||
                       ev.last_seq() < event_seq_ || ev.received() < event_received_ || !same_run(lk);
  if (restart) {
    clear();
    stores_ = &st;
    run_ = run;
  }
  std::size_t i = lk.size();
  while (i > 0 && lk.seq(i - 1) > look_seq_) --i;
  for (; i < lk.size(); ++i) {
    if (!add_look(lk.row(i), lk.seq(i), st.strings)) break;  // a string has not arrived: next frame
    look_seq_ = lk.seq(i);
  }
  look_received_ = lk.received();
  if (lk.size() > 0) trim_looks(lk.seq(0));
  i = ev.size();
  while (i > 0 && ev.seq(i - 1) > event_seq_) --i;
  for (; i < ev.size(); ++i) {
    if (!add_event(ev.row(i), ev.seq(i), st.strings)) break;
    event_seq_ = ev.seq(i);
  }
  event_received_ = ev.received();
  if (ev.size() > 0) trim_events(ev.seq(0));
  return restart;
}

bool TimelineIndex::add_look(const Cell* c, std::uint64_t seq, const StringTable& strings) {
  const Cell kind_c = c[kLKind];
  const Cell state_c = c[kLState];
  if (cell_empty(kind_c) || cell_empty(state_c)) return true;  // not a valid looks.csv row: skipped
  if (!strings.has(kind_c) || !strings.has(state_c)) return false;
  const std::optional<JobKindCode> kind = kind_of(strings.text(kind_c));
  const std::optional<JobStateCode> state = state_of(strings.text(state_c));
  if (!kind || !state) return true;
  LookRec r;
  r.seq = seq;
  r.job = static_cast<JobId>(c[kLJob]);
  r.kind = *kind;
  r.track = cell_empty(c[kLTrack]) ? 0 : static_cast<TrackId>(cell_as_int(c[kLTrack]));
  r.state = *state;
  r.release_req = time_cell(c[kLRelReq]);
  r.release = time_cell(c[kLRel]);
  r.deadline = time_cell(c[kLDead]);
  r.start = time_cell(c[kLStart]);
  r.end = time_cell(c[kLEnd]);
  r.t_term = time_cell(c[kLTerm]);
  r.has_lateness = !cell_empty(c[kLLate]);
  r.lateness = r.has_lateness ? cell_as_int(c[kLLate]) : 0;
  r.clamped = !cell_empty(c[kLClamped]) && c[kLClamped] != 0;
  r.end_cause = c[kLCause];
  for (std::size_t k = 0; k < kReadoutCount; ++k) r.readout[k] = c[kReadoutColumns[k]];
  const auto idx = static_cast<std::uint32_t>(looks_.size());
  looks_.push_back(r);
  if (r.executed()) {
    insert_ref(by_start_, TimeRef{r.start, idx});
    max_exec_us_ = std::max(max_exec_us_, r.end - r.start);
  }
  if (r.release != kNoTimeUs) {
    insert_ref(by_release_, TimeRef{r.release, idx});
    if (r.deadline != kNoTimeUs) max_window_us_ = std::max(max_window_us_, r.deadline - r.release);
  }
  if (r.dropped() && r.t_term != kNoTimeUs) insert_ref(by_term_, TimeRef{r.t_term, idx});
  if (first_look_seq_ == 0) {
    first_look_seq_ = seq;
    first_look_job_ = r.job;
  }
  return true;
}

bool TimelineIndex::add_event(const Cell* c, std::uint64_t seq, const StringTable& strings) {
  const Cell ev = c[kEvEvent];
  if (cell_empty(ev)) return true;
  if (!strings.has(ev)) return false;
  const std::string_view name = strings.text(ev);
  const Time t = cell_as_int(c[kEvTime]);
  const auto key_s = [](const SpanRec& r) { return r.s; };
  if (name == "STOP_START" || name == "STOP_END") {
    const Cell reason = c[kEvReason];
    if (cell_empty(reason)) return true;
    if (!strings.has(reason)) return false;
    const std::optional<TimelineMark> kind = stop_kind_of(strings.text(reason));
    if (!kind) return true;
    if (name == "STOP_START") {
      SpanRec r;
      r.seq = seq;
      r.s = t;
      r.e = time_cell(c[kEvI1]);  // i1 = stop end (CH12 12.3.3)
      r.kind = *kind;
      std::copy(c, c + kEventCells, r.row.begin());
      if (r.e != kNoTimeUs) max_stop_us_ = std::max(max_stop_us_, r.e - r.s);
      insert_sorted(stops_, stop_head_, std::move(r), key_s);
      return true;
    }
    for (std::size_t k = stops_.size(); k > stop_head_; --k) {  // the open stop of that kind
      SpanRec& r = stops_[k - 1];
      if (r.kind != *kind || r.closed) continue;
      if (t >= r.s) {
        r.e = t;
        r.closed = true;
        max_stop_us_ = std::max(max_stop_us_, r.e - r.s);
      }
      break;
    }
    return true;
  }
  if (name == "BLOCK_START") {
    SpanRec r;
    r.seq = seq;
    r.s = t;
    r.e = time_cell(c[kEvI2]);  // i2 = block end
    r.kind = TimelineMark::RESERVED;
    r.block = cell_empty(c[kEvI1]) ? 0 : cell_as_int(c[kEvI1]);
    std::copy(c, c + kEventCells, r.row.begin());
    if (r.e != kNoTimeUs) max_block_us_ = std::max(max_block_us_, r.e - r.s);
    insert_sorted(blocks_, block_head_, std::move(r), key_s);
    return true;
  }
  if (name == "BLOCK_END") {
    const std::int64_t number = cell_empty(c[kEvI1]) ? 0 : cell_as_int(c[kEvI1]);
    for (std::size_t k = blocks_.size(); k > block_head_; --k) {
      SpanRec& r = blocks_[k - 1];
      if (r.block != number || r.closed) continue;
      if (t >= r.s) {
        r.e = t;
        r.closed = true;
        max_block_us_ = std::max(max_block_us_, r.e - r.s);
      }
      break;
    }
    return true;
  }
  if (name == "DECISION_REPORT") {
    PointRec p;
    p.seq = seq;
    p.t = t;
    std::copy(c, c + kEventCells, p.row.begin());
    insert_sorted(decisions_, decision_head_, std::move(p), [](const PointRec& x) { return x.t; });
  }
  return true;
}

void TimelineIndex::trim_looks(std::uint64_t first_live) {
  advance_head(looks_, look_head_, first_live);
  if (look_head_ >= kCompactMin && look_head_ * 2 >= looks_.size()) {
    looks_.erase(looks_.begin(), looks_.begin() + static_cast<std::ptrdiff_t>(look_head_));
    look_head_ = 0;
    rebuild_look_refs();
  }
}

void TimelineIndex::rebuild_look_refs() {
  by_start_.clear();
  by_release_.clear();
  by_term_.clear();
  for (std::size_t k = 0; k < looks_.size(); ++k) {
    const LookRec& r = looks_[k];
    const auto idx = static_cast<std::uint32_t>(k);
    if (r.executed()) by_start_.push_back(TimeRef{r.start, idx});
    if (r.release != kNoTimeUs) by_release_.push_back(TimeRef{r.release, idx});
    if (r.dropped() && r.t_term != kNoTimeUs) by_term_.push_back(TimeRef{r.t_term, idx});
  }
  const auto by_time = [](const TimeRef& a, const TimeRef& b) { return a.t != b.t ? a.t < b.t : a.i < b.i; };
  std::sort(by_start_.begin(), by_start_.end(), by_time);
  std::sort(by_release_.begin(), by_release_.end(), by_time);
  std::sort(by_term_.begin(), by_term_.end(), by_time);
}

void TimelineIndex::trim_events(std::uint64_t first_live) {
  advance_head(stops_, stop_head_, first_live);
  advance_head(blocks_, block_head_, first_live);
  advance_head(decisions_, decision_head_, first_live);
  drop_prefix(stops_, stop_head_);
  drop_prefix(blocks_, block_head_);
  drop_prefix(decisions_, decision_head_);
}

void TimelineIndex::executed_overlapping(Time from, Time to, std::vector<std::uint32_t>& out) const {
  out.clear();
  for (auto it = first_at_or_after(by_start_, from - max_exec_us_); it != by_start_.end() && it->t < to; ++it) {
    if (it->i >= look_head_ && looks_[it->i].end > from) out.push_back(it->i);
  }
}

void TimelineIndex::released_overlapping(Time from, Time to, std::vector<std::uint32_t>& out) const {
  out.clear();
  for (auto it = first_at_or_after(by_release_, from - max_window_us_); it != by_release_.end() && it->t < to; ++it) {
    if (it->i < look_head_) continue;
    const LookRec& r = looks_[it->i];
    if ((r.deadline == kNoTimeUs ? r.release : r.deadline) >= from) out.push_back(it->i);
  }
}

void TimelineIndex::dropped_in(Time from, Time to, std::vector<std::uint32_t>& out) const {
  out.clear();
  for (auto it = first_at_or_after(by_term_, from); it != by_term_.end() && it->t < to; ++it) {
    if (it->i >= look_head_) out.push_back(it->i);
  }
}

void TimelineIndex::stops_overlapping(Time from, Time to, Time open_end, std::vector<std::uint32_t>& out) const {
  spans_overlapping(stops_, stop_head_, max_stop_us_, from, to, open_end, out);
}

void TimelineIndex::blocks_overlapping(Time from, Time to, Time open_end, std::vector<std::uint32_t>& out) const {
  spans_overlapping(blocks_, block_head_, max_block_us_, from, to, open_end, out);
}

void TimelineIndex::decisions_in(Time from, Time to, std::vector<std::uint32_t>& out) const {
  out.clear();
  const auto begin = decisions_.begin() + static_cast<std::ptrdiff_t>(decision_head_);
  const auto lo = std::lower_bound(begin, decisions_.end(), from, [](const PointRec& p, Time t) { return p.t < t; });
  for (auto it = lo; it != decisions_.end() && it->t < to; ++it) {
    out.push_back(static_cast<std::uint32_t>(it - decisions_.begin()));
  }
}

}  // namespace sim::gui::gantt
