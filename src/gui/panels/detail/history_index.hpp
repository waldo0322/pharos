// SPDX-License-Identifier: MIT
// Per-track index of the record stores for TARGET-DETAIL (CH13 13.2.11): which LOOK rows (looks.csv) and DWELL_TRUTH
// rows (dwells.csv truth rows) belong to each track, and which tracks each target was bound to. The index is brought
// up to date once per frame from the rows that arrived since the last update, never by scanning the stores again
// (gui_shell advice: index on merge). Rows are referred to by their store sequence number, which does not change when
// the store drops its oldest rows at the gui.history.* cap (13.3b.6); references to dropped rows are pruned.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/record_store.hpp"

namespace sim::gui::detail {

struct RowRef {
  std::uint64_t seq = 0;  // store sequence number
  Time t_us = 0;          // the ring's time column: LOOK t_term_us, DWELL_TRUTH start_us
};

struct TrackHistory {
  std::deque<RowRef> looks;          // LOOK rows with this track_id, in write order (t_term_us order)
  std::deque<RowRef> dwells;         // DWELL_TRUTH rows with this track_id, in (start_us, row) order
  std::uint64_t looks_pruned = 0;    // references removed from the front because the store dropped the rows
  std::uint64_t dwells_pruned = 0;
  std::int64_t bound_target = kNoTargetId;  // truth_target_id of the latest LOOK row that has one; none yet: -1
};

// Position of the row with sequence number seq in a store (binary search; sequence numbers increase), or nullopt.
std::optional<std::size_t> position_of(const RecordStore& store, std::uint64_t seq) noexcept;
// Position of the first row whose sequence number is greater than seq (store.size() if none).
std::size_t first_after(const RecordStore& store, std::uint64_t seq) noexcept;
// Sequence number of the oldest row the store still keeps (last_seq() + 1 when it is empty).
std::uint64_t first_kept_seq(const RecordStore& store) noexcept;

class HistoryIndex {
 public:
  // Adds the LOOK and DWELL_TRUTH rows that arrived since the last call and drops references to rows the stores no
  // longer keep. A store whose sequence or received count went down was reset (a new run): the index starts again.
  void update(const RecordStores& stores);
  void clear();

  const TrackHistory* track(TrackId id) const noexcept;
  // Tracks whose LOOK rows named target_id as their bound target (looks.csv truth_target_id), TrackId ascending.
  std::span<const TrackId> tracks_of_target(std::int64_t target_id) const noexcept;
  std::uint64_t rows_indexed(Ring r) const noexcept;  // rows looked at since the last clear (tests)
  // Increases at every clear: decoded series built on an earlier epoch are stale.
  std::uint64_t epoch() const noexcept { return epoch_; }

 private:
  struct Cursor {
    std::uint64_t last_seq = 0;    // last sequence number indexed
    std::uint64_t received = 0;    // store received() at the last update
    std::uint64_t first_kept = 0;  // first kept sequence number at the last prune
    std::uint64_t rows = 0;
  };
  void index_looks(const RecordStore& st);
  void index_dwells(const RecordStore& st);
  void prune(Ring r, std::uint64_t first_kept);

  Cursor look_;
  Cursor dwell_;
  std::uint64_t epoch_ = 0;
  std::map<TrackId, TrackHistory> tracks_;
  std::map<std::int64_t, std::vector<TrackId>> by_target_;
};

}  // namespace sim::gui::detail
