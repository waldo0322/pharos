// SPDX-License-Identifier: MIT
#include "gui/model/tap_ring.hpp"

#include <algorithm>

namespace sim::gui {

TapRing::TapRing(Ring ring, std::size_t n_ring)
    : ring_(ring), n_(n_ring == 0 ? 1 : n_ring), cells_(n_ * static_cast<std::size_t>(columns()), kEmptyCell) {}

Cell* TapRing::append() {
  ++head_;
  const std::size_t slot = static_cast<std::size_t>((head_ - 1) % n_);
  Cell* row = cells_.data() + slot * static_cast<std::size_t>(columns());
  const std::string_view types = kRingColumnTypes[ring_index(ring_)];
  for (int c = 0; c < columns(); ++c) row[c] = empty_cell_for(types[static_cast<std::size_t>(c)]);
  return row;
}

void TapRing::copy_increment(std::uint64_t ack, RingIncrement& inc) const {
  const std::uint64_t oldest_kept = head_ > n_ ? head_ - n_ : 0;  // seq before the oldest row still in the ring
  const std::uint64_t from = std::max(ack, oldest_kept) + 1;
  inc.cells.clear();
  if (from > head_) {
    inc.first_seq = 0;
    inc.n_rows = 0;
    return;
  }
  inc.first_seq = from;
  inc.n_rows = static_cast<std::uint32_t>(head_ - from + 1);
  const auto cols = static_cast<std::size_t>(columns());
  for (std::uint64_t s = from; s <= head_; ++s) {
    const Cell* row = cells_.data() + static_cast<std::size_t>((s - 1) % n_) * cols;
    inc.cells.insert(inc.cells.end(), row, row + cols);
  }
}

std::uint64_t TapStrings::intern(std::string_view s) {
  const auto it = index_.find(s);
  if (it != index_.end()) return it->second;
  items_.emplace_back(s);
  const auto idx = static_cast<std::uint64_t>(items_.size());
  index_.emplace(items_.back(), idx);
  return idx;
}

bool TapStrings::copy_increment(std::uint64_t a_str, StringIncrement& inc) const {
  inc.entries.clear();
  inc.bytes.clear();
  inc.str_head = head();
  std::size_t used = 0;
  for (std::uint64_t i = a_str + 1; i <= head(); ++i) {
    const std::string& s = items_[static_cast<std::size_t>(i - 1)];
    const std::size_t need = kStringEntryOverheadBytes + s.size();
    if (need > kStringAreaBytes) return false;
    if (used + need > kStringAreaBytes) break;  // the rest goes with the next publication
    StringEntry e;
    e.index = i;
    e.offset = static_cast<std::uint32_t>(inc.bytes.size());
    e.size = static_cast<std::uint32_t>(s.size());
    inc.bytes += s;
    inc.entries.push_back(e);
    used += need;
  }
  return true;
}

}  // namespace sim::gui
