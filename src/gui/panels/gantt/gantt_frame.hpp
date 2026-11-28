// SPDX-License-Identifier: MIT
// One frame of the beam timeline (CH13 13.2.7) without drawing: the lanes of the row mode with their bars, point
// markers and release-deadline bars, the running look, and the queue lane, built from the view model and the index.
// The panel turns each lane into pixels with plan_lane() and bin_markers() (Algorithm 13.2).
//
// Row modes (gui.gantt.rows):
//   KIND   lanes SEARCH, INIT, CONFIRM, TRACK (looks of that kind), STOP (decision stops, decision reports),
//          BLOCK (reserved blocks), then the queue lane
//   BEAM   one lane with everything, then the queue lane
//   TRACK  one lane per selected track (TrackId ascending, at most gui.gantt.max_track_rows) with its looks, its
//          release-deadline bars and lateness, then the queue lane
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/view_model.hpp"
#include "gui/panels/gantt/gantt_index.hpp"
#include "gui/panels/gantt/gantt_math.hpp"
#include "gui/panels/gantt/gantt_view.hpp"

namespace sim::gui::gantt {

enum class LaneKind : std::uint8_t { SEARCH, INIT, CONFIRM, TRACK, STOP, BLOCK, BEAM, TRACK_ROW, SWITCH };

// KIND mode lane order (13.2.7 table).
inline constexpr std::array<LaneKind, 7> kKindLanes{LaneKind::SEARCH, LaneKind::INIT, LaneKind::CONFIRM,
                                                    LaneKind::TRACK,  LaneKind::STOP, LaneKind::BLOCK, LaneKind::SWITCH};

// The lane token shown in KIND mode (task kinds and STOP / BLOCK are spec tokens, never translated).
std::string_view lane_token(LaneKind k) noexcept;

// What a bar or a marker stands for: the hover read-out, the copy text and the selection come from it.
struct ItemRef {
  enum class Source : std::uint8_t { LOOK, RUNNING, STOP, BLOCK, DECISION, QUEUE };
  Source source = Source::LOOK;
  std::uint32_t index = 0;  // LOOK: TimelineIndex::looks(); STOP, BLOCK, DECISION: the index vectors;
                            // QUEUE: ViewModel::unstarted; RUNNING: 0
};

struct ThinBar {            // TRACK rows: release-deadline bar [r_J, d_J] with its markers
  Time r = 0;
  Time d = 0;
  std::uint32_t ref = 0;    // index into Frame::refs
};

struct Lane {
  LaneKind kind = LaneKind::BEAM;
  TrackId track = 0;                       // TRACK_ROW
  std::vector<Segment> segs;               // bars (looks, beam switch, stops, blocks), any order
  std::vector<std::uint32_t> seg_ref;      // parallel to segs: index into Frame::refs
  std::vector<MarkerItem> markers;         // late, clamp, decision report, discard; ref: index into Frame::refs
  std::vector<ThinBar> thin;               // TRACK rows only
};

struct QueueRow {
  std::uint32_t job = 0;    // index into ViewModel::unstarted
  bool overdue = false;     // t_disp > d_J: VERMILLION hatch (13.2.7)
};

struct Frame {
  Window w;
  Time t_disp = 0;
  Time t_sw = 0;
  std::vector<ItemRef> refs;
  std::vector<Lane> lanes;
  int running_lane = -1;                   // lane that holds the running look, -1 if none or not shown
  std::vector<QueueRow> queue;             // rows shown, in the chosen order
  std::size_t queue_total = 0;             // unstarted jobs
  std::size_t queue_hidden = 0;            // the "+N" of the queue lane
  std::size_t tracks_hidden = 0;           // TRACK mode: selected tracks beyond gui.gantt.max_track_rows
  bool no_tracks = false;                  // TRACK mode without a selected track
};

// Queue lane order: release time, deadline or JobId, ties by JobId (13.2.7). Returns indices into jobs.
std::size_t queue_display_count(std::size_t received, std::int64_t limit) noexcept;
void sort_queue(std::span<const JobRow> jobs, QueueOrder order, std::vector<std::uint32_t>& out);
// TRACK mode lanes: the selected tracks in TrackId order, at most max_rows; hidden = how many did not fit.
// SPEC-GAP: 13.2.7 does not order the TRACK lanes or say which tracks stay out beyond gui.gantt.max_track_rows.
std::vector<TrackId> track_rows(std::span<const TrackId> selected, std::int64_t max_rows, std::size_t& hidden);

// The bars of a look of kind m over [s, e): the beam-switch lead [s, s + t_sw) and the look itself.
void look_segments(Time s, Time e, Time t_sw, TimelineMark m, std::vector<Segment>& out);

// Builds the frame for window w at display time t_disp. [from, to) is the time range whose records are needed (the
// window, widened to the aggregated column grid). scratch is reused between frames.
struct FrameScratch {
  std::vector<std::uint32_t> ids;
  std::vector<std::uint32_t> order;
  std::vector<Segment> segs;
};
enum class SwitchingLayout { WithJob, SeparateRow };

void build_frame(const TimelineIndex& index, const ViewModel& vm, const ViewState& view, Window w, Time t_disp,
                 Time from, Time to, Frame& out, FrameScratch& scratch, SwitchingLayout switching = SwitchingLayout::WithJob);

// All beam lanes over the same half-open interval, irrespective of the selected row.
struct IntervalTotals {
  std::array<Time, kKindLanes.size()> lanes{};
  std::optional<Time> idle;
};
IntervalTotals interval_totals(const TimelineIndex& index, const ViewModel& vm, Window interval);

}  // namespace sim::gui::gantt
