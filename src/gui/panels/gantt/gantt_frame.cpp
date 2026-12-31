// SPDX-License-Identifier: MIT
#include "gui/panels/gantt/gantt_frame.hpp"

#include <algorithm>
#include <numeric>

namespace sim::gui::gantt {

namespace {

using display::kind_mark;

constexpr int kNoLane = -1;

// Which lane of the frame shows a record of the given kind and track (KIND, BEAM, TRACK rules of 13.2.7).
struct LaneMap {
  GanttRows rows = GanttRows::KIND;
  std::span<const TrackId> tracks;  // TRACK mode lanes, ascending

  int look(JobKindCode kind, TrackId track) const noexcept {
    switch (rows) {
      case GanttRows::KIND:
        switch (kind) {
          case JobKindCode::SEARCH: return 0;
          case JobKindCode::INIT: return 1;
          case JobKindCode::CONFIRM: return 2;
          case JobKindCode::TRACK: return 3;
        }
        return kNoLane;
      case GanttRows::BEAM: return 0;
      case GanttRows::TRACK: {
        const auto it = std::lower_bound(tracks.begin(), tracks.end(), track);
        return (track != 0 && it != tracks.end() && *it == track) ? static_cast<int>(it - tracks.begin()) : kNoLane;
      }
    }
    return kNoLane;
  }
  // Stops and decision reports: the STOP lane, the beam lane, none in TRACK mode (they belong to no track).
  // Decision reports share the lane for decision overhead.
  int stop() const noexcept { return rows == GanttRows::KIND ? 4 : rows == GanttRows::BEAM ? 0 : kNoLane; }
  int block() const noexcept { return rows == GanttRows::KIND ? 5 : rows == GanttRows::BEAM ? 0 : kNoLane; }
};

std::uint32_t add_ref(Frame& f, ItemRef::Source s, std::uint32_t index) {
  f.refs.push_back(ItemRef{s, index});
  return static_cast<std::uint32_t>(f.refs.size() - 1);
}

void add_bars(Lane& lane, std::span<const Segment> segs, std::uint32_t ref) {
  for (const Segment& s : segs) {
    lane.segs.push_back(s);
    lane.seg_ref.push_back(ref);
  }
}

}  // namespace

std::string_view lane_token(LaneKind k) noexcept {
  switch (k) {
    case LaneKind::SEARCH: return "SEARCH";
    case LaneKind::INIT: return "INIT";
    case LaneKind::CONFIRM: return "CONFIRM";
    case LaneKind::TRACK: return "TRACK";
    case LaneKind::STOP: return "STOP";
    case LaneKind::BLOCK: return "BLOCK";
    case LaneKind::SWITCH: return "SWITCH";
    case LaneKind::BEAM:
    case LaneKind::TRACK_ROW: return "";
  }
  return "";
}

const JobRow* running_job(const ViewModel& vm) noexcept {
  return vm.beam != nullptr && vm.beam->has_running && vm.beam->running.job.start_us != kNoTimeUs
             ? &vm.beam->running.job
             : nullptr;
}

std::optional<std::uint32_t> waiting_row(const ViewModel& vm, JobId id) noexcept {
  // ViewModel::unstarted is in JobId order.
  const auto at = std::lower_bound(vm.unstarted.begin(), vm.unstarted.end(), id,
                                   [](const JobRow& j, JobId x) { return j.id < x; });
  if (at == vm.unstarted.end() || at->id != id) return std::nullopt;
  return static_cast<std::uint32_t>(at - vm.unstarted.begin());
}

ItemRef present_ref(const ViewModel& vm, JobId id, ItemRef drawn) noexcept {
  if (const JobRow* running = running_job(vm); running != nullptr && running->id == id)
    return {ItemRef::Source::RUNNING, 0};
  if (const auto row = waiting_row(vm, id)) return {ItemRef::Source::QUEUE, *row};
  return drawn;
}

std::size_t queue_display_count(std::size_t received, std::int64_t limit) noexcept {
  return std::min(received, static_cast<std::size_t>(std::max<std::int64_t>(0, limit)));
}

void sort_queue(std::span<const JobRow> jobs, QueueOrder order, std::vector<std::uint32_t>& out) {
  out.resize(jobs.size());
  std::iota(out.begin(), out.end(), std::uint32_t{0});
  const auto key = [order, jobs](std::uint32_t i) {
    const JobRow& j = jobs[i];
    return order == QueueOrder::RELEASE ? j.release_us : order == QueueOrder::DEADLINE ? j.deadline_us : Time{0};
  };
  std::sort(out.begin(), out.end(), [&](std::uint32_t a, std::uint32_t b) {
    const Time ka = key(a);
    const Time kb = key(b);
    if (ka != kb) return ka < kb;
    return jobs[a].id < jobs[b].id;  // ties (and the JobId order) by JobId
  });
}

std::vector<TrackId> track_rows(std::span<const TrackId> selected, std::int64_t max_rows, std::size_t& hidden) {
  std::vector<TrackId> rows(selected.begin(), selected.end());
  std::sort(rows.begin(), rows.end());
  rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
  rows.erase(std::remove(rows.begin(), rows.end(), TrackId{0}), rows.end());
  const auto cap = static_cast<std::size_t>(std::max<std::int64_t>(0, max_rows));
  hidden = rows.size() > cap ? rows.size() - cap : 0;
  if (hidden > 0) rows.resize(cap);
  return rows;
}

void look_segments(Time s, Time e, Time t_sw, TimelineMark m, std::vector<Segment>& out) {
  out.clear();
  if (e <= s) return;
  if (t_sw > 0) {
    const Time sw_end = std::min(e, s + t_sw);
    out.push_back(Segment{s, sw_end, TimelineMark::SWITCH});
    if (sw_end < e) out.push_back(Segment{sw_end, e, m});
    return;
  }
  out.push_back(Segment{s, e, m});
}

void dwell_edges(const RunningLook& look, Time t_sw, Time t_disp, std::vector<Time>& out) {
  out.clear();
  if (look.job.kind == JobKindCode::SEARCH || look.first_dwell_us == kNoTimeUs) return;
  const Time t_d = job_dwell_us(look.job, t_sw);
  const int ends = t_d > 0 ? look.job.k : 0;  // without a length only the first start is known
  for (int q = 0; q <= ends; ++q) {
    const Time t = look.first_dwell_us + q * t_d;
    if (t > t_disp) return;
    out.push_back(t);
  }
}

void build_frame(const TimelineIndex& index, const ViewModel& vm, const ViewState& view, Window w, Time t_disp,
                 Time from, Time to, Frame& out, FrameScratch& scratch, SwitchingLayout switching) {
  const GuiParams defaults;
  const GuiParams& gui = vm.gui != nullptr ? *vm.gui : defaults;
  out.w = w;
  out.t_disp = t_disp;
  out.t_sw = vm.rs != nullptr ? vm.rs->t_sw_us : 0;
  out.refs.clear();
  out.queue.clear();
  out.running_lane = kNoLane;
  out.tracks_hidden = 0;
  out.no_tracks = false;

  std::vector<TrackId> tracks;
  std::size_t n_lanes = 1;
  if (view.rows == GanttRows::KIND) {
    n_lanes = switching == SwitchingLayout::SeparateRow ? kKindLanes.size() : kKindLanes.size() - 1;
  } else if (view.rows == GanttRows::TRACK) {
    const std::span<const TrackId> sel =
        vm.selection != nullptr ? std::span<const TrackId>(vm.selection->tracks) : std::span<const TrackId>();
    tracks = track_rows(sel, static_cast<std::int64_t>(sel.size()), out.tracks_hidden);
    n_lanes = tracks.size();
    out.no_tracks = tracks.empty();
  }
  out.lanes.resize(n_lanes);
  for (std::size_t i = 0; i < n_lanes; ++i) {
    Lane& l = out.lanes[i];
    l.segs.clear();
    l.seg_ref.clear();
    l.markers.clear();
    l.thin.clear();
    l.track = 0;
    if (view.rows == GanttRows::KIND) {
      l.kind = kKindLanes[i];
    } else if (view.rows == GanttRows::BEAM) {
      l.kind = LaneKind::BEAM;
    } else {
      l.kind = LaneKind::TRACK_ROW;
      l.track = tracks[i];
    }
  }
  const LaneMap map{view.rows, tracks};
  const bool track_mode = view.rows == GanttRows::TRACK;
  const auto& looks = index.looks();
  const JobRow* running = running_job(vm);
  const auto runs = [running](JobId id) { return running != nullptr && running->id == id; };
  const auto waits = [&vm](JobId id) { return waiting_row(vm, id).has_value(); };

  const auto add_look_bars = [&](std::size_t lane, std::uint32_t ref) {
    for (const Segment& segment : scratch.segs) {
      const bool separate_switch = view.rows == GanttRows::KIND && switching == SwitchingLayout::SeparateRow &&
                                   segment.kind == TimelineMark::SWITCH;
      Lane& destination = separate_switch ? out.lanes.back() : out.lanes[lane];
      destination.segs.push_back(segment);
      destination.seg_ref.push_back(ref);
    }
  };

  // Executed looks: bars (with the t_sw lead) and late markers. The running look is added below, from the beam.
  // Anchor the late marker at the look's end, including when the display combines bars.
  index.executed_overlapping(from, to, scratch.ids);
  for (const std::uint32_t i : scratch.ids) {
    const LookRec& r = looks[i];
    if (runs(r.job)) continue;
    const int lane = map.look(r.kind, r.track);
    if (lane == kNoLane) continue;
    const std::uint32_t ref = add_ref(out, ItemRef::Source::LOOK, i);
    look_segments(r.start, r.end, out.t_sw, kind_mark(r.kind), scratch.segs);
    add_look_bars(static_cast<std::size_t>(lane), ref);
    if (r.late()) {
      out.lanes[static_cast<std::size_t>(lane)].markers.push_back(MarkerItem{r.end, TimelineMark::LATE, ref});
    }
  }
  // Release-deadline bars (TRACK rows) and clamp markers at r_J of the jobs that have left the queue and the beam.
  index.released_overlapping(from, to, scratch.ids);
  for (const std::uint32_t i : scratch.ids) {
    const LookRec& r = looks[i];
    if (!track_mode && !r.clamped) continue;
    if (r.t_req > t_disp || runs(r.job) || waits(r.job)) continue;
    const int lane = map.look(r.kind, r.track);
    if (lane == kNoLane) continue;
    Lane& l = out.lanes[static_cast<std::size_t>(lane)];
    const std::uint32_t ref = add_ref(out, ItemRef::Source::LOOK, i);
    if (r.clamped) l.markers.push_back(MarkerItem{r.release, TimelineMark::CLAMP, ref});
    if (track_mode) l.thin.push_back(ThinBar{r.release, r.deadline == kNoTimeUs ? r.release : r.deadline, ref});
  }
  // Discarded and cancelled jobs: a cross with the reason token (end_cause).
  // Place the cross at the discard or cancellation time, t_term_us.
  index.dropped_in(from, to, scratch.ids);
  for (const std::uint32_t i : scratch.ids) {
    const LookRec& r = looks[i];
    const int lane = map.look(r.kind, r.track);
    if (lane == kNoLane) continue;
    const std::uint32_t ref = add_ref(out, ItemRef::Source::LOOK, i);
    out.lanes[static_cast<std::size_t>(lane)].markers.push_back(MarkerItem{r.t_term, TimelineMark::DISCARD, ref});
  }
  // Stops, reserved blocks and decision reports. A span is [start row t_us, end row t_us); until the end row comes,
  // its planned end (STOP_START i1, BLOCK_START i2).
  // Extend stops and blocks without end times to the display time.
  if (const int lane = map.stop(); lane != kNoLane) {
    index.stops_overlapping(from, to, t_disp, scratch.ids);
    for (const std::uint32_t i : scratch.ids) {
      const SpanRec& r = index.stops()[i];
      const Time e = r.e == kNoTimeUs ? std::max(r.s, t_disp) : r.e;
      const Segment sg{r.s, e, r.kind};
      add_bars(out.lanes[static_cast<std::size_t>(lane)], std::span<const Segment>(&sg, 1),
               add_ref(out, ItemRef::Source::STOP, i));
    }
    index.decisions_in(from, to, scratch.ids);
    for (const std::uint32_t i : scratch.ids) {
      const std::uint32_t ref = add_ref(out, ItemRef::Source::DECISION, i);
      out.lanes[static_cast<std::size_t>(lane)].markers.push_back(
          MarkerItem{index.decisions()[i].t, TimelineMark::DECISION_REPORT, ref});
    }
  }
  if (const int lane = map.block(); lane != kNoLane) {
    index.blocks_overlapping(from, to, t_disp, scratch.ids);
    for (const std::uint32_t i : scratch.ids) {
      const SpanRec& r = index.blocks()[i];
      const Time e = r.e == kNoTimeUs ? std::max(r.s, t_disp) : r.e;
      const Segment sg{r.s, e, TimelineMark::RESERVED};
      add_bars(out.lanes[static_cast<std::size_t>(lane)], std::span<const Segment>(&sg, 1),
               add_ref(out, ItemRef::Source::BLOCK, i));
    }
  }
  // The running look (snapshot beam.running).
  // Draw the running look through busy_until_us, using its duration if the end is unavailable.
  if (running != nullptr) {
    const JobRow& j = *running;
    const int lane = map.look(j.kind, j.track);
    if (lane != kNoLane) {
      Time e = vm.beam->busy_until_us;
      if (e <= j.start_us) e = j.start_us + j.exec_us;
      const std::uint32_t ref = add_ref(out, ItemRef::Source::RUNNING, 0);
      look_segments(j.start_us, e, out.t_sw, kind_mark(j.kind), scratch.segs);
      Lane& l = out.lanes[static_cast<std::size_t>(lane)];
      add_look_bars(static_cast<std::size_t>(lane), ref);
      if (j.clamped && j.release_us != kNoTimeUs) {
        l.markers.push_back(MarkerItem{j.release_us, TimelineMark::CLAMP, ref});
      }
      if (track_mode && j.release_us != kNoTimeUs) {
        l.thin.push_back(ThinBar{j.release_us, j.deadline_us == kNoTimeUs ? j.release_us : j.deadline_us, ref});
      }
      out.running_lane = lane;
    }
  }
  // Queue lane: unstarted jobs in the display order, at most GuiParams::gantt_max_queue_rows, "+N" for the rest.
  sort_queue(vm.unstarted, view.order, scratch.order);
  out.queue_total = scratch.order.size();
  const std::size_t shown = queue_display_count(out.queue_total, gui.gantt_max_queue_rows);
  for (std::size_t k = 0; k < shown; ++k) {
    const JobRow& j = vm.unstarted[scratch.order[k]];
    out.queue.push_back(QueueRow{scratch.order[k], j.deadline_us != kNoTimeUs && t_disp > j.deadline_us});
  }
  out.queue_hidden = scratch.order.size() - shown;
  // The clamp markers and, in TRACK rows, the release-deadline bars of the unstarted jobs.
  for (std::size_t k = 0; k < vm.unstarted.size(); ++k) {
    const JobRow& j = vm.unstarted[k];
    if ((!track_mode && !j.clamped) || j.release_us == kNoTimeUs) continue;
    const Time d = j.deadline_us == kNoTimeUs ? j.release_us : j.deadline_us;
    if (d < from || j.release_us >= to) continue;
    const int lane = map.look(j.kind, j.track);
    if (lane == kNoLane) continue;
    Lane& l = out.lanes[static_cast<std::size_t>(lane)];
    const std::uint32_t ref = add_ref(out, ItemRef::Source::QUEUE, static_cast<std::uint32_t>(k));
    if (j.clamped) l.markers.push_back(MarkerItem{j.release_us, TimelineMark::CLAMP, ref});
    if (track_mode) l.thin.push_back(ThinBar{j.release_us, d, ref});
  }
}

IntervalTotals interval_totals(const TimelineIndex& index, const ViewModel& vm, Window interval) {
  ViewState view;
  view.rows = GanttRows::KIND;
  Frame frame;
  FrameScratch scratch;
  build_frame(index, vm, view, interval, vm.t_disp_us, interval.t_l, interval.t_r, frame, scratch,
              SwitchingLayout::SeparateRow);
  IntervalTotals totals;
  Time occupied = 0;
  for (std::size_t i = 0; i < frame.lanes.size(); ++i) {
    for (const auto& segment : frame.lanes[i].segs)
      totals.lanes[i] += std::max<Time>(0, std::min(interval.t_r, segment.e) - std::max(interval.t_l, segment.s));
    occupied += totals.lanes[i];
  }
  const auto complete = [&](Ring ring) {
    if (!vm.stores) return false;
    const auto& store = (*vm.stores)[ring];
    return !store.missed() && (!store.dropped() || (store.first_time() && interval.t_l >= *store.first_time()));
  };
  // The last look can lack its row (CH12 12.5.1): in the recording of a run stopped below L3, and in the window of a
  // run that its user stopped within an instant, after a look had ended in it and before the row was closed.
  const bool within_instant = vm.source == ViewSource::LIVE && vm.head != nullptr && vm.head->stop &&
                              vm.head->stop->t_us > vm.head->t_us && running_job(vm) == nullptr;
  totals.beyond_record = (!vm.waiting_recorded || within_instant) && interval.t_r > index.last_look_end();
  if (interval.t_l >= 0 && interval.t_r <= vm.t_disp_us && occupied <= interval.span() &&
      complete(Ring::LOOK) && complete(Ring::EVENT) && !totals.beyond_record)
    totals.idle = interval.span() - occupied;
  return totals;
}

}  // namespace sim::gui::gantt
