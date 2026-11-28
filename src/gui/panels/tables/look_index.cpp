// SPDX-License-Identifier: MIT
#include "gui/panels/tables/look_index.hpp"

#include <algorithm>

#include "gui/panels/tables/table_common.hpp"

namespace sim::gui::tables {

namespace {

// TrackIds are 1, 2, ... in creation order (CH02 2.4a), so a vector indexed by TrackId stays dense. A cell outside
// the TrackId range (empty, 0, negative, too large) is not a track row.
constexpr std::int64_t kMaxIndexedTrack = std::int64_t{1} << 24;

}  // namespace

void LookIndex::clear() {
  by_track_.clear();
  store_ = nullptr;
  last_seq_ = 0;
  received_ = 0;
  first_seq_ = 0;
  n_indexed_ = 0;
}

void LookIndex::update(const RecordStore& looks, const StringTable& strings) {
  const bool restarted = store_ != &looks || looks.received() < received_ || looks.last_seq() < last_seq_ ||
                         (looks.size() > 0 && looks.seq(0) < first_seq_);
  if (restarted) {
    clear();
    store_ = &looks;
  }
  if (looks.size() == 0) {
    received_ = looks.received();
    return;
  }
  if (first_seq_ == 0) first_seq_ = looks.seq(0);
  for (std::size_t i = first_row_after(looks, last_seq_); i < looks.size(); ++i) {
    const Cell* r = looks.row(i);
    const Cell tc = r[look_col::kTrack];
    const Cell ec = r[look_col::kEnd];
    const Cell sc = r[look_col::kJobState];
    if (cell_empty(tc) || cell_empty(ec) || cell_empty(sc) || !strings.has(sc) || strings.text(sc) != "DONE") continue;
    const std::int64_t id = cell_as_int(tc);
    if (id <= 0 || id >= kMaxIndexedTrack) continue;
    const auto k = static_cast<std::size_t>(id);
    if (by_track_.size() <= k) by_track_.resize(k + 1);
    by_track_[k].push_back(Entry{cell_as_int(ec), looks.seq(i)});
    ++n_indexed_;
  }
  last_seq_ = looks.last_seq();
  received_ = looks.received();
  first_seq_ = looks.seq(0);
}

const Cell* LookIndex::last_done(const RecordStore& looks, TrackId id, Time t) const {
  if (id >= by_track_.size()) return nullptr;
  const std::vector<Entry>& e = by_track_[id];
  // The DONE looks of one track run one after another, so their end_us ascend in record order.
  auto it = std::upper_bound(e.begin(), e.end(), t, [](Time v, const Entry& x) { return v < x.end_us; });
  if (it == e.begin()) return nullptr;
  --it;
  const std::optional<std::size_t> i = find_row(looks, it->seq);
  return i ? looks.row(*i) : nullptr;
}

}  // namespace sim::gui::tables
