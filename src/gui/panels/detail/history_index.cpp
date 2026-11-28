// SPDX-License-Identifier: MIT
#include "gui/panels/detail/history_index.hpp"

#include <algorithm>

#include "gui/panels/detail/detail_plots.hpp"

namespace sim::gui::detail {

std::size_t first_after(const RecordStore& store, std::uint64_t seq) noexcept {
  std::size_t lo = 0;
  std::size_t hi = store.size();
  while (lo < hi) {
    const std::size_t mid = lo + (hi - lo) / 2;
    if (store.seq(mid) <= seq) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo;
}

std::optional<std::size_t> position_of(const RecordStore& store, std::uint64_t seq) noexcept {
  if (seq == 0) return std::nullopt;
  const std::size_t i = first_after(store, seq - 1);
  if (i < store.size() && store.seq(i) == seq) return i;
  return std::nullopt;
}

std::uint64_t first_kept_seq(const RecordStore& store) noexcept {
  return store.size() > 0 ? store.seq(0) : store.last_seq() + 1;
}

void HistoryIndex::clear() {
  look_ = Cursor{};
  dwell_ = Cursor{};
  tracks_.clear();
  by_target_.clear();
  ++epoch_;
}

void HistoryIndex::update(const RecordStores& stores) {
  const RecordStore& looks = stores[Ring::LOOK];
  const RecordStore& dwells = stores[Ring::DWELL_TRUTH];
  const auto went_back = [](const RecordStore& st, const Cursor& c) {
    return st.last_seq() < c.last_seq || st.received() < c.received;
  };
  if (went_back(looks, look_) || went_back(dwells, dwell_)) clear();
  index_looks(looks);
  index_dwells(dwells);
}

void HistoryIndex::index_looks(const RecordStore& st) {
  for (std::size_t i = first_after(st, look_.last_seq); i < st.size(); ++i) {
    const Cell* row = st.row(i);
    const std::uint64_t seq = st.seq(i);
    look_.last_seq = seq;
    ++look_.rows;
    const Cell track = row[look_col::kTrack];
    if (cell_empty(track)) continue;  // search jobs have no track
    TrackHistory& h = tracks_[static_cast<TrackId>(cell_as_int(track))];
    h.looks.push_back(RowRef{seq, cell_as_int(row[look_col::kTerm])});
    const Cell target = row[look_col::kTruthTarget];
    if (cell_empty(target)) continue;
    h.bound_target = cell_as_int(target);
    std::vector<TrackId>& list = by_target_[h.bound_target];
    const auto id = static_cast<TrackId>(cell_as_int(track));
    const auto at = std::lower_bound(list.begin(), list.end(), id);
    if (at == list.end() || *at != id) list.insert(at, id);
  }
  look_.received = st.received();
  look_.last_seq = std::max(look_.last_seq, st.last_seq());
  prune(Ring::LOOK, first_kept_seq(st));
}

void HistoryIndex::index_dwells(const RecordStore& st) {
  for (std::size_t i = first_after(st, dwell_.last_seq); i < st.size(); ++i) {
    const Cell* row = st.row(i);
    const std::uint64_t seq = st.seq(i);
    dwell_.last_seq = seq;
    ++dwell_.rows;
    const Cell track = row[dwell_col::kTrack];
    if (cell_empty(track)) continue;  // search dwells have no track
    tracks_[static_cast<TrackId>(cell_as_int(track))].dwells.push_back(RowRef{seq, cell_as_int(row[dwell_col::kStart])});
  }
  dwell_.received = st.received();
  dwell_.last_seq = std::max(dwell_.last_seq, st.last_seq());
  prune(Ring::DWELL_TRUTH, first_kept_seq(st));
}

void HistoryIndex::prune(Ring r, std::uint64_t first_kept) {
  Cursor& c = r == Ring::LOOK ? look_ : dwell_;
  if (first_kept <= c.first_kept) return;
  c.first_kept = first_kept;
  for (auto& [id, h] : tracks_) {
    std::deque<RowRef>& refs = r == Ring::LOOK ? h.looks : h.dwells;
    std::uint64_t& pruned = r == Ring::LOOK ? h.looks_pruned : h.dwells_pruned;
    while (!refs.empty() && refs.front().seq < first_kept) {
      refs.pop_front();
      ++pruned;
    }
  }
}

const TrackHistory* HistoryIndex::track(TrackId id) const noexcept {
  const auto it = tracks_.find(id);
  return it == tracks_.end() ? nullptr : &it->second;
}

std::span<const TrackId> HistoryIndex::tracks_of_target(std::int64_t target_id) const noexcept {
  const auto it = by_target_.find(target_id);
  if (it == by_target_.end()) return {};
  return it->second;
}

std::uint64_t HistoryIndex::rows_indexed(Ring r) const noexcept { return r == Ring::LOOK ? look_.rows : dwell_.rows; }

}  // namespace sim::gui::detail
