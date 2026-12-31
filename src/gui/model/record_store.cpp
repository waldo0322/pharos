// SPDX-License-Identifier: MIT
#include "gui/model/record_store.hpp"

#include <algorithm>
#include <atomic>
#include <utility>

namespace sim::gui {

std::uint64_t RecordStore::next_generation() noexcept {
  static std::atomic<std::uint64_t> last{0};  // the replay fills its stores on another thread
  return ++last;
}

void RecordStore::reset(Ring ring, std::size_t cap_rows) {
  ring_ = ring;
  generation_ = next_generation();
  cap_ = cap_rows;
  pages_.clear();
  capacity_ = 0;
  start_ = 0;
  size_ = 0;
  last_seq_ = 0;
  received_ = 0;
  missed_ = 0;
  dropped_ = 0;
}

std::optional<std::int64_t> RecordStore::first_time() const noexcept {
  if (size_ == 0) return std::nullopt;
  const Cell c = row(0)[kRingTimeColumn[ring_index(ring_)]];
  if (cell_empty(c)) return std::nullopt;
  return cell_as_int(c);
}

// One more page. The store grows only before a row has been dropped (start_ == 0), so the new page follows the kept
// rows in order.
void RecordStore::grow() {
  std::size_t rows = kPageRows;
  if (cap_ != 0) rows = std::min(rows, cap_ - capacity_);
  Page page;
  page.cells.resize(rows * static_cast<std::size_t>(columns()));
  page.seqs.resize(rows);
  pages_.push_back(std::move(page));
  capacity_ += rows;
}

void RecordStore::append(std::uint64_t s, const Cell* cells) {
  if (size_ == capacity_ && (cap_ == 0 || capacity_ < cap_)) grow();
  const auto cols = static_cast<std::size_t>(columns());
  std::size_t at = 0;
  if (size_ < capacity_) {
    at = slot(size_);
    ++size_;
  } else {  // at the cap: the oldest row goes
    at = start_;
    start_ = (start_ + 1) % capacity_;
    ++dropped_;
  }
  Page& page = pages_[at / kPageRows];
  std::copy_n(cells, cols, page.cells.data() + (at % kPageRows) * cols);
  page.seqs[at % kPageRows] = s;
  last_seq_ = s;
  ++received_;
}

std::size_t RecordStore::merge(const RingIncrement& inc) {
  if (inc.n_rows == 0) return 0;
  const auto cols = static_cast<std::size_t>(columns());
  std::size_t added = 0;
  for (std::uint32_t i = 0; i < inc.n_rows; ++i) {
    const std::uint64_t s = inc.first_seq + i;
    if (s <= last_seq_) continue;  // already kept
    if (s > last_seq_ + 1) missed_ += s - last_seq_ - 1;
    append(s, inc.cells.data() + static_cast<std::size_t>(i) * cols);
    ++added;
  }
  return added;
}

bool StringTable::merge(const StringIncrement& inc) {
  for (const StringEntry& e : inc.entries) {
    if (e.index <= items_.size()) continue;
    if (e.index != items_.size() + 1) return false;
    items_.emplace_back(inc.bytes.data() + e.offset, e.size);
  }
  return true;
}

std::string_view StringTable::text(Cell index) const noexcept {
  if (!has(index)) return "?";
  return items_[static_cast<std::size_t>(index - 1)];
}

void RecordStores::reset(const GuiParams& p, bool capped) {
  for (std::size_t q = 0; q < kRingCount; ++q) {
    const auto r = static_cast<Ring>(q);
    rings[q].reset(r, capped ? static_cast<std::size_t>(history_cap(p, r)) : 0);
  }
  strings.clear();
  ended_look.clear();
}

std::uint64_t RecordStores::missed_total() const noexcept {
  std::uint64_t n = 0;
  for (const RecordStore& r : rings) n += r.missed();
  return n;
}

}  // namespace sim::gui
