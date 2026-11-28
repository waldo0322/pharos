// SPDX-License-Identifier: MIT
#include "gui/model/record_store.hpp"

#include <algorithm>

namespace sim::gui {

namespace {
constexpr std::size_t kInitialRows = 1024;
}

void RecordStore::reset(Ring ring, std::size_t cap_rows) {
  ring_ = ring;
  cap_ = cap_rows;
  buf_.clear();
  seqs_.clear();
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

void RecordStore::grow() {
  const std::size_t old_rows = capacity_rows();
  std::size_t rows = old_rows == 0 ? kInitialRows : old_rows * 2;
  if (cap_ != 0) rows = std::min(rows, cap_);
  const auto cols = static_cast<std::size_t>(columns());
  std::vector<Cell> nb(rows * cols);
  std::vector<std::uint64_t> ns(rows);
  for (std::size_t i = 0; i < size_; ++i) {
    std::copy_n(row(i), cols, nb.data() + i * cols);
    ns[i] = seq(i);
  }
  buf_.swap(nb);
  seqs_.swap(ns);
  start_ = 0;
}

void RecordStore::append(std::uint64_t s, const Cell* cells) {
  if (size_ == capacity_rows() && (cap_ == 0 || capacity_rows() < cap_)) grow();
  const auto cols = static_cast<std::size_t>(columns());
  std::size_t at = 0;
  if (size_ < capacity_rows()) {
    at = slot(size_);
    ++size_;
  } else {  // at the cap: the oldest row goes
    at = start_;
    start_ = (start_ + 1) % capacity_rows();
    ++dropped_;
  }
  std::copy_n(cells, cols, buf_.data() + at * cols);
  seqs_[at] = s;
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
}

std::uint64_t RecordStores::missed_total() const noexcept {
  std::uint64_t n = 0;
  for (const RecordStore& r : rings) n += r.missed();
  return n;
}

}  // namespace sim::gui
